#pragma once
#include <QDialog>
#include <QTabWidget>
#include <QComboBox>
#include <QSpinBox>
#include <QCheckBox>
#include <QLineEdit>
#include <QProgressBar>
#include <QLabel>
#include <QPushButton>
#include <thread>
#include <atomic>
#include "render/OffscreenExporter.h"

namespace a360 {

class ExportDialog : public QDialog {
    Q_OBJECT
public:
    explicit ExportDialog(const ExportConfig& baseConfig, QWidget* parent = nullptr);
    ~ExportDialog() override;

protected:
    void closeEvent(QCloseEvent* ev) override;

private slots:
    void onBrowseOutput();
    void onModeOrPresetChanged();
    void onStartExport();
    void onCancelExport();

private:
    void updateSuggestedOutputPath();
    ExportConfig buildConfig() const;

    ExportConfig baseCfg_;

    QTabWidget* tabs_ = nullptr;
    // Tab 0: 360 Panoramic
    QComboBox* res360Combo_ = nullptr;
    QComboBox* codec360Combo_ = nullptr;
    QComboBox* fps360Combo_ = nullptr;
    QSpinBox* bitrate360Spin_ = nullptr;
    QCheckBox* spatial360Check_ = nullptr;

    // Tab 1: Normal Reframe
    QLabel* kfSummaryLbl_ = nullptr;
    QComboBox* resReframeCombo_ = nullptr;
    QComboBox* projReframeCombo_ = nullptr;
    QComboBox* codecReframeCombo_ = nullptr;
    QComboBox* fpsReframeCombo_ = nullptr;
    QSpinBox* bitrateReframeSpin_ = nullptr;

    // Shared
    QCheckBox* hwDecodeCheck_ = nullptr;
    QLineEdit* outPathEdit_ = nullptr;
    QPushButton* browseBtn_ = nullptr;
    QProgressBar* progressBar_ = nullptr;
    QLabel* statusLbl_ = nullptr;
    QPushButton* startBtn_ = nullptr;
    QPushButton* cancelBtn_ = nullptr;

    std::atomic<bool> cancelFlag_{false};
    std::atomic<bool> running_{false};
    std::thread worker_;
};

} // namespace a360
