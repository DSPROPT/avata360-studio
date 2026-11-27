#pragma once
#include <cmath>
#include <algorithm>

namespace a360 {

constexpr double PI = 3.14159265358979323846;
constexpr double DEG2RAD = PI / 180.0;
constexpr double RAD2DEG = 180.0 / PI;

struct Vec3 {
    double x = 0, y = 0, z = 0;
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
    double dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
    double norm() const { return std::sqrt(x * x + y * y + z * z); }
    Vec3 normalized() const {
        double n = norm();
        return (n > 1e-12) ? Vec3{x / n, y / n, z / n} : Vec3{0, 0, 1};
    }
};

struct Mat3 {
    double m[3][3] = {{1,0,0},{0,1,0},{0,0,1}};

    static Mat3 eye() { return {{{1,0,0},{0,1,0},{0,0,1}}}; }

    static Mat3 rotX(double rad) {
        double c = std::cos(rad), s = std::sin(rad);
        return {{{1,0,0},{0,c,-s},{0,s,c}}};
    }
    static Mat3 rotY(double rad) {
        double c = std::cos(rad), s = std::sin(rad);
        return {{{c,0,s},{0,1,0},{-s,0,c}}};
    }
    static Mat3 rotZ(double rad) {
        double c = std::cos(rad), s = std::sin(rad);
        return {{{c,-s,0},{s,c,0},{0,0,1}}};
    }

    Mat3 T() const {
        Mat3 r;
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) r.m[i][j] = m[j][i];
        return r;
    }

    Mat3 mul(const Mat3& b) const {
        Mat3 r{{{0,0,0},{0,0,0},{0,0,0}}};
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++)
                for (int k = 0; k < 3; k++) r.m[i][j] += m[i][k] * b.m[k][j];
        return r;
    }

    Vec3 mulv(const Vec3& v) const {
        return {
            m[0][0]*v.x + m[0][1]*v.y + m[0][2]*v.z,
            m[1][0]*v.x + m[1][1]*v.y + m[1][2]*v.z,
            m[2][0]*v.x + m[2][1]*v.y + m[2][2]*v.z
        };
    }

    // Export as column-major float[9] for OpenGL uniformMatrix3fv(..., GL_FALSE, ...)
    void toGlColMajor(float out[9]) const {
        out[0] = float(m[0][0]); out[1] = float(m[1][0]); out[2] = float(m[2][0]);
        out[3] = float(m[0][1]); out[4] = float(m[1][1]); out[5] = float(m[2][1]);
        out[6] = float(m[0][2]); out[7] = float(m[1][2]); out[8] = float(m[2][2]);
    }
};

struct Quat {
    double w = 1, x = 0, y = 0, z = 0;

    Quat normalized() const {
        double n = std::sqrt(w*w + x*x + y*y + z*z);
        if (n < 1e-12) return {1, 0, 0, 0};
        return {w/n, x/n, y/n, z/n};
    }

    Mat3 toMat3() const {
        Quat q = normalized();
        Mat3 R;
        R.m[0][0] = 1 - 2*(q.y*q.y + q.z*q.z); R.m[0][1] = 2*(q.x*q.y - q.w*q.z);     R.m[0][2] = 2*(q.x*q.z + q.w*q.y);
        R.m[1][0] = 2*(q.x*q.y + q.w*q.z);     R.m[1][1] = 1 - 2*(q.x*q.x + q.z*q.z); R.m[1][2] = 2*(q.y*q.z - q.w*q.x);
        R.m[2][0] = 2*(q.x*q.z - q.w*q.y);     R.m[2][1] = 2*(q.y*q.z + q.w*q.x);     R.m[2][2] = 1 - 2*(q.x*q.x + q.y*q.y);
        return R;
    }

    static Quat slerp(Quat a, Quat b, double t) {
        a = a.normalized();
        b = b.normalized();
        double d = a.w*b.w + a.x*b.x + a.y*b.y + a.z*b.z;
        if (d < 0.0) { b = {-b.w, -b.x, -b.y, -b.z}; d = -d; }
        if (d > 0.9995) {
            return Quat{a.w + t*(b.w-a.w), a.x + t*(b.x-a.x), a.y + t*(b.y-a.y), a.z + t*(b.z-a.z)}.normalized();
        }
        double theta0 = std::acos(std::clamp(d, -1.0, 1.0));
        double theta = theta0 * t;
        double s0 = std::sin(theta0 - theta) / std::sin(theta0);
        double s1 = std::sin(theta) / std::sin(theta0);
        return Quat{s0*a.w + s1*b.w, s0*a.x + s1*b.x, s0*a.y + s1*b.y, s0*a.z + s1*b.z}.normalized();
    }
};

// Shortest-angle delta in degrees in (-180, 180]
inline double wrapAngleDeg(double a) {
    a = std::fmod(a + 180.0, 360.0);
    if (a < 0.0) a += 360.0;
    return a - 180.0;
}

inline double lerpAngleDeg(double a, double b, double t) {
    return wrapAngleDeg(a + wrapAngleDeg(b - a) * t);
}

// Build virtual camera basis (camera-local -> world) for Reframe mode.
// World frame: +X = front (yaw=0), -Y = right (yaw=+90 deg), +Z = up (pitch=+90 deg).
// Local camera frame: +X = forward, -Y = right, +Z = up.
inline Mat3 buildViewRotation(double yawDeg, double pitchDeg, double rollDeg) {
    // Yaw clockwise when looking down (+yaw turns right toward -Y -> rotZ(-yaw))
    // Pitch up tilts +X toward +Z -> rotY(-pitch)
    // Roll clockwise around +X tilts +Z toward -Y -> rotX(-roll)
    return Mat3::rotZ(-yawDeg * DEG2RAD)
        .mul(Mat3::rotY(-pitchDeg * DEG2RAD))
        .mul(Mat3::rotX(-rollDeg * DEG2RAD));
}

} // namespace a360
