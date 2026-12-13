#include "SegmentedControl.h"

#include <QButtonGroup>
#include <QGridLayout>
#include <QKeyEvent>
#include <QPushButton>
#include <QStyle>

SegmentedControl::SegmentedControl(int columns, QWidget *parent)
    : QWidget(parent), m_group(new QButtonGroup(this)), m_layout(new QGridLayout(this)), m_columns(columns)
{
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(6);
    // Exclusivity is managed by hand so "none selected" is possible.
    m_group->setExclusive(false);
    connect(m_group, &QButtonGroup::idClicked, this, [this](int id) {
        setCurrent(id);
        emit activated(id);
    });
}

QPushButton *SegmentedControl::addOption(int id, const QString &text, const QString &toolTip)
{
    auto *b = new QPushButton(text, this);
    b->setCheckable(true);
    b->setFocusPolicy(Qt::StrongFocus);
    b->setProperty("role", "segment");
    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    if (!toolTip.isEmpty()) b->setToolTip(toolTip);
    m_group->addButton(b, id);
    b->installEventFilter(this);
    m_order << b;
    const int n = m_count++;
    if (m_columns <= 0)
        m_layout->addWidget(b, 0, n);
    else
        m_layout->addWidget(b, n / m_columns, n % m_columns);
    return b;
}

void SegmentedControl::setCurrent(int id)
{
    for (QAbstractButton *b : m_group->buttons()) {
        const bool on = m_group->id(b) == id;
        if (b->isChecked() != on) b->setChecked(on);
    }
}

void SegmentedControl::setPending(int id)
{
    m_pending = id;
    for (QAbstractButton *b : m_group->buttons()) {
        const bool on = m_group->id(b) == id;
        if (b->property("pending").toBool() == on) continue;
        b->setProperty("pending", on);
        b->style()->unpolish(b);
        b->style()->polish(b);
    }
}

int SegmentedControl::current() const
{
    for (QAbstractButton *b : m_group->buttons())
        if (b->isChecked()) return m_group->id(b);
    return -1;
}

QPushButton *SegmentedControl::button(int id) const
{
    return qobject_cast<QPushButton *>(m_group->button(id));
}

int SegmentedControl::count() const
{
    return m_count;
}

bool SegmentedControl::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent *>(event)->key();
        int step = 0;
        if (key == Qt::Key_Left || key == Qt::Key_Up) step = -1;
        if (key == Qt::Key_Right || key == Qt::Key_Down) step = 1;
        const int i = m_order.indexOf(static_cast<QPushButton *>(watched));
        if (static_cast<QKeyEvent *>(event)->modifiers() != Qt::NoModifier) step = 0;
        if (step != 0 && event->type() == QEvent::ShortcutOverride) {
            event->accept();  // the arrows are ours, not the window's aim shortcuts
            return true;
        }
        if (step != 0 && i >= 0 && !m_order.isEmpty()) {
            const int n = int(m_order.size());
            for (int k = 1; k < n; ++k) {
                QPushButton *next = m_order[((i + step * k) % n + n) % n];
                if (next->isEnabled() && next->isVisible()) {
                    next->setFocus(Qt::TabFocusReason);
                    break;
                }
            }
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}
