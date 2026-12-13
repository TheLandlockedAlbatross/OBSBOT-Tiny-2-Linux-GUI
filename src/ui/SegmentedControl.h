#pragma once
// A row (or grid) of mutually exclusive buttons. setCurrent() reflects the
// camera's state without emitting; activated() fires only on user clicks.

#include <QWidget>

class QButtonGroup;
class QGridLayout;
class QPushButton;

class SegmentedControl : public QWidget {
    Q_OBJECT
public:
    explicit SegmentedControl(int columns = 0, QWidget *parent = nullptr);  // 0 = one row

    QPushButton *addOption(int id, const QString &text, const QString &toolTip = {});
    void setCurrent(int id);  // -1 = none (the confirmed choice: white outline)
    // An option asked for but not confirmed yet (red dashed outline); -1 = none.
    void setPending(int id);
    int pending() const { return m_pending; }
    int current() const;
    QPushButton *button(int id) const;
    int count() const;

signals:
    void activated(int id);

protected:
    // One tab stop for the whole control; the arrow keys move between options
    // in reading order (Left/Up back, Right/Down on), wrapping round.
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QList<QPushButton *> m_order;
    QButtonGroup *m_group;
    QGridLayout *m_layout;
    int m_columns;
    int m_count = 0;
    int m_pending = -1;
};
