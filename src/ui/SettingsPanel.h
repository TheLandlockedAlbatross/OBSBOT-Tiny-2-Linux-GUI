#pragma once
// Everything not touched on every call: picture, AI and voice, movement, and
// the camera's own stored settings. It takes the place of the control cards
// beside (or under) the picture, so the picture stays in view while image
// settings change it. One action away (the Settings button, Ctrl+,), no
// dialogs; Esc goes back.
//
// Pages are built from the settings table: each page lists sections of
// controls, and any setting of the page's group that no section names is
// added to a last "More" section, so a new table row shows up on its own.

#include "CameraClient.h"
#include "Panels.h"

#include <QHash>
#include <array>
#include <QWidget>
#include <functional>

class ControlRow;
class JogPad;
class Jogger;
class QLineEdit;
class QScrollArea;
class QStackedWidget;
class SegmentedControl;

// The camera's three preset slots (stored in the camera).
class CameraPresetsCard : public Card {
    Q_OBJECT
public:
    explicit CameraPresetsCard(obsbot::CameraClient *client, QWidget *parent = nullptr);
    void refresh();
    void save(int slot);
    void startRename(int slot);
    void finishRename(bool keep);
    void remove(int slot);
    void go(int slot);

    QPushButton *goButton(int slot) const { return m_rows[slot].go; }
    QPushButton *saveButton(int slot) const { return m_rows[slot].save; }
    QPushButton *renameButton(int slot) const { return m_rows[slot].rename; }
    QPushButton *deleteButton(int slot) const { return m_rows[slot].del; }
    QLineEdit *nameEdit(int slot) const { return m_rows[slot].edit; }
    QLabel *hint() const { return m_hint; }
    QLabel *status() const { return m_status; }
    QList<QWidget *> focusOrder() const;
    // "1 · Desk" for a slot with a name, "1 · No name", or "1 · Empty".
    static QString slotText(int slot, const std::optional<obsbot::CameraPreset> &p);

signals:
    void message(const QString &text, bool error);
    void undoable(const QString &text, std::function<void()> undo);

protected:
    bool eventFilter(QObject *obj, QEvent *e) override;

private:
    std::optional<obsbot::CameraPreset> preset(int slot) const;
    struct Row {
        QPushButton *go = nullptr, *save = nullptr, *rename = nullptr, *del = nullptr;
        QLineEdit *edit = nullptr;
    };
    obsbot::CameraClient *m_client;
    std::array<Row, obsbot::kCameraPresetSlots> m_rows;
    QLabel *m_hint;
    QLabel *m_status;
    int m_renaming = -1;
    int m_lastSlot = -1;          // the slot the last request touched (shown pending)
    std::optional<QString> m_error;  // the last failure, until the next action here
};

// The position the camera points to when it powers on (stored in the camera).
class StartPositionCard : public Card {
    Q_OBJECT
public:
    explicit StartPositionCard(obsbot::CameraClient *client, QWidget *parent = nullptr);
    void refresh();
    void setHere();
    void resetToDefault();

    QLabel *value() const { return m_value; }
    QLabel *hint() const { return m_hint; }
    QPushButton *goButton() const { return m_go; }
    QPushButton *setButton() const { return m_set; }
    QPushButton *resetButton() const { return m_reset; }
    QList<QWidget *> focusOrder() const { return {m_go, m_set, m_reset}; }

signals:
    void message(const QString &text, bool error);
    void undoable(const QString &text, std::function<void()> undo);

private:
    obsbot::CameraClient *m_client;
    QLabel *m_value, *m_hint;
    QPushButton *m_go, *m_set, *m_reset;
    std::optional<QString> m_error;
};

class SettingsPanel : public QWidget {
    Q_OBJECT
public:
    enum Page { PicturePage, AiPage, MovementPage, DevicePage, PageCount };
    Q_ENUM(Page)

    SettingsPanel(obsbot::CameraClient *client, Jogger *jogger, QWidget *parent = nullptr);
    void setPage(Page p);
    Page page() const { return m_page; }
    static QString pageKey(Page p);  // "picture", "ai", "movement", "device"
    static std::optional<Page> pageFromKey(const QString &key);
    // Redraws the page in view (cheap enough to call on every state change).
    void refresh();

    ControlRow *row(obsbot::Control c) const { return m_rows.value(int(c)); }
    Card *sectionOf(obsbot::Control c) const { return m_sectionOf.value(int(c)); }
    Page pageOf(obsbot::Control c) const;
    QScrollArea *pageArea(Page p) const { return m_areas[p]; }
    SegmentedControl *tabs() const { return m_tabs; }
    QPushButton *closeButton() const { return m_close; }
    CameraPresetsCard *presetsCard() const { return m_presets; }
    StartPositionCard *startCard() const { return m_start; }
    JogPad *jogPad() const { return m_pad; }
    QList<Card *> cards(Page p) const { return m_cards[p]; }
    // Focusable widgets in reading order: tabs, close, then the page in view.
    QList<QWidget *> focusOrder() const;
    QList<QWidget *> pageFocusOrder(Page p) const;
    static QString storedNote() { return QStringLiteral("Stored in the camera"); }

signals:
    void closeRequested();
    void pageChanged(Page p);
    void message(const QString &text, bool error);
    void undoable(const QString &text, std::function<void()> undo);

protected:
    void showEvent(QShowEvent *e) override;

private:
    struct Section {
        QString title;
        bool stored;  // kept in the camera itself
        QList<obsbot::Control> controls;
    };
    QWidget *buildPage(Page p);
    Card *addSection(QWidget *page, Page p, const Section &s);
    void refreshDeviceInfo();

    obsbot::CameraClient *m_client;
    Jogger *m_jogger;
    Page m_page = PicturePage;
    SegmentedControl *m_tabs;
    QPushButton *m_close;
    QStackedWidget *m_stack;
    std::array<QScrollArea *, PageCount> m_areas{};
    std::array<QList<Card *>, PageCount> m_cards;
    std::array<QList<QWidget *>, PageCount> m_order;  // focusables per page, reading order
    QHash<int, ControlRow *> m_rows;
    QHash<int, Card *> m_sectionOf;
    QHash<int, Page> m_pageOf;
    CameraPresetsCard *m_presets = nullptr;
    StartPositionCard *m_start = nullptr;
    JogPad *m_pad = nullptr;
    std::array<QLabel *, 4> m_info{};  // model, firmware, serial, name
};
