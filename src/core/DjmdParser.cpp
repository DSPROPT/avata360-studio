#include "DjmdParser.h"
#include <cstring>
#include <cmath>

namespace a360 {

namespace {

bool pbVarint(const uint8_t* buf, size_t len, size_t& i, uint64_t& val) {
    val = 0;
    int shift = 0;
    while (i < len) {
        uint8_t b = buf[i++];
        val |= uint64_t(b & 0x7F) << shift;
        if (!(b & 0x80)) return true;
        shift += 7;
        if (shift > 70) return false;
    }
    return false;
}

bool pbSkip(const uint8_t* buf, size_t len, size_t& i, int wt) {
    if (wt == 0) { uint64_t v; return pbVarint(buf, len, i, v); }
    if (wt == 1) { if (i + 8 > len) return false; i += 8; return true; }
    if (wt == 5) { if (i + 4 > len) return false; i += 4; return true; }
    if (wt == 2) {
        uint64_t l;
        if (!pbVarint(buf, len, i, l) || i + l > len) return false;
        i += size_t(l);
        return true;
    }
    return false;
}

float readF32(const uint8_t* p) {
    float f = 0.0f;
    std::memcpy(&f, p, 4);
    return f;
}

double readF64(const uint8_t* p) {
    double d = 0.0;
    std::memcpy(&d, p, 8);
    return d;
}

void parseQuat4(const uint8_t* buf, size_t len, float& f1, float& f2, float& f3, float& f4) {
    size_t i = 0;
    while (i < len) {
        uint64_t tag;
        if (!pbVarint(buf, len, i, tag)) break;
        int fn = int(tag >> 3), wt = int(tag & 7);
        if (wt == 5 && i + 4 <= len) {
            float v = readF32(buf + i);
            i += 4;
            if (fn == 1) f1 = v;
            else if (fn == 2) f2 = v;
            else if (fn == 3) f3 = v;
            else if (fn == 4) f4 = v;
        } else if (!pbSkip(buf, len, i, wt)) {
            break;
        }
    }
}

LensCalib parseLensMsg(const uint8_t* buf, size_t len) {
    LensCalib c;
    size_t i = 0;
    while (i < len) {
        uint64_t tag;
        if (!pbVarint(buf, len, i, tag)) break;
        int fn = int(tag >> 3), wt = int(tag & 7);
        if (wt == 5 && i + 4 <= len) {
            float v = readF32(buf + i);
            i += 4;
            switch (fn) {
                case 1: c.fx = v; c.valid = true; break;
                case 2: c.fy = v; break;
                case 3: c.cx = v; break;
                case 4: c.cy = v; break;
                case 5: c.k[0] = v; break;
                case 6: c.k[1] = v; break;
                case 7: c.k[2] = v; break;
                case 8: c.k[3] = v; break;
                case 10: c.sensorW = v; break;
                case 11: c.sensorH = v; break;
                case 15: c.k[4] = v; break;
                default: break;
            }
        } else if (wt == 2 && fn == 26) {
            uint64_t l;
            if (!pbVarint(buf, len, i, l) || i + l > len) break;
            parseQuat4(buf + i, size_t(l), c.qx, c.qy, c.qz, c.qw);
            i += size_t(l);
        } else if (!pbSkip(buf, len, i, wt)) {
            break;
        }
    }
    return c;
}

} // namespace

void AvataCalibration::computeExtrinsicMatrices() {
    // Verified factory extrinsic alignment: R_cam = Rz(+90) * Q_xyzw * Rz(-90)
    const Mat3 Rz90  = {{{0,-1,0},{1,0,0},{0,0,1}}};
    const Mat3 Rzm90 = {{{0,1,0},{-1,0,0},{0,0,1}}};
    if (topLens.valid) {
        Quat q0{topLens.qw, topLens.qx, topLens.qy, topLens.qz};
        R0_cam = Rz90.mul(q0.toMat3()).mul(Rzm90);
    } else {
        R0_cam = Mat3::eye();
    }
    if (bottomLens.valid) {
        Quat q1{bottomLens.qw, bottomLens.qx, bottomLens.qy, bottomLens.qz};
        R1_cam = Rz90.mul(q1.toMat3()).mul(Rzm90);
    } else {
        R1_cam = {{{-1,0,0},{0,1,0},{0,0,-1}}};
    }
    valid = topLens.valid && bottomLens.valid;
}

bool DjmdParser::parseCalibration(const uint8_t* data, size_t len, AvataCalibration& out) {
    size_t i = 0;
    while (i < len) {
        uint64_t tag;
        if (!pbVarint(data, len, i, tag)) break;
        int fn = int(tag >> 3), wt = int(tag & 7);
        if (wt == 2 && fn == 1) {
            // TOP f1 -> f1 (device header info)
            uint64_t l1;
            if (!pbVarint(data, len, i, l1) || i + l1 > len) break;
            const uint8_t* b1 = data + i;
            size_t j = 0;
            while (j < l1) {
                uint64_t t1;
                if (!pbVarint(b1, size_t(l1), j, t1)) break;
                int fn1 = int(t1 >> 3), wt1 = int(t1 & 7);
                if (wt1 == 2 && fn1 == 1) {
                    uint64_t lh;
                    if (!pbVarint(b1, size_t(l1), j, lh) || j + lh > l1) break;
                    const uint8_t* bh = b1 + j;
                    size_t k = 0;
                    while (k < lh) {
                        uint64_t th;
                        if (!pbVarint(bh, size_t(lh), k, th)) break;
                        int fnh = int(th >> 3), wth = int(th & 7);
                        if (wth == 2 && (fnh == 6 || fnh == 10)) {
                            uint64_t ls;
                            if (!pbVarint(bh, size_t(lh), k, ls) || k + ls > lh) break;
                            std::string s(reinterpret_cast<const char*>(bh + k), size_t(ls));
                            if (fnh == 6) out.firmwareVersion = s;
                            else if (fnh == 10) out.deviceModel = s;
                            k += size_t(ls);
                        } else if (!pbSkip(bh, size_t(lh), k, wth)) break;
                    }
                    j += size_t(lh);
                } else if (!pbSkip(b1, size_t(l1), j, wt1)) break;
            }
            i += size_t(l1);
        } else if (wt == 2 && fn == 2) {
            // TOP f2 -> f5 -> f3 (top lens), f4 (bottom lens)
            uint64_t l2;
            if (!pbVarint(data, len, i, l2) || i + l2 > len) break;
            const uint8_t* b2 = data + i;
            size_t j = 0;
            while (j < l2) {
                uint64_t t2;
                if (!pbVarint(b2, size_t(l2), j, t2)) break;
                int fn2 = int(t2 >> 3), wt2 = int(t2 & 7);
                if (wt2 == 2 && fn2 == 5) {
                    uint64_t l5;
                    if (!pbVarint(b2, size_t(l2), j, l5) || j + l5 > l2) break;
                    const uint8_t* b5 = b2 + j;
                    size_t k = 0;
                    while (k < l5) {
                        uint64_t t5;
                        if (!pbVarint(b5, size_t(l5), k, t5)) break;
                        int fn5 = int(t5 >> 3), wt5 = int(t5 & 7);
                        if (wt5 == 2 && (fn5 == 3 || fn5 == 4)) {
                            uint64_t lc;
                            if (!pbVarint(b5, size_t(l5), k, lc) || k + lc > l5) break;
                            if (fn5 == 3) out.topLens = parseLensMsg(b5 + k, size_t(lc));
                            else out.bottomLens = parseLensMsg(b5 + k, size_t(lc));
                            k += size_t(lc);
                        } else if (!pbSkip(b5, size_t(l5), k, wt5)) break;
                    }
                    j += size_t(l5);
                } else if (!pbSkip(b2, size_t(l2), j, wt2)) break;
            }
            i += size_t(l2);
        } else if (!pbSkip(data, len, i, wt)) {
            break;
        }
    }
    if (out.topLens.valid && out.bottomLens.valid) {
        out.computeExtrinsicMatrices();
        return true;
    }
    return false;
}

FrameImuSample DjmdParser::parseFrameImu(const uint8_t* data, size_t len, double ptsSec) {
    FrameImuSample res;
    res.ptsSec = ptsSec;
    std::vector<Quat> samples;

    size_t i = 0;
    while (i < len) {
        uint64_t tag;
        if (!pbVarint(data, len, i, tag)) break;
        int fn = int(tag >> 3), wt = int(tag & 7);
        if (wt == 2 && fn == 3) {
            uint64_t l3;
            if (!pbVarint(data, len, i, l3) || i + l3 > len) break;
            const uint8_t* b3 = data + i;
            size_t j = 0;
            while (j < l3) {
                uint64_t t3;
                if (!pbVarint(b3, size_t(l3), j, t3)) break;
                int fn3 = int(t3 >> 3), wt3 = int(t3 & 7);
                if (wt3 == 2 && fn3 == 3) {
                    // f3.f3 -> f2 -> f1 -> repeated f3 (high-rate gyro quaternions)
                    uint64_t l33;
                    if (!pbVarint(b3, size_t(l3), j, l33) || j + l33 > l3) break;
                    const uint8_t* b33 = b3 + j;
                    size_t k = 0;
                    while (k < l33) {
                        uint64_t t33;
                        if (!pbVarint(b33, size_t(l33), k, t33)) break;
                        int fn33 = int(t33 >> 3), wt33 = int(t33 & 7);
                        if (wt33 == 2 && fn33 == 2) {
                            uint64_t l2;
                            if (!pbVarint(b33, size_t(l33), k, l2) || k + l2 > l33) break;
                            const uint8_t* b2 = b33 + k;
                            size_t m = 0;
                            while (m < l2) {
                                uint64_t t2;
                                if (!pbVarint(b2, size_t(l2), m, t2)) break;
                                int fn2 = int(t2 >> 3), wt2 = int(t2 & 7);
                                if (wt2 == 2 && fn2 == 1) {
                                    uint64_t l1;
                                    if (!pbVarint(b2, size_t(l2), m, l1) || m + l1 > l2) break;
                                    const uint8_t* b1 = b2 + m;
                                    size_t n = 0;
                                    while (n < l1) {
                                        uint64_t t1;
                                        if (!pbVarint(b1, size_t(l1), n, t1)) break;
                                        int fn1 = int(t1 >> 3), wt1 = int(t1 & 7);
                                        if (wt1 == 2 && fn1 == 3) {
                                            uint64_t lq;
                                            if (!pbVarint(b1, size_t(l1), n, lq) || n + lq > l1) break;
                                            float qx = 0, qy = 0, qz = 0, qw = 1;
                                            parseQuat4(b1 + n, size_t(lq), qx, qy, qz, qw);
                                            samples.push_back(Quat{qw, qx, qy, qz}.normalized());
                                            n += size_t(lq);
                                        } else if (!pbSkip(b1, size_t(l1), n, wt1)) break;
                                    }
                                    m += size_t(l1);
                                } else if (!pbSkip(b2, size_t(l2), m, wt2)) break;
                            }
                            k += size_t(l2);
                        } else if (!pbSkip(b33, size_t(l33), k, wt33)) break;
                    }
                    j += size_t(l33);
                } else if (wt3 == 2 && fn3 == 4) {
                    // f3.f4 -> GPS (f4.f1.f2=lat, f4.f1.f3=lon) and relAlt (f5.f1 / 1000)
                    uint64_t l4;
                    if (!pbVarint(b3, size_t(l3), j, l4) || j + l4 > l3) break;
                    const uint8_t* b4 = b3 + j;
                    size_t k = 0;
                    while (k < l4) {
                        uint64_t t4;
                        if (!pbVarint(b4, size_t(l4), k, t4)) break;
                        int fn4 = int(t4 >> 3), wt4 = int(t4 & 7);
                        if (wt4 == 2 && fn4 == 4) {
                            uint64_t lg;
                            if (!pbVarint(b4, size_t(l4), k, lg) || k + lg > l4) break;
                            const uint8_t* bg = b4 + k;
                            size_t m = 0;
                            while (m < lg) {
                                uint64_t tg;
                                if (!pbVarint(bg, size_t(lg), m, tg)) break;
                                int fng = int(tg >> 3), wtg = int(tg & 7);
                                if (wtg == 2 && fng == 1) {
                                    uint64_t lll;
                                    if (!pbVarint(bg, size_t(lg), m, lll) || m + lll > lg) break;
                                    const uint8_t* bll = bg + m;
                                    size_t n = 0;
                                    while (n < lll) {
                                        uint64_t tll;
                                        if (!pbVarint(bll, size_t(lll), n, tll)) break;
                                        int fnll = int(tll >> 3), wtll = int(tll & 7);
                                        if (wtll == 1 && n + 8 <= lll) {
                                            double v = readF64(bll + n);
                                            n += 8;
                                            if (fnll == 2) res.lat = v;
                                            else if (fnll == 3) res.lon = v;
                                        } else if (!pbSkip(bll, size_t(lll), n, wtll)) break;
                                    }
                                    m += size_t(lll);
                                } else if (!pbSkip(bg, size_t(lg), m, wtg)) break;
                            }
                            k += size_t(lg);
                        } else if (wt4 == 2 && fn4 == 5) {
                            uint64_t la;
                            if (!pbVarint(b4, size_t(l4), k, la) || k + la > l4) break;
                            const uint8_t* ba = b4 + k;
                            size_t m = 0;
                            while (m < la) {
                                uint64_t ta;
                                if (!pbVarint(ba, size_t(la), m, ta)) break;
                                int fna = int(ta >> 3), wta = int(ta & 7);
                                if (wta == 5 && fna == 1 && m + 4 <= la) {
                                    res.relAlt = readF32(ba + m) * 0.001f;
                                    m += 4;
                                } else if (!pbSkip(ba, size_t(la), m, wta)) break;
                            }
                            k += size_t(la);
                        } else if (!pbSkip(b4, size_t(l4), k, wt4)) break;
                    }
                    j += size_t(l4);
                } else if (!pbSkip(b3, size_t(l3), j, wt3)) break;
            }
            i += size_t(l3);
        } else if (!pbSkip(data, len, i, wt)) {
            break;
        }
    }

    if (!samples.empty()) {
        res.qImu = samples[samples.size() / 2];
        res.valid = true;
    }
    return res;
}

Mat3 DjmdParser::computeStabMatrix(const Quat& qImu, StabMode mode,
                                   double manualYawDeg, double manualPitchDeg, double manualRollDeg) {
    // Verified Avata 360 IMU axis alignment: R_body_from_world = A * Q_imu_xyzw * B
    const Mat3 A_imu = {{{0,1,0},{1,0,0},{0,0,-1}}};
    const Mat3 B_imu = {{{0,0,-1},{0,1,0},{1,0,0}}};

    Mat3 R = Mat3::eye();
    if (mode == StabMode::HorizonWorldLock) {
        R = A_imu.mul(qImu.toMat3()).mul(B_imu);
    } else if (mode == StabMode::HorizonFollowYaw) {
        Mat3 R_wb = A_imu.mul(qImu.toMat3()).mul(B_imu);
        // Drone nose / forward vector in body frame is +X (or project body +X onto world horizontal plane)
        Vec3 fwdWorld = R_wb.T().mulv({1.0, 0.0, 0.0});
        double headingRad = std::atan2(fwdWorld.y, fwdWorld.x);
        // Rotate world by +headingRad around Z so drone heading stays centered at az=0 while pitch/roll remain locked
        R = R_wb.mul(Mat3::rotZ(headingRad));
    } else {
        R = Mat3::eye();
    }

    if (std::abs(manualYawDeg) > 1e-4 || std::abs(manualPitchDeg) > 1e-4 || std::abs(manualRollDeg) > 1e-4) {
        R = R.mul(buildViewRotation(manualYawDeg, manualPitchDeg, manualRollDeg));
    }
    return R;
}

} // namespace a360
