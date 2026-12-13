#pragma once

#include "CameraClient.h"
#include "PresetStore.h"

#include <QMainWindow>
#include <QTimer>
#include <memory>

class AimCard;
class PresetsBar;
class PreviewSource;
class PreviewWidget;
class QBoxLayout;
class QFrame;
class QGridLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class QSettings;
class TrackingCard;
class ZoomCard;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(obsbot::CameraClient *client, PreviewSource *preview, QSettings *settings, QWidget *parent = nullptr);
    ~MainWindow() override;

    // Positive yaw turns the camera toward the LEFT of the unmirrored picture
    // (checked against a real Tiny 2), so "right" on screen is negative yaw
    // unless the preview is mirrored.
    static constexpr int kYawSignUnmirrored = -1;
    static constexpr int kNarrowWidth = 980;

    void showMessage(const QString &text, bool error);
    void setPreviewOn(bool on);
    void setMirrored(bool on);
    void toggleHelp();
    bool isNarrow() const { return m_narrow; }
    bool helpVisible() const;

    // For tests and screenshots.
    TrackingCard *trackingCard() const { return m_tracking; }
    AimCard *aimCard() const { return m_aim; }
    ZoomCard *zoomCard() const { return m_zoom; }
    PresetsBar *presetsBar() const { return m_presets; }
    PreviewWidget *previewWidget() const { return m_preview; }
    QLabel *messageLabel() const { return m_message; }
    QLabel *connectionPill() const { return m_pillConn; }
    QLabel *runPill() const { return m_pillRun; }
    QLabel *trackingPill() const { return m_pillTrack; }
    QPushButton *powerButton() const { return m_power; }
    QPushButton *previewButton() const { return m_previewBtn; }

public slots:
    void refresh();

protected:
    void resizeEvent(QResizeEvent *e) override;
    void closeEvent(QCloseEvent *e) override;

private:
    void buildUi();
    void buildShortcuts();
    void applyLayout(bool force = false);
    void updateOverlay();
    void updateHeader();
    QWidget *buildHelp();

    obsbot::CameraClient *m_client;
    PreviewSource *m_source;
    QSettings *m_settings;
    std::unique_ptr<obsbot::PresetStore> m_store;

    QWidget *m_header = nullptr;
    QLabel *m_model = nullptr;
    QLabel *m_firmware = nullptr;
    QLabel *m_pillConn = nullptr;
    QLabel *m_pillRun = nullptr;
    QLabel *m_pillTrack = nullptr;
    QPushButton *m_previewBtn = nullptr;
    QPushButton *m_mirrorBtn = nullptr;
    QPushButton *m_power = nullptr;

    QBoxLayout *m_body = nullptr;
    QWidget *m_previewBox = nullptr;
    PreviewWidget *m_preview = nullptr;
    QFrame *m_help = nullptr;
    QScrollArea *m_scroll = nullptr;
    QWidget *m_panel = nullptr;
    QGridLayout *m_grid = nullptr;
    TrackingCard *m_tracking = nullptr;
    AimCard *m_aim = nullptr;
    ZoomCard *m_zoom = nullptr;
    PresetsBar *m_presets = nullptr;

    QLabel *m_message = nullptr;
    QTimer m_messageTimer;
    bool m_narrow = false;
    int m_columns = 0;
};
