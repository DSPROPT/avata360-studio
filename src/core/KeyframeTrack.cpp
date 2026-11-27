#include "KeyframeTrack.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <cmath>

namespace a360 {

void KeyframeTrack::clear() {
    keyframes_.clear();
}

void KeyframeTrack::sortKeyframes() {
    std::sort(keyframes_.begin(), keyframes_.end(),
              [](const CameraKeyframe& a, const CameraKeyframe& b) { return a.timeSec < b.timeSec; });
}

int KeyframeTrack::addOrUpdate(const CameraKeyframe& kf) {
    for (int i = 0; i < int(keyframes_.size()); i++) {
        if (std::abs(keyframes_[i].timeSec - kf.timeSec) < 0.05) {
            keyframes_[i] = kf;
            sortKeyframes();
            for (int j = 0; j < int(keyframes_.size()); j++)
                if (std::abs(keyframes_[j].timeSec - kf.timeSec) < 0.05) return j;
            return i;
        }
    }
    keyframes_.push_back(kf);
    sortKeyframes();
    for (int j = 0; j < int(keyframes_.size()); j++)
        if (std::abs(keyframes_[j].timeSec - kf.timeSec) < 0.05) return j;
    return int(keyframes_.size()) - 1;
}

void KeyframeTrack::removeAt(int index) {
    if (index >= 0 && index < int(keyframes_.size())) {
        keyframes_.erase(keyframes_.begin() + index);
    }
}

void KeyframeTrack::moveKeyframe(int index, double newTimeSec) {
    if (index < 0 || index >= int(keyframes_.size())) return;
    keyframes_[index].timeSec = std::max(0.0, newTimeSec);
    sortKeyframes();
}

CameraPose KeyframeTrack::evaluate(double timeSec, const CameraPose& fallback) const {
    if (keyframes_.empty()) return fallback;
    if (keyframes_.size() == 1 || timeSec <= keyframes_.front().timeSec) {
        const auto& k = keyframes_.front();
        return {k.yawDeg, k.pitchDeg, k.rollDeg, k.fovDeg};
    }
    if (timeSec >= keyframes_.back().timeSec) {
        const auto& k = keyframes_.back();
        return {k.yawDeg, k.pitchDeg, k.rollDeg, k.fovDeg};
    }

    // Find segment [a, b]
    size_t idx = 0;
    for (size_t i = 0; i + 1 < keyframes_.size(); i++) {
        if (timeSec >= keyframes_[i].timeSec && timeSec <= keyframes_[i + 1].timeSec) {
            idx = i;
            break;
        }
    }
    const auto& a = keyframes_[idx];
    const auto& b = keyframes_[idx + 1];
    double dt = b.timeSec - a.timeSec;
    double u = (dt > 1e-6) ? std::clamp((timeSec - a.timeSec) / dt, 0.0, 1.0) : 0.0;

    if (a.ease == EaseType::Hold) {
        return {a.yawDeg, a.pitchDeg, a.rollDeg, a.fovDeg};
    }
    double t = u;
    if (a.ease == EaseType::Smooth) {
        // Smootherstep (quintic C2 continuous ease-in-out for cinema-smooth pans)
        t = u * u * u * (u * (u * 6.0 - 15.0) + 10.0);
    }

    CameraPose out;
    out.yawDeg   = lerpAngleDeg(a.yawDeg, b.yawDeg, t);
    out.pitchDeg = a.pitchDeg + (b.pitchDeg - a.pitchDeg) * t;
    out.rollDeg  = lerpAngleDeg(a.rollDeg, b.rollDeg, t);
    out.fovDeg   = std::clamp(a.fovDeg + (b.fovDeg - a.fovDeg) * t, 80.0, 180.0);
    return out;
}

bool KeyframeTrack::saveJson(const std::string& path, double trimIn, double trimOut,
                             int stabMode, int projMode) const {
    QJsonObject root;
    root["version"] = 1;
    root["trimIn"] = trimIn;
    root["trimOut"] = trimOut;
    root["stabMode"] = stabMode;
    root["projMode"] = projMode;

    QJsonArray arr;
    for (const auto& k : keyframes_) {
        QJsonObject obj;
        obj["time"] = k.timeSec;
        obj["yaw"] = k.yawDeg;
        obj["pitch"] = k.pitchDeg;
        obj["roll"] = k.rollDeg;
        obj["fov"] = k.fovDeg;
        obj["ease"] = int(k.ease);
        obj["label"] = QString::fromStdString(k.label);
        arr.append(obj);
    }
    root["keyframes"] = arr;

    QFile f(QString::fromStdString(path));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return true;
}

bool KeyframeTrack::loadJson(const std::string& path, double& trimIn, double& trimOut,
                             int& stabMode, int& projMode) {
    QFile f(QString::fromStdString(path));
    if (!f.open(QIODevice::ReadOnly)) return false;
    auto doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) return false;
    QJsonObject root = doc.object();
    if (root.contains("trimIn")) trimIn = root["trimIn"].toDouble(trimIn);
    if (root.contains("trimOut")) trimOut = root["trimOut"].toDouble(trimOut);
    if (root.contains("stabMode")) stabMode = root["stabMode"].toInt(stabMode);
    if (root.contains("projMode")) projMode = root["projMode"].toInt(projMode);

    keyframes_.clear();
    QJsonArray arr = root["keyframes"].toArray();
    for (const auto& val : arr) {
        QJsonObject o = val.toObject();
        CameraKeyframe k;
        k.timeSec = o["time"].toDouble();
        k.yawDeg = o["yaw"].toDouble();
        k.pitchDeg = o["pitch"].toDouble();
        k.rollDeg = o["roll"].toDouble();
        k.fovDeg = std::clamp(o["fov"].toDouble(100.0), 80.0, 180.0);
        k.ease = EaseType(o["ease"].toInt(0));
        k.label = o["label"].toString().toStdString();
        keyframes_.push_back(k);
    }
    sortKeyframes();
    return true;
}

} // namespace a360
