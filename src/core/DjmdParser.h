#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include "Math3D.h"

namespace a360 {

struct LensCalib {
    float fx = 1041.0f, fy = 1041.0f;
    float cx = 1920.0f, cy = 1920.0f;
    float k[5] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    float sensorW = 3840.0f, sensorH = 3840.0f;
    // Factory extrinsic quaternion from djmd f26 (stored as x, y, z, w)
    float qx = 0.0f, qy = 0.0f, qz = 0.0f, qw = 1.0f;
    bool valid = false;
};

struct AvataCalibration {
    std::string deviceModel = "DJI Avata360";
    std::string firmwareVersion;
    LensCalib topLens;    // Stream 0 (upward fisheye)
    LensCalib bottomLens; // Stream 1 (downward fisheye)
    Mat3 R0_cam = Mat3::eye();
    Mat3 R1_cam = {{{-1,0,0},{0,1,0},{0,0,-1}}};
    bool valid = false;

    void computeExtrinsicMatrices();
};

struct FrameImuSample {
    double ptsSec = 0.0;
    // High-rate camera IMU quaternion (stored as x, y, z, w in djmd f3.f3.f2.f1.f3)
    Quat qImu = {1, 0, 0, 0};
    bool valid = false;
    // Optional telemetry
    double lat = 0.0, lon = 0.0;
    float relAlt = 0.0f;
};

enum class StabMode : int {
    HorizonWorldLock = 0, // Horizon flat + World North-locked yaw (matches DJI Studio)
    HorizonFollowYaw = 1, // Horizon flat + follows drone flight heading
    RawFpv = 2            // No stabilization (full drone roll/pitch)
};

class DjmdParser {
public:
    static bool parseCalibration(const uint8_t* data, size_t len, AvataCalibration& out);
    static FrameImuSample parseFrameImu(const uint8_t* data, size_t len, double ptsSec);

    // Compute world -> body rotation matrix for a given IMU quaternion and stabilization mode
    static Mat3 computeStabMatrix(const Quat& qImu, StabMode mode, double manualYawDeg = 0.0,
                                  double manualPitchDeg = 0.0, double manualRollDeg = 0.0);
};

} // namespace a360
