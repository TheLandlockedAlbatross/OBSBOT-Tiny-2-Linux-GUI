#pragma once

#include "CameraClient.h"
#include "PresetStore.h"

#include <QMainWindow>
#include <QTimer>
#include <functional>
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
class SettingsPanel;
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
    // Below this width the cards go under the picture (unless they fit beside it).
    static constexpr int kNarrowWidth = 980;
    static constexpr int kMinWidth = 520;
    static constexpr int kMinHeight = 400;
    static constexpr int kMinPreviewHeight = 90;

    // How the controls are placed for the current window size.
    enum class Arrangement { Side, SideColumns, Below };

    // `action`, if given, is a button next to the message ("Undo", "Try again").
    void showMessage(const QString &text, bool error);
    void showMessage(const QString &text, bool error, const QString &action, std::function<void()> onAction);
    void setPreviewOn(bool on);
    void setMirrored(bool on);
    void toggleHelp();
    // The settings panel takes the place of the control cards (the picture
    // stays). Opening it moves focus into it; closing returns to the button.
    void setSettingsOpen(bool open);
    bool settingsOpen() const { return m_settingsOpen; }
    // Ctrl+Z: undo the last saved position, camera preset or start position.
    bool undoLast();
    bool isNarrow() const { return m_narrow; }
    bool helpVisible() const;
    Arrangement arrangement() const { return m_arrangement; }
    int cardColumns() const { return m_columns; }
    // A standing notice (e.g. two cameras) shown whenever no message is up.
    QString notice() const { return m_notice; }
    QLabel *noticeBar() const { return m_noticeBar; }

    // For tests and screenshots.
    TrackingCard *trackingCard() const { return m_tracking; }
    AimCard *aimCard() const { return m_aim; }
    ZoomCard *zoomCard() const { return m_zoom; }
    PresetsBar *presetsBar() const { return m_presets; }
    PreviewWidget *previewWidget() const { return m_preview; }
    QLabel *messageLabel() const { return m_message; }
    QPushButton *messageAction() const { return m_messageAction; }
    QLabel *connectionPill() const { return m_pillConn; }
    QLabel *runPill() const { return m_pillRun; }
    QLabel *trackingPill() const { return m_pillTrack; }
    QPushButton *powerButton() const { return m_power; }
    QPushButton *previewButton() const { return m_previewBtn; }
    QPushButton *mirrorButton() const { return m_mirrorBtn; }
    QPushButton *helpButton() const { return m_helpBtn; }
    QPushButton *settingsButton() const { return m_settingsBtn; }
    SettingsPanel *settingsPanel() const { return m_settingsPanel; }
    QScrollArea *cardsArea() const { return m_scroll; }
    QWidget *header() const { return m_header; }
    QFrame *helpSheet() const { return m_help; }

public slots:
    void refresh();

protected:
    void resizeEvent(QResizeEvent *e) override;
    void closeEvent(QCloseEvent *e) override;
    void changeEvent(QEvent *e) override;
    bool eventFilter(QObject *obj, QEvent *e) override;

private:
    void buildUi();
    void buildShortcuts();
    void applyLayout(bool force = false);
    void layoutWithSettings();
    void setUndo(const QString &text, std::function<void()> undo);
    void placeCards(int columns);
    void updateOverlay();
    void updateHeader();
    void updateNotice();
    void updateTitle();
    void placeHelp();
    void sleepKey(bool shift);
    void setMessageText(const QString &text, bool error);
    QWidget *buildHelp();

    obsbot::CameraClient *m_client;
    PreviewSource *m_source;
    QSettings *m_settings;
    std::unique_ptr<obsbot::PresetStore> m_store;

    QWidget *m_root = nullptr;
    QWidget *m_header = nullptr;
    QLabel *m_model = nullptr;
    QLabel *m_firmware = nullptr;
    QLabel *m_pillConn = nullptr;
    QLabel *m_pillRun = nullptr;
    QLabel *m_pillTrack = nullptr;
    QLabel *m_dotTrack = nullptr;
    QPushButton *m_previewBtn = nullptr;
    QPushButton *m_mirrorBtn = nullptr;
    QPushButton *m_power = nullptr;
    QPushButton *m_helpBtn = nullptr;
    QPushButton *m_settingsBtn = nullptr;
    SettingsPanel *m_settingsPanel = nullptr;
    bool m_settingsOpen = false;
    std::function<void()> m_undo;  // the last thing Ctrl+Z puts back
    bool m_undoInCamera = false;   // m_undo writes to the camera (not this app's positions)

    QWidget *m_bodyWidget = nullptr;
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
    QWidget *m_footer = nullptr;

    QLabel *m_message = nullptr;
    QPushButton *m_messageAction = nullptr;
    std::function<void()> m_onMessageAction;
    QString m_messageFull;
    bool m_messageError = false;
    QString m_notice;
    QLabel *m_noticeBar = nullptr;
    QTimer m_messageTimer;
    bool m_narrow = false;
    int m_columns = 0;
    Arrangement m_arrangement = Arrangement::Side;
    QSize m_laidOutFor;
};
