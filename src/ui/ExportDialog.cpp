#include "ExportDialog.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QFileDialog>
#include <QMessageBox>
#include <QCloseEvent>
#include <QMetaObject>
#include <filesystem>

namespace fs = std::filesystem;

namespace a360 {

ExportDialog::ExportDialog(const ExportConfig& baseConfig, QWidget* parent)
    : QDialog(parent), baseCfg_(baseConfig) {
    setWindowTitle("Export Video — Avata360 Studio");
    setMinimumWidth(560);

    auto* mainLay = new QVBoxLayout(this);
    mainLay->setSpacing(12);

    // Trim summary banner
    double dur = (baseCfg_.trimOutSec > baseCfg_.trimInSec)
                     ? (baseCfg_.trimOutSec - baseCfg_.trimInSec) : 0.0;
    auto* trimLbl = new QLabel(QString("Source: %1   |   Range: %2s → %3s (%4s)")
        .arg(QString::fromStdString(fs::path(baseCfg_.inputOsvPath).filename().string()))
        .arg(baseCfg_.trimInSec, 0, 'f', 1)
        .arg(baseCfg_.trimOutSec, 0, 'f', 1)
        .arg(dur, 0, 'f', 1));
    trimLbl->setStyleSheet("color: #94a3b8; font-size: 12px;");
    mainLay->addWidget(trimLbl);

    tabs_ = new QTabWidget(this);

    // ===== TAB 0: YouTube 360° Panoramic MP4 =====
    auto* tab360 = new QWidget();
    auto* f360 = new QFormLayout(tab360);
    f360->setSpacing(10);

    res360Combo_ = new QComboBox();
    res360Combo_->addItem("8K Panoramic (7680 × 3840) — Best YouTube 360°", 0);
    res360Combo_->addItem("5.7K Panoramic (5760 × 2880) — Balanced", 1);
    res360Combo_->addItem("4K Panoramic (3840 × 1920) — Fast Upload", 2);
    res360Combo_->setCurrentIndex(2); // Default 4K, 1 click for 8K

    codec360Combo_ = new QComboBox();
#ifdef __APPLE__
    codec360Combo_->addItem("HEVC 10-bit (Apple VideoToolbox) — Recommended", int(VideoCodecChoice::HevcNvenc10Bit));
    codec360Combo_->addItem("HEVC 8-bit (Apple VideoToolbox)", int(VideoCodecChoice::HevcNvenc8Bit));
    codec360Combo_->addItem("H.264 (Apple VideoToolbox — Max 4K)", int(VideoCodecChoice::H264Nvenc));
#else
    codec360Combo_->addItem("HEVC 10-bit (NVIDIA NVENC) — Recommended", int(VideoCodecChoice::HevcNvenc10Bit));
    codec360Combo_->addItem("HEVC 8-bit (NVIDIA NVENC)", int(VideoCodecChoice::HevcNvenc8Bit));
    codec360Combo_->addItem("H.264 (NVIDIA NVENC — Max 4K)", int(VideoCodecChoice::H264Nvenc));
#endif
    codec360Combo_->addItem("HEVC 10-bit (CPU libx265)", int(VideoCodecChoice::SoftwareX265));

    fps360Combo_ = new QComboBox();
    fps360Combo_->addItem("Original (59.94 fps)", 0);
    fps360Combo_->addItem("30 fps", 30);

    bitrate360Spin_ = new QSpinBox();
    bitrate360Spin_->setRange(20, 400);
    bitrate360Spin_->setSuffix(" Mbps");
    bitrate360Spin_->setValue(80);

    spatial360Check_ = new QCheckBox("Inject YouTube / VLC 360° Spherical Metadata (uuid)");
    spatial360Check_->setChecked(true);

    f360->addRow("Resolution:", res360Combo_);
    f360->addRow("Encoder:", codec360Combo_);
    f360->addRow("Frame Rate:", fps360Combo_);
    f360->addRow("Target Bitrate:", bitrate360Spin_);
    f360->addRow("", spatial360Check_);
    tabs_->addTab(tab360, "YouTube 360° Panoramic MP4");

    // ===== TAB 1: Normal Reframed Video MP4 =====
    auto* tabRef = new QWidget();
    auto* fRef = new QFormLayout(tabRef);
    fRef->setSpacing(10);

    int kfCount = baseCfg_.keyframes.count();
    kfSummaryLbl_ = new QLabel(kfCount > 0
        ? QString("Using %1 marked Camera Views (smooth keyframe interpolation, 80°–180° FOV).").arg(kfCount)
        : "No Camera Views marked yet — will export using your current viewport angle & FOV.");
    kfSummaryLbl_->setWordWrap(true);
    kfSummaryLbl_->setStyleSheet(kfCount > 0 ? "color: #38bdf8; font-weight: bold;" : "color: #fbbf24;");

    resReframeCombo_ = new QComboBox();
    resReframeCombo_->addItem("4K Landscape 16:9 (3840 × 2160)", 0);
    resReframeCombo_->addItem("1080p Landscape 16:9 (1920 × 1080)", 1);
    resReframeCombo_->addItem("4K Vertical 9:16 (2160 × 3840 — Reels/Shorts)", 2);
    resReframeCombo_->addItem("1080p Vertical 9:16 (1080 × 1920 — Reels/Shorts)", 3);

    projReframeCombo_ = new QComboBox();
    projReframeCombo_->addItem("UltraView Auto (Natural 80° → Wide 180°)", int(ProjectionMode::UltraView));
    projReframeCombo_->addItem("Rectilinear (Straight Lines)", int(ProjectionMode::Rectilinear));
    projReframeCombo_->addItem("Stereographic (Ultra-Wide / Little Planet)", int(ProjectionMode::Stereographic));
    projReframeCombo_->setCurrentIndex(int(baseCfg_.projMode));

    codecReframeCombo_ = new QComboBox();
#ifdef __APPLE__
    codecReframeCombo_->addItem("HEVC 10-bit (Apple VideoToolbox)", int(VideoCodecChoice::HevcNvenc10Bit));
    codecReframeCombo_->addItem("H.264 (Apple VideoToolbox — Universal MP4)", int(VideoCodecChoice::H264Nvenc));
    codecReframeCombo_->addItem("HEVC 8-bit (Apple VideoToolbox)", int(VideoCodecChoice::HevcNvenc8Bit));
#else
    codecReframeCombo_->addItem("HEVC 10-bit (NVIDIA NVENC)", int(VideoCodecChoice::HevcNvenc10Bit));
    codecReframeCombo_->addItem("H.264 (NVIDIA NVENC — Universal MP4)", int(VideoCodecChoice::H264Nvenc));
    codecReframeCombo_->addItem("HEVC 8-bit (NVIDIA NVENC)", int(VideoCodecChoice::HevcNvenc8Bit));
#endif
    codecReframeCombo_->addItem("HEVC 10-bit (CPU libx265)", int(VideoCodecChoice::SoftwareX265));

    fpsReframeCombo_ = new QComboBox();
    fpsReframeCombo_->addItem("Original (59.94 fps)", 0);
    fpsReframeCombo_->addItem("30 fps", 30);

    bitrateReframeSpin_ = new QSpinBox();
    bitrateReframeSpin_->setRange(15, 250);
    bitrateReframeSpin_->setSuffix(" Mbps");
    bitrateReframeSpin_->setValue(65);

    fRef->addRow("Camera Path:", kfSummaryLbl_);
    fRef->addRow("Resolution:", resReframeCombo_);
    fRef->addRow("Lens Projection:", projReframeCombo_);
    fRef->addRow("Encoder:", codecReframeCombo_);
    fRef->addRow("Frame Rate:", fpsReframeCombo_);
    fRef->addRow("Target Bitrate:", bitrateReframeSpin_);
    tabs_->addTab(tabRef, "Normal Video MP4 (Marked Views)");

    if (baseCfg_.mode == ExportMode::NormalReframe) tabs_->setCurrentIndex(1);
    mainLay->addWidget(tabs_);

#ifdef __APPLE__
    hwDecodeCheck_ = new QCheckBox("Use Multi-Threaded Apple Silicon Decoding");
#else
    hwDecodeCheck_ = new QCheckBox("Use NVIDIA NVDEC Hardware Decoding (faster export)");
#endif
    hwDecodeCheck_->setChecked(true);
    mainLay->addWidget(hwDecodeCheck_);

    // Output file row
    auto* outRow = new QHBoxLayout();
    outPathEdit_ = new QLineEdit();
    browseBtn_ = new QPushButton("Browse...");
    outRow->addWidget(new QLabel("Output MP4:"));
    outRow->addWidget(outPathEdit_, 1);
    outRow->addWidget(browseBtn_);
    mainLay->addLayout(outRow);

    // Progress bar & status
    progressBar_ = new QProgressBar();
    progressBar_->setRange(0, 100);
    progressBar_->setValue(0);
#ifdef __APPLE__
    statusLbl_ = new QLabel("Ready to export on Apple Silicon (VideoToolbox).");
#else
    statusLbl_ = new QLabel("Ready to export on NVIDIA RTX GPU.");
#endif
    statusLbl_->setStyleSheet("color: #cbd5e1;");
    mainLay->addWidget(progressBar_);
    mainLay->addWidget(statusLbl_);

    // Action buttons
    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();
    cancelBtn_ = new QPushButton("Close");
    startBtn_ = new QPushButton("Start Export");
    startBtn_->setStyleSheet("background-color: #0284c7; color: white; font-weight: bold; padding: 8px 20px; border-radius: 6px;");
    btnRow->addWidget(cancelBtn_);
    btnRow->addWidget(startBtn_);
    mainLay->addLayout(btnRow);

    connect(browseBtn_, &QPushButton::clicked, this, &ExportDialog::onBrowseOutput);
    connect(tabs_, &QTabWidget::currentChanged, this, &ExportDialog::onModeOrPresetChanged);
    connect(res360Combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &ExportDialog::onModeOrPresetChanged);
    connect(resReframeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &ExportDialog::onModeOrPresetChanged);
    connect(startBtn_, &QPushButton::clicked, this, &ExportDialog::onStartExport);
    connect(cancelBtn_, &QPushButton::clicked, this, &ExportDialog::onCancelExport);

    onModeOrPresetChanged();
}

ExportDialog::~ExportDialog() {
    cancelFlag_.store(true);
    if (worker_.joinable()) worker_.join();
}

void ExportDialog::closeEvent(QCloseEvent* ev) {
    if (running_.load()) {
        cancelFlag_.store(true);
        statusLbl_->setText("Cancelling export...");
        ev->ignore();
        return;
    }
    QDialog::closeEvent(ev);
}

void ExportDialog::onModeOrPresetChanged() {
    if (tabs_->currentIndex() == 0) {
        int r = res360Combo_->currentIndex();
        if (r == 0) { // 8K
            bitrate360Spin_->setValue(180);
            if (codec360Combo_->currentData().toInt() == int(VideoCodecChoice::H264Nvenc)) {
                codec360Combo_->setCurrentIndex(0); // H.264 NVENC max is 4096px wide
            }
        } else if (r == 1) {
            bitrate360Spin_->setValue(120);
        } else {
            bitrate360Spin_->setValue(80);
        }
    } else {
        int r = resReframeCombo_->currentIndex();
        bitrateReframeSpin_->setValue((r == 0 || r == 2) ? 65 : 28);
    }
    updateSuggestedOutputPath();
}

void ExportDialog::updateSuggestedOutputPath() {
    fs::path p(baseCfg_.inputOsvPath);
    std::string suffix;
    if (tabs_->currentIndex() == 0) {
        int r = res360Combo_->currentIndex();
        suffix = (r == 0) ? "_360_8K.mp4" : (r == 1 ? "_360_5.7K.mp4" : "_360_4K.mp4");
    } else {
        int r = resReframeCombo_->currentIndex();
        suffix = (r == 0) ? "_normal_4K.mp4" : (r == 1 ? "_normal_1080p.mp4" : (r == 2 ? "_vertical_4K.mp4" : "_vertical_1080p.mp4"));
    }
    fs::path out = p.parent_path() / (p.stem().string() + suffix);
    outPathEdit_->setText(QString::fromStdString(out.string()));
}

void ExportDialog::onBrowseOutput() {
    QString path = QFileDialog::getSaveFileName(this, "Save Exported MP4", outPathEdit_->text(), "MP4 Video (*.mp4)");
    if (!path.isEmpty()) {
        if (!path.endsWith(".mp4", Qt::CaseInsensitive)) path += ".mp4";
        outPathEdit_->setText(path);
    }
}

ExportConfig ExportDialog::buildConfig() const {
    ExportConfig cfg = baseCfg_;
    cfg.outputMp4Path = outPathEdit_->text().toStdString();
    cfg.useHwDecode = hwDecodeCheck_->isChecked();

    if (tabs_->currentIndex() == 0) {
        cfg.mode = ExportMode::Panoramic360;
        int r = res360Combo_->currentIndex();
        if (r == 0) { cfg.width = 7680; cfg.height = 3840; }
        else if (r == 1) { cfg.width = 5760; cfg.height = 2880; }
        else { cfg.width = 3840; cfg.height = 1920; }
        cfg.codec = VideoCodecChoice(codec360Combo_->currentData().toInt());
        if (cfg.width > 4096 && cfg.codec == VideoCodecChoice::H264Nvenc) {
            cfg.codec = VideoCodecChoice::HevcNvenc10Bit; // Safety for >4K
        }
        cfg.targetFps = fps360Combo_->currentData().toInt();
        cfg.bitrateMbps = bitrate360Spin_->value();
        cfg.injectSpatial360 = spatial360Check_->isChecked();
    } else {
        cfg.mode = ExportMode::NormalReframe;
        int r = resReframeCombo_->currentIndex();
        if (r == 0) { cfg.width = 3840; cfg.height = 2160; }
        else if (r == 1) { cfg.width = 1920; cfg.height = 1080; }
        else if (r == 2) { cfg.width = 2160; cfg.height = 3840; }
        else { cfg.width = 1080; cfg.height = 1920; }
        cfg.projMode = ProjectionMode(projReframeCombo_->currentData().toInt());
        cfg.codec = VideoCodecChoice(codecReframeCombo_->currentData().toInt());
        cfg.targetFps = fpsReframeCombo_->currentData().toInt();
        cfg.bitrateMbps = bitrateReframeSpin_->value();
        cfg.injectSpatial360 = false;
    }
    return cfg;
}

void ExportDialog::onStartExport() {
    if (running_.load()) return;
    if (outPathEdit_->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, "Missing Path", "Please choose an output MP4 path.");
        return;
    }

    ExportConfig cfg = buildConfig();
    cancelFlag_.store(false);
    running_.store(true);
    startBtn_->setEnabled(false);
    tabs_->setEnabled(false);
    browseBtn_->setEnabled(false);
    cancelBtn_->setText("Cancel Export");
    progressBar_->setValue(0);
    statusLbl_->setText("Starting GPU render...");

    if (worker_.joinable()) worker_.join();
    worker_ = std::thread([this, cfg]() {
        std::string err;
        bool ok = OffscreenExporter::runExport(
            cfg, cancelFlag_,
            [this](const ExportProgress& pr) {
                QMetaObject::invokeMethod(this, [this, pr]() {
                    int pct = (pr.totalFrames > 0) ? std::clamp(int((100.0 * pr.framesDone) / pr.totalFrames), 0, 100) : 0;
                    progressBar_->setValue(pct);
                    QString txt = QString::fromStdString(pr.statusText);
                    if (pr.fps > 0.1) {
                        txt += QString("  |  %1 fps  |  ETA %2s").arg(pr.fps, 0, 'f', 1).arg(int(pr.etaSec));
                    }
                    statusLbl_->setText(txt);
                }, Qt::QueuedConnection);
            },
            &err);

        QMetaObject::invokeMethod(this, [this, ok, err, outPath = cfg.outputMp4Path]() {
            running_.store(false);
            startBtn_->setEnabled(true);
            tabs_->setEnabled(true);
            browseBtn_->setEnabled(true);
            cancelBtn_->setText("Close");
            if (ok) {
                progressBar_->setValue(100);
                statusLbl_->setText("Export completed successfully!");
                QMessageBox::information(this, "Export Complete",
                    QString("Saved MP4 to:\n%1").arg(QString::fromStdString(outPath)));
            } else {
                statusLbl_->setText(QString("Stopped: %1").arg(QString::fromStdString(err)));
                if (!cancelFlag_.load()) {
                    QMessageBox::critical(this, "Export Error", QString::fromStdString(err));
                }
            }
        }, Qt::QueuedConnection);
    });
}

void ExportDialog::onCancelExport() {
    if (running_.load()) {
        cancelFlag_.store(true);
        statusLbl_->setText("Cancelling export...");
    } else {
        accept();
    }
}

} // namespace a360
