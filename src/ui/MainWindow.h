#pragma once
#include <QMainWindow>
#include <QTimer>
#include <QLabel>
#include <QPushButton>
#include <QComboBox>
#include <QSlider>
#include <QDoubleSpinBox>
#include <QTableWidget>
#include <QCheckBox>
#include "core/OsvMediaReader.h"
#include "core/KeyframeTrack.h"
#include "api/LocalApiServer.h"
#include "ui/Viewport360Widget.h"
#include "ui/TimelineWidget.h"

namespace a360 {

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    void openMediaFile(const QString& path);

protected:
    void keyPressEvent(QKeyEvent* ev) override;

private slots:
    void onOpenClicked();
    void onToggleProxy();
    void onPlayPause();
    void onStepBack();
    void onStepForward();
    void onPlaybackTick();
    void onSeekRequested(double sec);

    void onViewportModeChanged(int idx);
    void onAspectChanged(int idx);
    void onStabModeChanged(int idx);
    void onProjModeChanged(int idx);
    void onCameraSliderChanged();
    void onViewportPoseChanged(const a360::CameraPose& pose);
    void onResetCamera();

    void onMarkView();
    void onDeleteSelectedView();
    void onClearAllViews();
    void onViewTableClicked(int row, int col);
    void onKeyframeSelectedOnTimeline(int idx);
    void onKeyframeMovedOnTimeline(int idx, double newSec);
    void onKeyframeDeletedOnTimeline(int idx);
    void onEaseChanged(int idx);

    void onSetTrimIn();
    void onSetTrimOut();
    void onResetTrim();
    void onTrimChanged(double inSec, double outSec);

    void onSaveProject();
    void onOpenExportDialog(int defaultTab);

private:
    void setupUi();
    void applyDarkTheme();
    void reopenReader(bool useProxyLrf, double restoreTimeSec);
    void displayFrame(const DecodedFrameSet& frame);
    void syncPoseWidgetsFromPose(const CameraPose& pose);
    void refreshKeyframeTable();
    void updateTimeLabel();
    std::string sidecarProjectPath() const;

    OsvMediaReader reader_;
    KeyframeTrack keyframes_;

    std::string primaryOsvPath_;  // Always points to full .OSV if available (used for Export)
    std::string companionLrfPath_;
    bool usingProxyLrf_ = false;
    bool playing_ = false;
    double currentTimeSec_ = 0.0;
    double durationSec_ = 0.0;
    double trimInSec_ = 0.0;
    double trimOutSec_ = 0.0;
    int selectedKfIdx_ = -1;
    bool updatingControls_ = false;

    QTimer* playTimer_ = nullptr;
    LocalApiServer* apiServer_ = nullptr;

    // UI widgets
    Viewport360Widget* viewport_ = nullptr;
    TimelineWidget* timeline_ = nullptr;

    QLabel* fileInfoLbl_ = nullptr;
    QPushButton* proxyBtn_ = nullptr;
    QComboBox* viewModeCombo_ = nullptr;
    QComboBox* aspectCombo_ = nullptr;

    QComboBox* stabCombo_ = nullptr;
    QComboBox* projCombo_ = nullptr;
    QSlider* fovSlider_ = nullptr;
    QLabel* fovValLbl_ = nullptr;
    QSlider* yawSlider_ = nullptr;
    QLabel* yawValLbl_ = nullptr;
    QSlider* pitchSlider_ = nullptr;
    QLabel* pitchValLbl_ = nullptr;
    QSlider* rollSlider_ = nullptr;
    QLabel* rollValLbl_ = nullptr;

    QComboBox* easeCombo_ = nullptr;
    QTableWidget* kfTable_ = nullptr;
    QPushButton* markViewBtn_ = nullptr;
    QPushButton* delViewBtn_ = nullptr;

    QPushButton* playBtn_ = nullptr;
    QLabel* timeLbl_ = nullptr;
    QLabel* trimLbl_ = nullptr;
};

} // namespace a360
