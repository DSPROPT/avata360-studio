#pragma once
#include <string>
#include <vector>
#include <functional>
#include <atomic>
#include "core/DjmdParser.h"
#include "core/KeyframeTrack.h"

namespace a360 {

enum class ExportMode : int {
    Panoramic360 = 0, // Equirectangular 360° MP4 (YouTube ready with spherical metadata)
    NormalReframe = 1 // Standard flat MP4 (follows marked camera views 80°–180° FOV)
};

enum class VideoCodecChoice : int {
    HevcNvenc10Bit = 0, // Best quality/size on RTX GPU (YouTube 8K/4K)
    HevcNvenc8Bit = 1,
    H264Nvenc = 2,      // Universal compatibility (up to 4K)
    SoftwareX265 = 3
};

struct ExportConfig {
    std::string inputOsvPath;
    std::string outputMp4Path;
    ExportMode mode = ExportMode::Panoramic360;
    VideoCodecChoice codec = VideoCodecChoice::HevcNvenc10Bit;
    int width = 3840;
    int height = 1920;
    int targetFps = 0; // 0 = source fps (59.94), or 30
    int bitrateMbps = 80;
    double trimInSec = 0.0;
    double trimOutSec = -1.0; // <0 = full duration
    StabMode stabMode = StabMode::HorizonWorldLock;
    ProjectionMode projMode = ProjectionMode::UltraView;
    double manualYawDeg = 0.0;
    double manualPitchDeg = 0.0;
    double manualRollDeg = 0.0;
    CameraPose fallbackPose; // Used in NormalReframe if KeyframeTrack has 0 keyframes
    KeyframeTrack keyframes;
    bool injectSpatial360 = true;
    bool useHwDecode = true;
    std::string colorGrade; // "", "cinematic", "vivid", "warm"
};

struct SnapshotConfig {
    std::string inputPath;
    std::string outputImagePath;
    double timeSec = 0.0;
    ExportMode mode = ExportMode::NormalReframe;
    int width = 1280;
    int height = 720;
    StabMode stabMode = StabMode::HorizonWorldLock;
    ProjectionMode projMode = ProjectionMode::UltraView;
    CameraPose pose{0.0, 0.0, 0.0, 100.0};
    bool preferProxyLrf = true;
};

struct ContactSheetConfig {
    std::string inputPath;
    std::string outputImagePath;
    int count = 9;
    int cols = 3;
    int tileWidth = 640;
    int tileHeight = 320;
    ExportMode mode = ExportMode::Panoramic360;
    StabMode stabMode = StabMode::HorizonWorldLock;
    ProjectionMode projMode = ProjectionMode::UltraView;
    CameraPose pose{0.0, 0.0, 0.0, 110.0};
    double startSec = 0.0;
    double endSec = -1.0;
    bool preferProxyLrf = true;
};

struct ExportProgress {
    int framesDone = 0;
    int totalFrames = 0;
    double fps = 0.0;
    double etaSec = 0.0;
    std::string statusText;
};

class OffscreenExporter {
public:
    using ProgressCb = std::function<void(const ExportProgress&)>;

    static bool runExport(const ExportConfig& cfg,
                          std::atomic<bool>& cancelFlag,
                          ProgressCb progressCb,
                          std::string* errOut = nullptr);

    // Fast GPU single-frame snapshot (for AI agent visual scouting & verification)
    static bool renderSnapshot(const SnapshotConfig& cfg,
                               FrameImuSample* outImu = nullptr,
                               std::string* errOut = nullptr);

    // Fast GPU timestamped contact sheet across a flight (for AI agent flight scouting)
    static bool renderContactSheet(const ContactSheetConfig& cfg,
                                   std::vector<double>* outTimestamps = nullptr,
                                   std::string* errOut = nullptr);
};

} // namespace a360
