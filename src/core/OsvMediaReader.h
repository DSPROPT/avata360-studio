#pragma once
#include <string>
#include <vector>
#include <deque>
#include <memory>
#include "DjmdParser.h"

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
}

namespace a360 {

struct DecodedFrameSet {
    AVFrame* frame0 = nullptr; // Top lens (.OSV) or Side-by-Side (.LRF)
    AVFrame* frame1 = nullptr; // Bottom lens (.OSV), nullptr for .LRF
    double ptsSec = 0.0;
    FrameImuSample imu;
    bool sideBySide = false;
    bool valid = false;

    DecodedFrameSet() = default;
    ~DecodedFrameSet();
    DecodedFrameSet(const DecodedFrameSet&) = delete;
    DecodedFrameSet& operator=(const DecodedFrameSet&) = delete;
    DecodedFrameSet(DecodedFrameSet&& o) noexcept;
    DecodedFrameSet& operator=(DecodedFrameSet&& o) noexcept;
};

struct MediaInfo {
    std::string path;
    std::string companionLrfPath;
    std::string companionOsvPath;
    bool isSideBySideLrf = false;
    int width = 0;
    int height = 0;
    double fps = 59.94;
    double durationSec = 0.0;
    int64_t totalFrames = 0;
    bool is10Bit = false;
    bool hwDecodeActive = false;
    std::string codecName;
    AvataCalibration calib;
};

class OsvMediaReader {
public:
    OsvMediaReader();
    ~OsvMediaReader();

    // Open an .OSV or .LRF file. If preferHwDecode is true, attempts hevc_cuvid (NVDEC).
    bool open(const std::string& path, bool preferHwDecode = true, std::string* errOut = nullptr);
    void close();
    bool isOpen() const { return fmt_ != nullptr; }

    const MediaInfo& info() const { return info_; }

    // Seek to targetSec (seconds) and decode the nearest frame at or after targetSec.
    bool seekTo(double targetSec, DecodedFrameSet& outFrame);

    // Decode the next sequential frame (for smooth playback or export).
    bool readNextFrame(DecodedFrameSet& outFrame);

    static std::string findCompanionFile(const std::string& path, const std::string& targetExt);

private:
    bool openDecoder(int streamIdx, AVCodecContext*& outCtx, bool preferHw, bool& usedHw);
    void drainDecoder(AVCodecContext* dec, std::deque<AVFrame*>& q);
    void clearQueues();
    bool tryEmit(DecodedFrameSet& outFrame);
    FrameImuSample lookupImu(double ptsSec) const;
    void pushImu(const FrameImuSample& s);

    AVFormatContext* fmt_ = nullptr;
    AVCodecContext* dec0_ = nullptr;
    AVCodecContext* dec1_ = nullptr;
    AVPacket* pkt_ = nullptr;
    AVFrame* tmpFrame_ = nullptr;
    std::deque<AVFrame*> q0_;
    std::deque<AVFrame*> q1_;
    bool eofReached_ = false;

    int v0Idx_ = -1;
    int v1Idx_ = -1;
    int djmdIdx_ = -1;
    AVRational tb0_{1, 60000};
    AVRational tb1_{1, 60000};
    AVRational tbDj_{1, 60000};

    MediaInfo info_;
    std::deque<FrameImuSample> imuBuf_;
    FrameImuSample lastImu_;
};

} // namespace a360
