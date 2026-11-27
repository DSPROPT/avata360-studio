#pragma once
#include <vector>
#include <string>
#include <algorithm>
#include "Math3D.h"

namespace a360 {

enum class EaseType : int {
    Smooth = 0, // Cubic Hermite ease-in-out
    Linear = 1, // Constant speed
    Hold = 2    // Instant cut at keyframe
};

enum class ProjectionMode : int {
    UltraView = 0,     // Auto-blended rectilinear (80°) -> stereographic (180°)
    Rectilinear = 1,   // Straight-line pinhole (best for 80°–125°)
    Stereographic = 2  // Conformal wide / Little Planet style (80°–180°)
};

struct CameraKeyframe {
    double timeSec = 0.0;
    double yawDeg = 0.0;   // [-180, 180]
    double pitchDeg = 0.0; // [-90, 90]
    double rollDeg = 0.0;  // [-180, 180]
    double fovDeg = 100.0; // [80, 180]
    EaseType ease = EaseType::Smooth;
    std::string label;
};

struct CameraPose {
    double yawDeg = 0.0;
    double pitchDeg = 0.0;
    double rollDeg = 0.0;
    double fovDeg = 100.0;
};

class KeyframeTrack {
public:
    void clear();
    // Adds or updates a keyframe within 0.05s of timeSec; returns index
    int addOrUpdate(const CameraKeyframe& kf);
    void removeAt(int index);
    void moveKeyframe(int index, double newTimeSec);

    int count() const { return int(keyframes_.size()); }
    const std::vector<CameraKeyframe>& keyframes() const { return keyframes_; }
    CameraKeyframe& at(int idx) { return keyframes_[idx]; }
    const CameraKeyframe& at(int idx) const { return keyframes_[idx]; }

    // Evaluate smooth interpolated camera pose at timeSec
    CameraPose evaluate(double timeSec, const CameraPose& fallback) const;

    // Project persistence (sidecar .avata360.json)
    bool saveJson(const std::string& path, double trimIn, double trimOut,
                  int stabMode, int projMode) const;
    bool loadJson(const std::string& path, double& trimIn, double& trimOut,
                  int& stabMode, int& projMode);

private:
    void sortKeyframes();
    std::vector<CameraKeyframe> keyframes_;
};

} // namespace a360
