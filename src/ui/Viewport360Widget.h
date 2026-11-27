#pragma once
#include <QOpenGLWidget>
#include <QOpenGLFunctions_3_3_Core>
#include <QPoint>
#include <QString>
#include "core/OsvMediaReader.h"
#include "core/KeyframeTrack.h"

namespace a360 {

enum class ViewportMode : int {
    FreeLook360 = 0,     // Drag to inspect any angle (80°–180° FOV)
    DirectorPreview = 1, // Follows marked keyframes smoothly with 16:9 / 9:16 crop guide
    EquirectMap = 2      // Flat 2:1 full panoramic 360° preview
};

class Viewport360Widget : public QOpenGLWidget, protected QOpenGLFunctions_3_3_Core {
    Q_OBJECT
public:
    explicit Viewport360Widget(QWidget* parent = nullptr);
    ~Viewport360Widget() override;

    void setCalibration(const AvataCalibration& calib);
    void uploadDecodedFrame(const DecodedFrameSet& frame);
    void clearFrame();

    void setViewportMode(ViewportMode mode);
    ViewportMode viewportMode() const { return viewMode_; }

    void setStabMode(StabMode mode);
    void setProjectionMode(ProjectionMode mode);
    void setPreviewAspect(double aspect); // e.g. 16.0/9.0 or 9.0/16.0

    void setPose(const CameraPose& pose);
    CameraPose pose() const { return pose_; }

    void setHudBadge(const QString& badge);
    void setManualHorizonOffset(double yawDeg, double pitchDeg, double rollDeg);

signals:
    void poseChangedByUser(const a360::CameraPose& pose);
    void fileDropped(const QString& path);

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;

    void mousePressEvent(QMouseEvent* ev) override;
    void mouseMoveEvent(QMouseEvent* ev) override;
    void mouseReleaseEvent(QMouseEvent* ev) override;
    void mouseDoubleClickEvent(QMouseEvent* ev) override;
    void wheelEvent(QWheelEvent* ev) override;
    void dragEnterEvent(QDragEnterEvent* ev) override;
    void dropEvent(QDropEvent* ev) override;

private:
    void ensureTextures(int w, int h, int avPixFmt);
    void uploadPlaneSet(int slot, const AVFrame* fr);
    void setMat3Uniform(const char* name, const Mat3& M);

    bool glReady_ = false;
    GLuint prog_ = 0;
    GLuint vao_ = 0;
    GLuint texY_[2]{}, texU_[2]{}, texV_[2]{};
    int texW_ = 0, texH_ = 0, texFmt_ = -1;

    bool hasFrame_ = false;
    bool sideBySide_ = false;
    bool is10Lsb_ = false;
    bool semiPlanar_ = false;
    FrameImuSample curImu_;
    AvataCalibration calib_;

    ViewportMode viewMode_ = ViewportMode::FreeLook360;
    StabMode stabMode_ = StabMode::HorizonWorldLock;
    ProjectionMode projMode_ = ProjectionMode::UltraView;
    double previewAspect_ = 16.0 / 9.0;
    CameraPose pose_{0.0, 0.0, 0.0, 100.0};
    double manYaw_ = 0.0, manPitch_ = 0.0, manRoll_ = 0.0;
    QString hudBadge_;

    bool dragging_ = false;
    QPoint lastMouse_;
};

} // namespace a360
