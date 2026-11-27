#pragma once
#include <QWidget>
#include "core/KeyframeTrack.h"

namespace a360 {

class TimelineWidget : public QWidget {
    Q_OBJECT
public:
    explicit TimelineWidget(QWidget* parent = nullptr);

    void setDuration(double sec);
    void setCurrentTime(double sec);
    void setTrimRange(double inSec, double outSec);
    void setKeyframes(const KeyframeTrack* track);
    void setSelectedKeyframe(int idx);

    double currentTime() const { return currentSec_; }
    double trimIn() const { return trimIn_; }
    double trimOut() const { return trimOut_; }

signals:
    void seekRequested(double sec);
    void keyframeSelected(int idx);
    void keyframeMoved(int idx, double newSec);
    void keyframeDeleteRequested(int idx);
    void trimChanged(double inSec, double outSec);

protected:
    void paintEvent(QPaintEvent* ev) override;
    void mousePressEvent(QMouseEvent* ev) override;
    void mouseMoveEvent(QMouseEvent* ev) override;
    void mouseReleaseEvent(QMouseEvent* ev) override;

private:
    enum class DragTarget { None, Playhead, TrimIn, TrimOut, Keyframe };

    double xToTime(int x) const;
    int timeToX(double sec) const;
    int hitTestKeyframe(const QPoint& pt) const;

    static constexpr int kPadX = 16;
    double durationSec_ = 0.0;
    double currentSec_ = 0.0;
    double trimIn_ = 0.0;
    double trimOut_ = 0.0;
    const KeyframeTrack* track_ = nullptr;
    int selectedKf_ = -1;

    DragTarget dragTarget_ = DragTarget::None;
    int dragKfIdx_ = -1;
};

} // namespace a360
