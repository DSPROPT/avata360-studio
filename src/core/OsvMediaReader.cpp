#include "OsvMediaReader.h"
#include <filesystem>
#include <cmath>
#include <algorithm>
#include <cstdio>

namespace fs = std::filesystem;

namespace a360 {

DecodedFrameSet::~DecodedFrameSet() {
    if (frame0) av_frame_free(&frame0);
    if (frame1) av_frame_free(&frame1);
}

DecodedFrameSet::DecodedFrameSet(DecodedFrameSet&& o) noexcept {
    *this = std::move(o);
}

DecodedFrameSet& DecodedFrameSet::operator=(DecodedFrameSet&& o) noexcept {
    if (this != &o) {
        if (frame0) av_frame_free(&frame0);
        if (frame1) av_frame_free(&frame1);
        frame0 = o.frame0; o.frame0 = nullptr;
        frame1 = o.frame1; o.frame1 = nullptr;
        ptsSec = o.ptsSec;
        imu = o.imu;
        sideBySide = o.sideBySide;
        valid = o.valid;
        o.valid = false;
    }
    return *this;
}

OsvMediaReader::OsvMediaReader() = default;

OsvMediaReader::~OsvMediaReader() {
    close();
}

void OsvMediaReader::clearQueues() {
    for (AVFrame* f : q0_) av_frame_free(&f);
    for (AVFrame* f : q1_) av_frame_free(&f);
    q0_.clear();
    q1_.clear();
}

void OsvMediaReader::close() {
    clearQueues();
    if (tmpFrame_) av_frame_free(&tmpFrame_);
    if (pkt_) av_packet_free(&pkt_);
    if (dec0_) avcodec_free_context(&dec0_);
    if (dec1_) avcodec_free_context(&dec1_);
    if (fmt_) avformat_close_input(&fmt_);
    v0Idx_ = v1Idx_ = djmdIdx_ = -1;
    eofReached_ = false;
    imuBuf_.clear();
    lastImu_ = {};
    info_ = {};
}

std::string OsvMediaReader::findCompanionFile(const std::string& path, const std::string& targetExt) {
    try {
        fs::path p(path);
        fs::path stem = p.parent_path() / p.stem();
        fs::path candUpper = stem.string() + "." + targetExt;
        if (fs::exists(candUpper)) return candUpper.string();
        std::string lower = targetExt;
        std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
        fs::path candLower = stem.string() + "." + lower;
        if (fs::exists(candLower)) return candLower.string();
    } catch (...) {}
    return {};
}

bool OsvMediaReader::openDecoder(int streamIdx, AVCodecContext*& outCtx, bool preferHw, bool& usedHw) {
    usedHw = false;
    AVCodecParameters* cp = fmt_->streams[streamIdx]->codecpar;
    const AVCodec* hwDec = nullptr;
#ifndef __APPLE__
    if (preferHw && cp->codec_id == AV_CODEC_ID_HEVC) {
        hwDec = avcodec_find_decoder_by_name("hevc_cuvid");
    } else if (preferHw && cp->codec_id == AV_CODEC_ID_H264) {
        hwDec = avcodec_find_decoder_by_name("h264_cuvid");
    }
#else
    (void)preferHw;
#endif

    auto tryOpen = [&](const AVCodec* c, bool isHw) -> bool {
        if (!c) return false;
        AVCodecContext* ctx = avcodec_alloc_context3(c);
        if (!ctx) return false;
        if (avcodec_parameters_to_context(ctx, cp) < 0) {
            avcodec_free_context(&ctx);
            return false;
        }
        if (!isHw) {
            ctx->thread_count = 8;
            ctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
        }
        if (avcodec_open2(ctx, c, nullptr) < 0) {
            avcodec_free_context(&ctx);
            return false;
        }
        outCtx = ctx;
        usedHw = isHw;
        return true;
    };

    if (hwDec && tryOpen(hwDec, true)) return true;
    const AVCodec* swDec = avcodec_find_decoder(cp->codec_id);
    return tryOpen(swDec, false);
}

bool OsvMediaReader::open(const std::string& path, bool preferHwDecode, std::string* errOut) {
    close();
    if (avformat_open_input(&fmt_, path.c_str(), nullptr, nullptr) < 0) {
        if (errOut) *errOut = "Cannot open file: " + path;
        return false;
    }
    if (avformat_find_stream_info(fmt_, nullptr) < 0) {
        if (errOut) *errOut = "Cannot read stream info";
        close();
        return false;
    }

    for (unsigned i = 0; i < fmt_->nb_streams; i++) {
        auto* st = fmt_->streams[i];
        auto* cp = st->codecpar;
        if (cp->codec_type == AVMEDIA_TYPE_VIDEO &&
            !(st->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
            if (v0Idx_ < 0) v0Idx_ = int(i);
            else if (v1Idx_ < 0) v1Idx_ = int(i);
        } else if (cp->codec_tag == MKTAG('d','j','m','d') && djmdIdx_ < 0) {
            djmdIdx_ = int(i);
        }
    }

    if (v0Idx_ < 0) {
        if (errOut) *errOut = "No video streams found in file";
        close();
        return false;
    }

    info_.path = path;
    info_.companionLrfPath = findCompanionFile(path, "LRF");
    info_.companionOsvPath = findCompanionFile(path, "OSV");
    info_.isSideBySideLrf = (v1Idx_ < 0);

    AVStream* s0 = fmt_->streams[v0Idx_];
    tb0_ = s0->time_base;
    if (v1Idx_ >= 0) tb1_ = fmt_->streams[v1Idx_]->time_base;
    if (djmdIdx_ >= 0) tbDj_ = fmt_->streams[djmdIdx_]->time_base;

    info_.width = s0->codecpar->width;
    info_.height = s0->codecpar->height;
    info_.fps = (s0->avg_frame_rate.den > 0) ? av_q2d(s0->avg_frame_rate) : 59.94;
    if (s0->duration != AV_NOPTS_VALUE) {
        info_.durationSec = s0->duration * av_q2d(tb0_);
    } else if (fmt_->duration != AV_NOPTS_VALUE) {
        info_.durationSec = double(fmt_->duration) / AV_TIME_BASE;
    }
    info_.totalFrames = s0->nb_frames > 0 ? s0->nb_frames : int64_t(info_.durationSec * info_.fps);
    info_.codecName = avcodec_get_name(s0->codecpar->codec_id);
    info_.is10Bit = (s0->codecpar->format == AV_PIX_FMT_YUV420P10LE ||
                     s0->codecpar->format == AV_PIX_FMT_P010LE);

    bool hw0 = false, hw1 = false;
    if (!openDecoder(v0Idx_, dec0_, preferHwDecode, hw0)) {
        if (errOut) *errOut = "Failed to open decoder for stream 0";
        close();
        return false;
    }
    if (v1Idx_ >= 0 && !openDecoder(v1Idx_, dec1_, preferHwDecode, hw1)) {
        if (errOut) *errOut = "Failed to open decoder for stream 1";
        close();
        return false;
    }
    info_.hwDecodeActive = hw0 && (v1Idx_ < 0 || hw1);

    pkt_ = av_packet_alloc();
    tmpFrame_ = av_frame_alloc();

    // Read initial djmd packet(s) to extract factory Kannala-Brandt 5-term calibration
    if (djmdIdx_ >= 0) {
        int seen = 0;
        while (seen < 80 && av_read_frame(fmt_, pkt_) >= 0) {
            if (pkt_->stream_index == djmdIdx_) {
                double t = (pkt_->pts != AV_NOPTS_VALUE) ? pkt_->pts * av_q2d(tbDj_) : 0.0;
                if (!info_.calib.valid) {
                    DjmdParser::parseCalibration(pkt_->data, size_t(pkt_->size), info_.calib);
                }
                auto imu = DjmdParser::parseFrameImu(pkt_->data, size_t(pkt_->size), t);
                if (imu.valid) pushImu(imu);
                av_packet_unref(pkt_);
                if (info_.calib.valid) break;
            } else {
                av_packet_unref(pkt_);
            }
            seen++;
        }
        av_seek_frame(fmt_, v0Idx_, 0, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(dec0_);
        if (dec1_) avcodec_flush_buffers(dec1_);
    }

    if (!info_.calib.valid) {
        info_.calib.topLens = {1041.1f, 1041.2f, 1920.0f, 1920.0f, {0.083f,-0.035f,0.023f,-0.010f,0.0013f}, 3840, 3840, 0,0,0,-1, true};
        info_.calib.bottomLens = {1047.5f, 1047.8f, 1920.0f, 1920.0f, {0.066f,-0.014f,0.010f,-0.006f,0.00086f}, 3840, 3840, 1,0,0,0, true};
        info_.calib.computeExtrinsicMatrices();
    }

    return true;
}

void OsvMediaReader::pushImu(const FrameImuSample& s) {
    lastImu_ = s;
    imuBuf_.push_back(s);
    if (imuBuf_.size() > 600) imuBuf_.pop_front();
}

FrameImuSample OsvMediaReader::lookupImu(double ptsSec) const {
    if (imuBuf_.empty()) return lastImu_;
    FrameImuSample best = lastImu_;
    double bestDiff = 1e9;
    for (const auto& s : imuBuf_) {
        double d = std::abs(s.ptsSec - ptsSec);
        if (d < bestDiff) {
            bestDiff = d;
            best = s;
        }
    }
    return best;
}

void OsvMediaReader::drainDecoder(AVCodecContext* dec, std::deque<AVFrame*>& q) {
    while (avcodec_receive_frame(dec, tmpFrame_) == 0) {
        q.push_back(av_frame_clone(tmpFrame_));
        av_frame_unref(tmpFrame_);
    }
}

bool OsvMediaReader::tryEmit(DecodedFrameSet& outFrame) {
    if (info_.isSideBySideLrf) {
        if (q0_.empty()) return false;
        AVFrame* f0 = q0_.front();
        q0_.pop_front();
        double t0 = (f0->best_effort_timestamp != AV_NOPTS_VALUE)
                        ? f0->best_effort_timestamp * av_q2d(tb0_) : 0.0;
        DecodedFrameSet res;
        res.frame0 = f0;
        res.frame1 = nullptr;
        res.ptsSec = t0;
        res.imu = lookupImu(t0);
        res.sideBySide = true;
        res.valid = true;
        outFrame = std::move(res);
        return true;
    }

    while (!q0_.empty() && !q1_.empty()) {
        AVFrame* f0 = q0_.front();
        AVFrame* f1 = q1_.front();
        double t0 = (f0->best_effort_timestamp != AV_NOPTS_VALUE)
                        ? f0->best_effort_timestamp * av_q2d(tb0_) : 0.0;
        double t1 = (f1->best_effort_timestamp != AV_NOPTS_VALUE)
                        ? f1->best_effort_timestamp * av_q2d(tb1_) : 0.0;
        if (t0 < t1 - 0.005) {
            q0_.pop_front();
            av_frame_free(&f0);
            continue;
        }
        if (t1 < t0 - 0.005) {
            q1_.pop_front();
            av_frame_free(&f1);
            continue;
        }
        q0_.pop_front();
        q1_.pop_front();
        DecodedFrameSet res;
        res.frame0 = f0;
        res.frame1 = f1;
        res.ptsSec = t0;
        res.imu = lookupImu(t0);
        res.sideBySide = false;
        res.valid = true;
        outFrame = std::move(res);
        return true;
    }
    return false;
}

bool OsvMediaReader::seekTo(double targetSec, DecodedFrameSet& outFrame) {
    if (!fmt_) return false;
    targetSec = std::clamp(targetSec, 0.0, std::max(0.0, info_.durationSec - 0.02));
    int64_t ts = av_rescale_q(int64_t(targetSec * AV_TIME_BASE), AV_TIME_BASE_Q, tb0_);
    if (av_seek_frame(fmt_, v0Idx_, ts, AVSEEK_FLAG_BACKWARD) < 0) return false;

    avcodec_flush_buffers(dec0_);
    if (dec1_) avcodec_flush_buffers(dec1_);
    clearQueues();
    eofReached_ = false;
    imuBuf_.clear();

    DecodedFrameSet cand;
    double tol = 0.5 / std::max(15.0, info_.fps);
    int safety = 0;
    while (safety++ < 600 && readNextFrame(cand)) {
        if (cand.ptsSec + tol >= targetSec) {
            outFrame = std::move(cand);
            return true;
        }
    }
    if (cand.valid) {
        outFrame = std::move(cand);
        return true;
    }
    return false;
}

bool OsvMediaReader::readNextFrame(DecodedFrameSet& outFrame) {
    if (!fmt_) return false;
    if (tryEmit(outFrame)) return true;

    while (!eofReached_) {
        int r = av_read_frame(fmt_, pkt_);
        if (r < 0) {
            eofReached_ = true;
            avcodec_send_packet(dec0_, nullptr);
            drainDecoder(dec0_, q0_);
            if (dec1_) {
                avcodec_send_packet(dec1_, nullptr);
                drainDecoder(dec1_, q1_);
            }
            return tryEmit(outFrame);
        }

        if (pkt_->stream_index == djmdIdx_) {
            double t = (pkt_->pts != AV_NOPTS_VALUE) ? pkt_->pts * av_q2d(tbDj_) : 0.0;
            auto imu = DjmdParser::parseFrameImu(pkt_->data, size_t(pkt_->size), t);
            if (imu.valid) pushImu(imu);
            av_packet_unref(pkt_);
            continue;
        }
        if (pkt_->stream_index == v0Idx_) {
            if (avcodec_send_packet(dec0_, pkt_) == AVERROR(EAGAIN)) {
                drainDecoder(dec0_, q0_);
                avcodec_send_packet(dec0_, pkt_);
            }
            drainDecoder(dec0_, q0_);
        } else if (v1Idx_ >= 0 && pkt_->stream_index == v1Idx_) {
            if (avcodec_send_packet(dec1_, pkt_) == AVERROR(EAGAIN)) {
                drainDecoder(dec1_, q1_);
                avcodec_send_packet(dec1_, pkt_);
            }
            drainDecoder(dec1_, q1_);
        }
        av_packet_unref(pkt_);

        if (tryEmit(outFrame)) return true;
    }

    return tryEmit(outFrame);
}

} // namespace a360
