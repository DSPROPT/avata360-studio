#include "MainWindow.h"
#include "ExportDialog.h"

#include <QApplication>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QSplitter>
#include <QHeaderView>
#include <QFileDialog>
#include <QMessageBox>
#include <QKeyEvent>
#include <QStatusBar>
#include <QFrame>
#include <filesystem>
#include <cmath>

namespace fs = std::filesystem;

namespace a360 {

namespace {
QString fmtTimecode(double sec) {
    sec = std::max(0.0, sec);
    int mins = int(sec) / 60;
    double rem = sec - mins * 60.0;
    return QString("%1:%2").arg(mins, 2, 10, QChar('0')).arg(rem, 5, 'f', 2, QChar('0'));
}
} // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle("Avata360 Studio — Linux 360° Viewer & Exporter");
    resize(1440, 880);
    applyDarkTheme();
    setupUi();

    playTimer_ = new QTimer(this);
    connect(playTimer_, &QTimer::timeout, this, &MainWindow::onPlaybackTick);

    apiServer_ = new LocalApiServer(this);
    if (apiServer_->start(8765, "127.0.0.1")) {
        auto* apiLbl = new QLabel("  API: http://127.0.0.1:8765  ");
        apiLbl->setStyleSheet("color: #38bdf8; font-weight: bold;");
        statusBar()->addPermanentWidget(apiLbl);
    }
}

MainWindow::~MainWindow() {
    playTimer_->stop();
    reader_.close();
}

void MainWindow::applyDarkTheme() {
    setStyleSheet(R"(
        QMainWindow, QDialog { background-color: #0b1120; color: #e2e8f0; }
        QWidget { color: #e2e8f0; font-family: 'Inter', 'Ubuntu', sans-serif; font-size: 13px; }
        QGroupBox {
            border: 1px solid #1e293b; border-radius: 8px;
            margin-top: 12px; padding: 10px 8px 8px 8px;
            background-color: #0f172a; font-weight: bold; color: #38bdf8;
        }
        QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 6px; }
        QPushButton {
            background-color: #1e293b; border: 1px solid #334155; border-radius: 6px;
            padding: 6px 12px; color: #f1f5f9;
        }
        QPushButton:hover { background-color: #334155; border-color: #475569; }
        QPushButton:pressed { background-color: #0f172a; }
        QPushButton:disabled { color: #64748b; background-color: #0f172a; }
        QComboBox, QSpinBox, QLineEdit {
            background-color: #1e293b; border: 1px solid #334155; border-radius: 5px;
            padding: 4px 8px; color: #f1f5f9;
        }
        QSlider::groove:horizontal { height: 5px; background: #1e293b; border-radius: 3px; }
        QSlider::handle:horizontal {
            background: #38bdf8; width: 14px; height: 14px; margin: -5px 0; border-radius: 7px;
        }
        QSlider::sub-page:horizontal { background: #0284c7; border-radius: 3px; }
        QTableWidget {
            background-color: #0b1120; alternate-background-color: #0f172a;
            gridline-color: #1e293b; border: 1px solid #1e293b; border-radius: 6px;
            selection-background-color: #0369a1;
        }
        QHeaderView::section {
            background-color: #1e293b; color: #94a3b8; padding: 4px; border: none; font-size: 11px;
        }
        QTabWidget::pane { border: 1px solid #1e293b; border-radius: 6px; padding: 8px; background: #0f172a; }
        QTabBar::tab {
            background: #1e293b; color: #94a3b8; padding: 8px 16px; border-top-left-radius: 6px; border-top-right-radius: 6px; margin-right: 4px;
        }
        QTabBar::tab:selected { background: #0284c7; color: #ffffff; font-weight: bold; }
        QProgressBar {
            border: 1px solid #334155; border-radius: 5px; background: #0f172a; text-align: center; height: 20px;
        }
        QProgressBar::chunk { background-color: #0ea5e9; border-radius: 4px; }
        QStatusBar { background: #0f172a; color: #94a3b8; border-top: 1px solid #1e293b; }
    )");
}

void MainWindow::setupUi() {
    auto* central = new QWidget(this);
    setCentralWidget(central);
    auto* rootLay = new QVBoxLayout(central);
    rootLay->setContentsMargins(10, 8, 10, 8);
    rootLay->setSpacing(8);

    // ===== TOP TOOLBAR =====
    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(8);

    auto* openBtn = new QPushButton("Open .OSV / .LRF");
    openBtn->setStyleSheet("background-color: #1d4ed8; border-color: #2563eb; font-weight: bold;");
    topBar->addWidget(openBtn);

    fileInfoLbl_ = new QLabel("No file loaded");
    fileInfoLbl_->setStyleSheet("color: #94a3b8; padding: 0 6px;");
    topBar->addWidget(fileInfoLbl_, 1);

    proxyBtn_ = new QPushButton("Preview: Auto");
    proxyBtn_->setEnabled(false);
    proxyBtn_->setToolTip("Switch between fast .LRF proxy and full 10-bit .OSV decoding during preview");
    topBar->addWidget(proxyBtn_);

    viewModeCombo_ = new QComboBox();
    viewModeCombo_->addItem("360° Free Look");
    viewModeCombo_->addItem("Director Keyframe Preview");
    viewModeCombo_->addItem("Equirectangular 360° Map");
    topBar->addWidget(viewModeCombo_);

    aspectCombo_ = new QComboBox();
    aspectCombo_->addItem("16:9 Landscape", 16.0 / 9.0);
    aspectCombo_->addItem("9:16 Vertical", 9.0 / 16.0);
    topBar->addWidget(aspectCombo_);

    auto* saveProjBtn = new QPushButton("Save Views");
    topBar->addWidget(saveProjBtn);

    auto* exp360Btn = new QPushButton("Export 360° YouTube");
    exp360Btn->setStyleSheet("background-color: #0284c7; border-color: #38bdf8; font-weight: bold;");
    topBar->addWidget(exp360Btn);

    auto* expNormBtn = new QPushButton("Export Normal MP4");
    expNormBtn->setStyleSheet("background-color: #d97706; border-color: #f59e0b; font-weight: bold;");
    topBar->addWidget(expNormBtn);

    rootLay->addLayout(topBar);

    // ===== MAIN BODY (VIEWPORT + RIGHT INSPECTOR) =====
    auto* splitter = new QSplitter(Qt::Horizontal);

    viewport_ = new Viewport360Widget();
    splitter->addWidget(viewport_);

    auto* rightPanel = new QWidget();
    rightPanel->setMinimumWidth(330);
    rightPanel->setMaximumWidth(400);
    auto* rLay = new QVBoxLayout(rightPanel);
    rLay->setContentsMargins(6, 0, 0, 0);
    rLay->setSpacing(8);

    // Group 1: Stabilization & Projection
    auto* stabGrp = new QGroupBox("Stabilization & Lens");
    auto* stabForm = new QFormLayout(stabGrp);
    stabForm->setSpacing(6);

    stabCombo_ = new QComboBox();
    stabCombo_->addItem("Horizon + World Lock (DJI Studio)", int(StabMode::HorizonWorldLock));
    stabCombo_->addItem("Horizon Lock (Follow Drone Yaw)", int(StabMode::HorizonFollowYaw));
    stabCombo_->addItem("Raw FPV (No Stabilization)", int(StabMode::RawFpv));

    projCombo_ = new QComboBox();
    projCombo_->addItem("UltraView Auto (80° → 180°)", int(ProjectionMode::UltraView));
    projCombo_->addItem("Rectilinear (Straight Lines)", int(ProjectionMode::Rectilinear));
    projCombo_->addItem("Stereographic (Wide / Planet)", int(ProjectionMode::Stereographic));

    stabForm->addRow("Stabilization:", stabCombo_);
    stabForm->addRow("Projection:", projCombo_);
    rLay->addWidget(stabGrp);

    // Group 2: Camera View Angle & FOV (80°–180°)
    auto* camGrp = new QGroupBox("Camera Angle & Field of View");
    auto* camLay = new QVBoxLayout(camGrp);
    camLay->setSpacing(6);

    auto makeSliderRow = [&](const QString& label, int minV, int maxV, int initV,
                             QSlider*& outSlider, QLabel*& outVal, const QString& suffix) {
        auto* row = new QHBoxLayout();
        auto* lbl = new QLabel(label);
        lbl->setFixedWidth(44);
        outSlider = new QSlider(Qt::Horizontal);
        outSlider->setRange(minV, maxV);
        outSlider->setValue(initV);
        outVal = new QLabel(QString::number(initV) + suffix);
        outVal->setFixedWidth(48);
        outVal->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        row->addWidget(lbl);
        row->addWidget(outSlider, 1);
        row->addWidget(outVal);
        camLay->addLayout(row);
    };

    makeSliderRow("FOV", 80, 180, 100, fovSlider_, fovValLbl_, "°");

    // Quick FOV preset pills (80° to 180°)
    auto* fovPresets = new QHBoxLayout();
    fovPresets->setSpacing(4);
    for (int f : {80, 100, 120, 150, 180}) {
        auto* b = new QPushButton(QString("%1°").arg(f));
        b->setStyleSheet("padding: 3px 6px; font-size: 11px;");
        connect(b, &QPushButton::clicked, this, [this, f]() {
            fovSlider_->setValue(f);
        });
        fovPresets->addWidget(b);
    }
    camLay->addLayout(fovPresets);

    makeSliderRow("Yaw", -180, 180, 0, yawSlider_, yawValLbl_, "°");
    makeSliderRow("Pitch", -90, 90, 0, pitchSlider_, pitchValLbl_, "°");
    makeSliderRow("Roll", -180, 180, 0, rollSlider_, rollValLbl_, "°");

    auto* resetCamBtn = new QPushButton("Reset Angle (R)");
    camLay->addWidget(resetCamBtn);
    rLay->addWidget(camGrp);

    // Group 3: Marked Camera Views (Keyframes)
    auto* kfGrp = new QGroupBox("Marked Flight Views (Reframe Keyframes)");
    auto* kfLay = new QVBoxLayout(kfGrp);
    kfLay->setSpacing(6);

    auto* kfBtns = new QHBoxLayout();
    markViewBtn_ = new QPushButton("+ Mark View (K)");
    markViewBtn_->setStyleSheet("background-color: #d97706; border-color: #f59e0b; font-weight: bold;");
    delViewBtn_ = new QPushButton("Delete");
    auto* clearKfBtn = new QPushButton("Clear");
    kfBtns->addWidget(markViewBtn_, 2);
    kfBtns->addWidget(delViewBtn_, 1);
    kfBtns->addWidget(clearKfBtn, 1);
    kfLay->addLayout(kfBtns);

    auto* easeRow = new QHBoxLayout();
    easeRow->addWidget(new QLabel("Transition:"));
    easeCombo_ = new QComboBox();
    easeCombo_->addItem("Smooth (Cinema Ease)", int(EaseType::Smooth));
    easeCombo_->addItem("Linear", int(EaseType::Linear));
    easeCombo_->addItem("Hold (Cut)", int(EaseType::Hold));
    easeRow->addWidget(easeCombo_, 1);
    kfLay->addLayout(easeRow);

    kfTable_ = new QTableWidget(0, 4);
    kfTable_->setHorizontalHeaderLabels({"Time", "Yaw", "Pitch", "FOV"});
    kfTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    kfTable_->verticalHeader()->setVisible(false);
    kfTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    kfTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    kfTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    kfTable_->setAlternatingRowColors(true);
    kfLay->addWidget(kfTable_, 1);

    rLay->addWidget(kfGrp, 1);
    splitter->addWidget(rightPanel);
    splitter->setStretchFactor(0, 4);
    splitter->setStretchFactor(1, 1);
    rootLay->addWidget(splitter, 1);

    // ===== BOTTOM TRANSPORT + TIMELINE =====
    auto* transRow = new QHBoxLayout();
    transRow->setSpacing(8);

    auto* stepBackBtn = new QPushButton("◀ -1s");
    playBtn_ = new QPushButton("▶ Play");
    playBtn_->setFixedWidth(96);
    playBtn_->setStyleSheet("background-color: #0369a1; border-color: #38bdf8; font-weight: bold;");
    auto* stepFwdBtn = new QPushButton("+1s ▶");

    timeLbl_ = new QLabel("00:00.00 / 00:00.00");
    timeLbl_->setStyleSheet("font-family: monospace; font-size: 13px; color: #38bdf8; padding: 0 8px;");

    auto* setInBtn = new QPushButton("Set In [I]");
    auto* setOutBtn = new QPushButton("Set Out [O]");
    auto* resetTrimBtn = new QPushButton("Full Clip");
    trimLbl_ = new QLabel("Trim: Full");
    trimLbl_->setStyleSheet("color: #94a3b8; font-size: 12px;");

    transRow->addWidget(stepBackBtn);
    transRow->addWidget(playBtn_);
    transRow->addWidget(stepFwdBtn);
    transRow->addWidget(timeLbl_);
    transRow->addStretch();
    transRow->addWidget(trimLbl_);
    transRow->addWidget(setInBtn);
    transRow->addWidget(setOutBtn);
    transRow->addWidget(resetTrimBtn);
    rootLay->addLayout(transRow);

    timeline_ = new TimelineWidget();
    timeline_->setKeyframes(&keyframes_);
    rootLay->addWidget(timeline_);

    statusBar()->showMessage("Ready — Drop or open a DJI Avata 360 .OSV file to begin.");

    // Connections
    connect(openBtn, &QPushButton::clicked, this, &MainWindow::onOpenClicked);
    connect(proxyBtn_, &QPushButton::clicked, this, &MainWindow::onToggleProxy);
    connect(viewModeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::onViewportModeChanged);
    connect(aspectCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::onAspectChanged);
    connect(saveProjBtn, &QPushButton::clicked, this, &MainWindow::onSaveProject);
    connect(exp360Btn, &QPushButton::clicked, this, [this]() { onOpenExportDialog(0); });
    connect(expNormBtn, &QPushButton::clicked, this, [this]() { onOpenExportDialog(1); });

    connect(stabCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::onStabModeChanged);
    connect(projCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::onProjModeChanged);
    connect(fovSlider_, &QSlider::valueChanged, this, &MainWindow::onCameraSliderChanged);
    connect(yawSlider_, &QSlider::valueChanged, this, &MainWindow::onCameraSliderChanged);
    connect(pitchSlider_, &QSlider::valueChanged, this, &MainWindow::onCameraSliderChanged);
    connect(rollSlider_, &QSlider::valueChanged, this, &MainWindow::onCameraSliderChanged);
    connect(resetCamBtn, &QPushButton::clicked, this, &MainWindow::onResetCamera);

    connect(viewport_, &Viewport360Widget::poseChangedByUser, this, &MainWindow::onViewportPoseChanged);
    connect(viewport_, &Viewport360Widget::fileDropped, this, &MainWindow::openMediaFile);

    connect(markViewBtn_, &QPushButton::clicked, this, &MainWindow::onMarkView);
    connect(delViewBtn_, &QPushButton::clicked, this, &MainWindow::onDeleteSelectedView);
    connect(clearKfBtn, &QPushButton::clicked, this, &MainWindow::onClearAllViews);
    connect(kfTable_, &QTableWidget::cellClicked, this, &MainWindow::onViewTableClicked);
    connect(easeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::onEaseChanged);

    connect(playBtn_, &QPushButton::clicked, this, &MainWindow::onPlayPause);
    connect(stepBackBtn, &QPushButton::clicked, this, &MainWindow::onStepBack);
    connect(stepFwdBtn, &QPushButton::clicked, this, &MainWindow::onStepForward);
    connect(setInBtn, &QPushButton::clicked, this, &MainWindow::onSetTrimIn);
    connect(setOutBtn, &QPushButton::clicked, this, &MainWindow::onSetTrimOut);
    connect(resetTrimBtn, &QPushButton::clicked, this, &MainWindow::onResetTrim);

    connect(timeline_, &TimelineWidget::seekRequested, this, &MainWindow::onSeekRequested);
    connect(timeline_, &TimelineWidget::keyframeSelected, this, &MainWindow::onKeyframeSelectedOnTimeline);
    connect(timeline_, &TimelineWidget::keyframeMoved, this, &MainWindow::onKeyframeMovedOnTimeline);
    connect(timeline_, &TimelineWidget::keyframeDeleteRequested, this, &MainWindow::onKeyframeDeletedOnTimeline);
    connect(timeline_, &TimelineWidget::trimChanged, this, &MainWindow::onTrimChanged);
}

std::string MainWindow::sidecarProjectPath() const {
    if (primaryOsvPath_.empty()) return {};
    fs::path p(primaryOsvPath_);
    return (p.parent_path() / (p.stem().string() + ".avata360.json")).string();
}

void MainWindow::onOpenClicked() {
    QString startDir = primaryOsvPath_.empty()
        ? QDir::homePath()
        : QString::fromStdString(fs::path(primaryOsvPath_).parent_path().string());
    QString path = QFileDialog::getOpenFileName(
        this, "Open DJI Avata 360 Video", startDir,
        "DJI 360 Files (*.OSV *.osv *.LRF *.lrf);;All Files (*)");
    if (!path.isEmpty()) openMediaFile(path);
}

void MainWindow::openMediaFile(const QString& path) {
    playTimer_->stop();
    playing_ = false;
    playBtn_->setText("▶ Play");

    std::string sp = path.toStdString();
    std::string ext = fs::path(sp).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), ::toupper);

    if (ext == ".LRF") {
        companionLrfPath_ = sp;
        std::string compOsv = OsvMediaReader::findCompanionFile(sp, "OSV");
        primaryOsvPath_ = compOsv.empty() ? sp : compOsv;
        usingProxyLrf_ = true;
    } else {
        primaryOsvPath_ = sp;
        companionLrfPath_ = OsvMediaReader::findCompanionFile(sp, "LRF");
        // Auto-select fast .LRF proxy for instant scrubbing when available!
        usingProxyLrf_ = !companionLrfPath_.empty();
    }

    keyframes_.clear();
    selectedKfIdx_ = -1;
    reopenReader(usingProxyLrf_, 0.0);

    // Auto-load sidecar keyframes project if present
    std::string projPath = sidecarProjectPath();
    if (!projPath.empty() && fs::exists(projPath)) {
        int sm = int(StabMode::HorizonWorldLock), pm = int(ProjectionMode::UltraView);
        double ti = trimInSec_, to = trimOutSec_;
        if (keyframes_.loadJson(projPath, ti, to, sm, pm)) {
            trimInSec_ = std::clamp(ti, 0.0, durationSec_);
            trimOutSec_ = std::clamp(to, trimInSec_, durationSec_);
            stabCombo_->setCurrentIndex(sm);
            projCombo_->setCurrentIndex(pm);
            timeline_->setTrimRange(trimInSec_, trimOutSec_);
            refreshKeyframeTable();
            statusBar()->showMessage(QString("Loaded %1 saved Camera Views from project file.")
                .arg(keyframes_.count()), 5000);
        }
    } else {
        refreshKeyframeTable();
    }
}

void MainWindow::reopenReader(bool useProxyLrf, double restoreTimeSec) {
    std::string openPath = (useProxyLrf && !companionLrfPath_.empty()) ? companionLrfPath_ : primaryOsvPath_;
    std::string err;
    if (!reader_.open(openPath, true, &err)) {
        // Fallback to software decode
        if (!reader_.open(openPath, false, &err)) {
            QMessageBox::critical(this, "Open Failed", QString::fromStdString(err));
            return;
        }
    }

    usingProxyLrf_ = (openPath == companionLrfPath_ && !companionLrfPath_.empty());
    const auto& info = reader_.info();
    durationSec_ = info.durationSec;
    trimInSec_ = 0.0;
    trimOutSec_ = durationSec_;
    timeline_->setDuration(durationSec_);
    timeline_->setTrimRange(trimInSec_, trimOutSec_);
    viewport_->setCalibration(info.calib);

    QString fname = QString::fromStdString(fs::path(primaryOsvPath_).filename().string());
    fileInfoLbl_->setText(QString("%1  •  %2  •  %3 fps  •  %4")
        .arg(fname)
        .arg(QString::fromStdString(info.calib.deviceModel))
        .arg(info.fps, 0, 'f', 2)
        .arg(fmtTimecode(durationSec_)));

    bool hasBoth = !companionLrfPath_.empty() && (primaryOsvPath_ != companionLrfPath_);
    proxyBtn_->setEnabled(hasBoth);
    proxyBtn_->setText(usingProxyLrf_ ? "Preview: Proxy (.LRF)" : "Preview: Full (.OSV)");
    viewport_->setHudBadge(usingProxyLrf_ ? "PROXY .LRF (EXPORT = FULL .OSV)" : "FULL 10-BIT .OSV");

    DecodedFrameSet first;
    if ((restoreTimeSec > 0.05) ? reader_.seekTo(restoreTimeSec, first) : reader_.readNextFrame(first)) {
        displayFrame(first);
    }
    updateTimeLabel();
}

void MainWindow::onToggleProxy() {
    if (companionLrfPath_.empty()) return;
    bool wasPlaying = playing_;
    if (wasPlaying) onPlayPause();
    reopenReader(!usingProxyLrf_, currentTimeSec_);
    if (wasPlaying) onPlayPause();
}

void MainWindow::displayFrame(const DecodedFrameSet& frame) {
    if (!frame.valid) return;
    currentTimeSec_ = frame.ptsSec;
    timeline_->setCurrentTime(currentTimeSec_);

    if (viewport_->viewportMode() == ViewportMode::DirectorPreview && keyframes_.count() > 0) {
        CameraPose p = keyframes_.evaluate(currentTimeSec_, viewport_->pose());
        viewport_->setPose(p);
        syncPoseWidgetsFromPose(p);
    }
    viewport_->uploadDecodedFrame(frame);
    updateTimeLabel();
}

void MainWindow::updateTimeLabel() {
    timeLbl_->setText(QString("%1 / %2").arg(fmtTimecode(currentTimeSec_), fmtTimecode(durationSec_)));
    if (trimInSec_ <= 0.05 && trimOutSec_ >= durationSec_ - 0.05) {
        trimLbl_->setText("Trim: Full Clip");
    } else {
        trimLbl_->setText(QString("Trim: %1 → %2 (%3s)")
            .arg(fmtTimecode(trimInSec_), fmtTimecode(trimOutSec_))
            .arg(trimOutSec_ - trimInSec_, 0, 'f', 1));
    }
}

void MainWindow::onPlayPause() {
    if (!reader_.isOpen()) return;
    playing_ = !playing_;
    if (playing_) {
        playBtn_->setText("⏸ Pause");
        int intervalMs = std::max(14, int(std::round(1000.0 / std::max(24.0, reader_.info().fps))));
        playTimer_->start(intervalMs);
    } else {
        playBtn_->setText("▶ Play");
        playTimer_->stop();
    }
}

void MainWindow::onPlaybackTick() {
    if (!reader_.isOpen() || !playing_) return;
    DecodedFrameSet fr;
    if (!reader_.readNextFrame(fr) || (trimOutSec_ > trimInSec_ + 0.2 && fr.ptsSec > trimOutSec_)) {
        // Loop back to trimIn
        if (!reader_.seekTo(trimInSec_, fr)) {
            onPlayPause();
            return;
        }
    }
    displayFrame(fr);
}

void MainWindow::onSeekRequested(double sec) {
    if (!reader_.isOpen()) return;
    DecodedFrameSet fr;
    if (reader_.seekTo(sec, fr)) {
        displayFrame(fr);
    }
}

void MainWindow::onStepBack() { onSeekRequested(std::max(0.0, currentTimeSec_ - 1.0)); }
void MainWindow::onStepForward() { onSeekRequested(std::min(durationSec_, currentTimeSec_ + 1.0)); }

void MainWindow::onViewportModeChanged(int idx) {
    viewport_->setViewportMode(ViewportMode(idx));
    if (idx == int(ViewportMode::DirectorPreview) && keyframes_.count() > 0) {
        CameraPose p = keyframes_.evaluate(currentTimeSec_, viewport_->pose());
        viewport_->setPose(p);
        syncPoseWidgetsFromPose(p);
    }
}

void MainWindow::onAspectChanged(int idx) {
    viewport_->setPreviewAspect(aspectCombo_->itemData(idx).toDouble());
}

void MainWindow::onStabModeChanged(int idx) {
    viewport_->setStabMode(StabMode(stabCombo_->itemData(idx).toInt()));
}

void MainWindow::onProjModeChanged(int idx) {
    viewport_->setProjectionMode(ProjectionMode(projCombo_->itemData(idx).toInt()));
}

void MainWindow::onCameraSliderChanged() {
    if (updatingControls_) return;
    CameraPose p;
    p.fovDeg = double(fovSlider_->value());
    p.yawDeg = double(yawSlider_->value());
    p.pitchDeg = double(pitchSlider_->value());
    p.rollDeg = double(rollSlider_->value());
    fovValLbl_->setText(QString("%1°").arg(fovSlider_->value()));
    yawValLbl_->setText(QString("%1°").arg(yawSlider_->value()));
    pitchValLbl_->setText(QString("%1°").arg(pitchSlider_->value()));
    rollValLbl_->setText(QString("%1°").arg(rollSlider_->value()));
    viewport_->setPose(p);
}

void MainWindow::onViewportPoseChanged(const CameraPose& pose) {
    syncPoseWidgetsFromPose(pose);
}

void MainWindow::syncPoseWidgetsFromPose(const CameraPose& pose) {
    updatingControls_ = true;
    fovSlider_->setValue(int(std::round(pose.fovDeg)));
    yawSlider_->setValue(int(std::round(pose.yawDeg)));
    pitchSlider_->setValue(int(std::round(pose.pitchDeg)));
    rollSlider_->setValue(int(std::round(pose.rollDeg)));
    fovValLbl_->setText(QString("%1°").arg(int(std::round(pose.fovDeg))));
    yawValLbl_->setText(QString("%1°").arg(int(std::round(pose.yawDeg))));
    pitchValLbl_->setText(QString("%1°").arg(int(std::round(pose.pitchDeg))));
    rollValLbl_->setText(QString("%1°").arg(int(std::round(pose.rollDeg))));
    updatingControls_ = false;
}

void MainWindow::onResetCamera() {
    CameraPose p{0.0, 0.0, 0.0, 100.0};
    viewport_->setPose(p);
    syncPoseWidgetsFromPose(p);
}

void MainWindow::onMarkView() {
    if (!reader_.isOpen()) return;
    CameraPose p = viewport_->pose();
    CameraKeyframe kf;
    kf.timeSec = currentTimeSec_;
    kf.yawDeg = p.yawDeg;
    kf.pitchDeg = p.pitchDeg;
    kf.rollDeg = p.rollDeg;
    kf.fovDeg = std::clamp(p.fovDeg, 80.0, 180.0);
    kf.ease = EaseType(easeCombo_->currentData().toInt());

    selectedKfIdx_ = keyframes_.addOrUpdate(kf);
    timeline_->setSelectedKeyframe(selectedKfIdx_);
    timeline_->update();
    refreshKeyframeTable();
    statusBar()->showMessage(QString("Marked View #%1 at %2 (Yaw %3°, Pitch %4°, FOV %5°)")
        .arg(selectedKfIdx_ + 1).arg(fmtTimecode(kf.timeSec))
        .arg(kf.yawDeg, 0, 'f', 1).arg(kf.pitchDeg, 0, 'f', 1).arg(kf.fovDeg, 0, 'f', 0), 4000);
}

void MainWindow::onDeleteSelectedView() {
    if (selectedKfIdx_ >= 0 && selectedKfIdx_ < keyframes_.count()) {
        keyframes_.removeAt(selectedKfIdx_);
        selectedKfIdx_ = -1;
        timeline_->setSelectedKeyframe(-1);
        timeline_->update();
        refreshKeyframeTable();
    }
}

void MainWindow::onClearAllViews() {
    keyframes_.clear();
    selectedKfIdx_ = -1;
    timeline_->setSelectedKeyframe(-1);
    timeline_->update();
    refreshKeyframeTable();
}

void MainWindow::refreshKeyframeTable() {
    kfTable_->setRowCount(keyframes_.count());
    for (int i = 0; i < keyframes_.count(); i++) {
        const auto& k = keyframes_.at(i);
        kfTable_->setItem(i, 0, new QTableWidgetItem(fmtTimecode(k.timeSec)));
        kfTable_->setItem(i, 1, new QTableWidgetItem(QString("%1°").arg(k.yawDeg, 0, 'f', 0)));
        kfTable_->setItem(i, 2, new QTableWidgetItem(QString("%1°").arg(k.pitchDeg, 0, 'f', 0)));
        kfTable_->setItem(i, 3, new QTableWidgetItem(QString("%1°").arg(k.fovDeg, 0, 'f', 0)));
    }
    if (selectedKfIdx_ >= 0 && selectedKfIdx_ < keyframes_.count()) {
        kfTable_->selectRow(selectedKfIdx_);
    }
}

void MainWindow::onViewTableClicked(int row, int col) {
    Q_UNUSED(col);
    if (row < 0 || row >= keyframes_.count()) return;
    selectedKfIdx_ = row;
    timeline_->setSelectedKeyframe(row);
    const auto& k = keyframes_.at(row);
    CameraPose p{k.yawDeg, k.pitchDeg, k.rollDeg, k.fovDeg};
    viewport_->setPose(p);
    syncPoseWidgetsFromPose(p);
    easeCombo_->setCurrentIndex(int(k.ease));
    onSeekRequested(k.timeSec);
}

void MainWindow::onKeyframeSelectedOnTimeline(int idx) {
    if (idx < 0 || idx >= keyframes_.count()) return;
    selectedKfIdx_ = idx;
    kfTable_->selectRow(idx);
    const auto& k = keyframes_.at(idx);
    CameraPose p{k.yawDeg, k.pitchDeg, k.rollDeg, k.fovDeg};
    viewport_->setPose(p);
    syncPoseWidgetsFromPose(p);
    easeCombo_->setCurrentIndex(int(k.ease));
}

void MainWindow::onKeyframeMovedOnTimeline(int idx, double newSec) {
    keyframes_.moveKeyframe(idx, newSec);
    refreshKeyframeTable();
}

void MainWindow::onKeyframeDeletedOnTimeline(int idx) {
    keyframes_.removeAt(idx);
    selectedKfIdx_ = -1;
    timeline_->setSelectedKeyframe(-1);
    refreshKeyframeTable();
}

void MainWindow::onEaseChanged(int idx) {
    if (selectedKfIdx_ >= 0 && selectedKfIdx_ < keyframes_.count()) {
        keyframes_.at(selectedKfIdx_).ease = EaseType(easeCombo_->itemData(idx).toInt());
    }
}

void MainWindow::onSetTrimIn() {
    trimInSec_ = std::min(currentTimeSec_, std::max(0.0, trimOutSec_ - 0.5));
    timeline_->setTrimRange(trimInSec_, trimOutSec_);
    updateTimeLabel();
}

void MainWindow::onSetTrimOut() {
    trimOutSec_ = std::max(currentTimeSec_, std::min(durationSec_, trimInSec_ + 0.5));
    timeline_->setTrimRange(trimInSec_, trimOutSec_);
    updateTimeLabel();
}

void MainWindow::onResetTrim() {
    trimInSec_ = 0.0;
    trimOutSec_ = durationSec_;
    timeline_->setTrimRange(trimInSec_, trimOutSec_);
    updateTimeLabel();
}

void MainWindow::onTrimChanged(double inSec, double outSec) {
    trimInSec_ = inSec;
    trimOutSec_ = outSec;
    updateTimeLabel();
}

void MainWindow::onSaveProject() {
    if (primaryOsvPath_.empty()) return;
    std::string p = sidecarProjectPath();
    if (keyframes_.saveJson(p, trimInSec_, trimOutSec_,
                            stabCombo_->currentData().toInt(),
                            projCombo_->currentData().toInt())) {
        statusBar()->showMessage(QString("Saved %1 views to %2")
            .arg(keyframes_.count()).arg(QString::fromStdString(p)), 5000);
    } else {
        QMessageBox::warning(this, "Save Failed", "Could not write project JSON file.");
    }
}

void MainWindow::onOpenExportDialog(int defaultTab) {
    if (primaryOsvPath_.empty()) {
        QMessageBox::information(this, "No Video Loaded", "Please open a DJI Avata 360 .OSV file first.");
        return;
    }
    if (playing_) onPlayPause();

    ExportConfig cfg;
    cfg.inputOsvPath = primaryOsvPath_;
    cfg.mode = (defaultTab == 0) ? ExportMode::Panoramic360 : ExportMode::NormalReframe;
    cfg.trimInSec = trimInSec_;
    cfg.trimOutSec = trimOutSec_;
    cfg.stabMode = StabMode(stabCombo_->currentData().toInt());
    cfg.projMode = ProjectionMode(projCombo_->currentData().toInt());
    cfg.fallbackPose = viewport_->pose();
    cfg.keyframes = keyframes_;

    ExportDialog dlg(cfg, this);
    dlg.exec();
}

void MainWindow::keyPressEvent(QKeyEvent* ev) {
    if (ev->key() == Qt::Key_Space) { onPlayPause(); return; }
    if (ev->key() == Qt::Key_K) { onMarkView(); return; }
    if (ev->key() == Qt::Key_I) { onSetTrimIn(); return; }
    if (ev->key() == Qt::Key_O) { onSetTrimOut(); return; }
    if (ev->key() == Qt::Key_R) { onResetCamera(); return; }
    if (ev->key() == Qt::Key_Left) {
        double step = (ev->modifiers() & Qt::ShiftModifier) ? 0.1 : 1.0;
        onSeekRequested(std::max(0.0, currentTimeSec_ - step));
        return;
    }
    if (ev->key() == Qt::Key_Right) {
        double step = (ev->modifiers() & Qt::ShiftModifier) ? 0.1 : 1.0;
        onSeekRequested(std::min(durationSec_, currentTimeSec_ + step));
        return;
    }
    QMainWindow::keyPressEvent(ev);
}

} // namespace a360
