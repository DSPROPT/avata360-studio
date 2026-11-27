#include "SpatialMetadata.h"
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>

namespace a360 {

namespace {

uint32_t rdBE32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
uint64_t rdBE64(const uint8_t* p) {
    return (uint64_t(rdBE32(p)) << 32) | uint64_t(rdBE32(p + 4));
}
void wrBE32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v);
}
void wrBE64(uint8_t* p, uint64_t v) {
    wrBE32(p, uint32_t(v >> 32));
    wrBE32(p + 4, uint32_t(v & 0xFFFFFFFFULL));
}

bool tagEq(const uint8_t* p, const char* s) {
    return std::memcmp(p, s, 4) == 0;
}

void shiftChunkOffsets(std::vector<uint8_t>& buf, size_t start, size_t end, uint64_t delta) {
    size_t q = start;
    while (q + 8 <= end) {
        uint64_t sz = rdBE32(buf.data() + q);
        size_t hl = 8;
        if (sz == 1 && q + 16 <= end) { sz = rdBE64(buf.data() + q + 8); hl = 16; }
        if (sz < hl || q + sz > end) break;
        const uint8_t* bt = buf.data() + q + 4;
        if (tagEq(bt, "stco") && q + hl + 8 <= end) {
            uint32_t cnt = rdBE32(buf.data() + q + hl + 4);
            for (uint32_t k = 0; k < cnt && q + hl + 8 + (k + 1) * 4 <= end; k++) {
                uint8_t* op = buf.data() + q + hl + 8 + k * 4;
                wrBE32(op, rdBE32(op) + uint32_t(delta));
            }
        } else if (tagEq(bt, "co64") && q + hl + 8 <= end) {
            uint32_t cnt = rdBE32(buf.data() + q + hl + 4);
            for (uint32_t k = 0; k < cnt && q + hl + 8 + (k + 1) * 8 <= end; k++) {
                uint8_t* op = buf.data() + q + hl + 8 + k * 8;
                wrBE64(op, rdBE64(op) + delta);
            }
        } else if (tagEq(bt, "trak") || tagEq(bt, "mdia") || tagEq(bt, "minf") || tagEq(bt, "stbl")) {
            shiftChunkOffsets(buf, q + hl, q + size_t(sz), delta);
        }
        q += size_t(sz);
    }
}

bool copyRange(FILE* in, FILE* out, uint64_t offset, uint64_t length) {
    if (fseeko(in, off_t(offset), SEEK_SET) != 0) return false;
    std::vector<uint8_t> chunk(4 * 1024 * 1024);
    uint64_t rem = length;
    while (rem > 0) {
        size_t n = size_t(std::min<uint64_t>(rem, chunk.size()));
        if (fread(chunk.data(), 1, n, in) != n) return false;
        if (fwrite(chunk.data(), 1, n, out) != n) return false;
        rem -= n;
    }
    return true;
}

} // namespace

bool injectSpherical360Metadata(const std::string& inMp4Path, const std::string& outMp4Path,
                                std::string* errOut) {
    FILE* in = fopen(inMp4Path.c_str(), "rb");
    if (!in) {
        if (errOut) *errOut = "Failed to open MP4 for spherical injection";
        return false;
    }
    fseeko(in, 0, SEEK_END);
    uint64_t fileSize = uint64_t(ftello(in));

    struct TopBox { char tag[5]; uint64_t off, sz; size_t hl; };
    std::vector<TopBox> boxes;
    uint64_t pos = 0;
    while (pos + 8 <= fileSize) {
        fseeko(in, off_t(pos), SEEK_SET);
        uint8_t hdr[16];
        if (fread(hdr, 1, 8, in) != 8) break;
        uint64_t sz = rdBE32(hdr);
        size_t hl = 8;
        if (sz == 1) {
            if (fread(hdr + 8, 1, 8, in) != 8) break;
            sz = rdBE64(hdr + 8);
            hl = 16;
        } else if (sz == 0) {
            sz = fileSize - pos;
        }
        if (sz < hl || pos + sz > fileSize) break;
        TopBox tb{};
        std::memcpy(tb.tag, hdr + 4, 4);
        tb.off = pos; tb.sz = sz; tb.hl = hl;
        boxes.push_back(tb);
        pos += sz;
    }

    int moovIdx = -1, mdatIdx = -1;
    for (int i = 0; i < int(boxes.size()); i++) {
        if (std::strcmp(boxes[i].tag, "moov") == 0) moovIdx = i;
        if (std::strcmp(boxes[i].tag, "mdat") == 0) mdatIdx = i;
    }
    if (moovIdx < 0) {
        fclose(in);
        if (errOut) *errOut = "MP4 has no moov atom";
        return false;
    }

    // Build Google Spatial Media v1 uuid box
    static const uint8_t kSphericalUuid[16] = {
        0xff, 0xcc, 0x82, 0x63, 0xf8, 0x55, 0x4a, 0x93,
        0x88, 0x14, 0x58, 0x7a, 0x02, 0x52, 0x1f, 0xdd
    };
    static const char* kXml =
        "<?xml version=\"1.0\"?>"
        "<rdf:SphericalVideo xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\" "
        "xmlns:GSpherical=\"http://ns.google.com/videos/1.0/spherical/\">"
        "<GSpherical:Spherical>true</GSpherical:Spherical>"
        "<GSpherical:Stitched>true</GSpherical:Stitched>"
        "<GSpherical:ProjectionType>equirectangular</GSpherical:ProjectionType>"
        "<GSpherical:StereoMode>mono</GSpherical:StereoMode>"
        "<GSpherical:StitchingSoftware>Avata360 Studio Linux</GSpherical:StitchingSoftware>"
        "<GSpherical:SourceCount>2</GSpherical:SourceCount>"
        "</rdf:SphericalVideo>";
    const size_t xmlLen = std::strlen(kXml);
    std::vector<uint8_t> uuidBox(8 + 16 + xmlLen);
    wrBE32(uuidBox.data(), uint32_t(uuidBox.size()));
    std::memcpy(uuidBox.data() + 4, "uuid", 4);
    std::memcpy(uuidBox.data() + 8, kSphericalUuid, 16);
    std::memcpy(uuidBox.data() + 24, kXml, xmlLen);

    // Read moov body (always a few MB even for huge 8K videos)
    const auto& moov = boxes[moovIdx];
    std::vector<uint8_t> moovBody(size_t(moov.sz - moov.hl));
    fseeko(in, off_t(moov.off + moov.hl), SEEK_SET);
    if (fread(moovBody.data(), 1, moovBody.size(), in) != moovBody.size()) {
        fclose(in);
        if (errOut) *errOut = "Failed to read moov atom";
        return false;
    }

    // Insert uuidBox into first trak inside moovBody
    std::vector<uint8_t> newMoovBody;
    newMoovBody.reserve(moovBody.size() + uuidBox.size());
    size_t p = 0;
    bool inserted = false;
    while (p + 8 <= moovBody.size()) {
        uint32_t sz = rdBE32(moovBody.data() + p);
        if (sz < 8 || p + sz > moovBody.size()) break;
        if (!inserted && tagEq(moovBody.data() + p + 4, "trak")) {
            size_t base = newMoovBody.size();
            newMoovBody.insert(newMoovBody.end(), moovBody.begin() + p, moovBody.begin() + p + sz);
            newMoovBody.insert(newMoovBody.end(), uuidBox.begin(), uuidBox.end());
            wrBE32(newMoovBody.data() + base, uint32_t(sz + uuidBox.size()));
            inserted = true;
        } else {
            newMoovBody.insert(newMoovBody.end(), moovBody.begin() + p, moovBody.begin() + p + sz);
        }
        p += sz;
    }
    if (!inserted) {
        fclose(in);
        if (errOut) *errOut = "No video trak found inside moov";
        return false;
    }

    // If moov precedes mdat (faststart), shift chunk offsets by +uuidBox.size()
    if (mdatIdx >= 0 && moovIdx < mdatIdx) {
        shiftChunkOffsets(newMoovBody, 0, newMoovBody.size(), uuidBox.size());
    }

    FILE* out = fopen(outMp4Path.c_str(), "wb");
    if (!out) {
        fclose(in);
        if (errOut) *errOut = "Failed to create output MP4";
        return false;
    }

    bool ok = true;
    if (moov.off > 0) ok = ok && copyRange(in, out, 0, moov.off);
    uint8_t moovHdr[8];
    wrBE32(moovHdr, uint32_t(8 + newMoovBody.size()));
    std::memcpy(moovHdr + 4, "moov", 4);
    ok = ok && (fwrite(moovHdr, 1, 8, out) == 8);
    ok = ok && (fwrite(newMoovBody.data(), 1, newMoovBody.size(), out) == newMoovBody.size());
    uint64_t afterMoov = moov.off + moov.sz;
    if (afterMoov < fileSize) ok = ok && copyRange(in, out, afterMoov, fileSize - afterMoov);

    fclose(in);
    fclose(out);
    if (!ok && errOut) *errOut = "I/O error writing spherical MP4";
    return ok;
}

} // namespace a360
