#include "PreviewWidget.h"

#include "Theme.h"

#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>

namespace {
QFont titleFont(const QFont &base)
{
    QFont f = base;
    f.setPixelSize(20);
    f.setBold(true);
    return f;
}
QFont detailFont(const QFont &base)
{
    QFont f = base;
    f.setPixelSize(14);
    return f;
}
}  // namespace

PreviewWidget::PreviewWidget(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_action = new QPushButton(this);
    m_action->setProperty("role", "overlay");
    m_action->setCursor(Qt::PointingHandCursor);
    m_action->hide();
    connect(m_action, &QPushButton::clicked, this, &PreviewWidget::overlayActionTriggered);
}

void PreviewWidget::setImage(const QImage &image)
{
    m_image = image;
    update();
}

void PreviewWidget::clearFrame()
{
    m_image = QImage();
    update();
}

void PreviewWidget::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    placeAction();
    emit resized(size() * devicePixelRatioF());
}

void PreviewWidget::setMirrored(bool on)
{
    m_mirrored = on;
    update();
}

void PreviewWidget::setOverlay(const QString &title, const QString &detail, bool problem)
{
    if (title == m_title && detail == m_detail && problem == m_problem) return;
    m_title = title;
    m_detail = detail;
    m_problem = problem;
    if (m_title.isEmpty()) m_action->hide();
    placeAction();
    update();
}

void PreviewWidget::setOverlayAction(const QString &text)
{
    const bool show = !text.isEmpty() && !m_title.isEmpty();
    if (m_action->text() != text) m_action->setText(text);
    m_action->setVisible(show);
    placeAction();
}

void PreviewWidget::setChips(const QString &topLeft, ChipDot dot, const QString &bottomLeft, const QString &bottomRight,
                             const QString &bottomRightShort)
{
    if (topLeft == m_chipTop && bottomLeft == m_chipBottom && dot == m_chipDot && bottomRight == m_chipBottomRight &&
        bottomRightShort == m_chipBottomRightShort)
        return;
    m_chipBottomRightShort = bottomRightShort;
    m_chipTop = topLeft;
    m_chipDot = dot;
    m_chipBottom = bottomLeft;
    m_chipBottomRight = bottomRight;
    update();
}

// Where the overlay's text ends (the button goes under it).
double PreviewWidget::overlayTextBottom() const
{
    const QRectF box = QRectF(rect()).adjusted(24, 0, -24, 0);
    const QFontMetricsF tfm(titleFont(font())), dfm(detailFont(font()));
    const QRectF detailRect =
        dfm.boundingRect(QRectF(0, 0, std::min(box.width(), 460.0), 1000), Qt::TextWordWrap, m_detail);
    const double button = m_action->isVisibleTo(this) ? m_action->sizeHint().height() + 14 : 0;
    const double total = tfm.height() + (m_detail.isEmpty() ? 0 : 10 + detailRect.height()) + button;
    return box.center().y() - total / 2 + tfm.height() + (m_detail.isEmpty() ? 0 : 10 + detailRect.height());
}

void PreviewWidget::placeAction()
{
    if (!m_action->isVisibleTo(this)) return;
    const QSize s = m_action->sizeHint();
    const double y = overlayTextBottom() + 14;
    m_action->setGeometry(int(width() / 2.0 - s.width() / 2.0), int(std::min(y, height() - s.height() - 4.0)),
                          s.width(), s.height());
}

double PreviewWidget::chipWidth(const QString &text, ChipDot dot) const
{
    if (text.isEmpty()) return 0;
    QFont f = font();
    f.setPixelSize(12);
    f.setBold(true);
    return QFontMetricsF(f).horizontalAdvance(text) + 18 + (dot == ChipDot::None ? 0 : 14);
}

QRectF PreviewWidget::drawChip(QPainter &p, const QPointF &at, const QString &text, ChipDot dot, Qt::Alignment corner)
{
    if (text.isEmpty()) return {};
    QFont f = font();
    f.setPixelSize(12);
    f.setBold(true);
    p.setFont(f);
    const QFontMetricsF fm(f);
    const double pad = 9, dotW = dot == ChipDot::None ? 0 : 14;
    QRectF r(0, 0, fm.horizontalAdvance(text) + pad * 2 + dotW, fm.height() + 8);
    QPointF tl = at;
    if (corner & Qt::AlignBottom) tl.ry() -= r.height();
    if (corner & Qt::AlignRight) tl.rx() -= r.width();
    r.moveTopLeft(tl);
    QPainterPath path;
    path.addRoundedRect(r, r.height() / 2, r.height() / 2);
    p.fillPath(path, QColor(0, 0, 0, 185));
    const QPointF c(r.left() + pad + 3, r.center().y());
    if (dot == ChipDot::Live) {
        p.setPen(Qt::NoPen);
        p.setBrush(theme::accent());
        p.drawEllipse(c, 4, 4);
    } else if (dot == ChipDot::Pending) {
        p.setPen(QPen(theme::accent(), 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, 3.5, 3.5);
    }
    p.setPen(QColor(Qt::white));
    p.drawText(r.adjusted(pad + dotW, 0, -pad, 0), Qt::AlignVCenter | Qt::AlignLeft, text);
    return r;
}

void PreviewWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(0, 0, 0));

    QRectF target;
    if (!m_image.isNull()) {
        QSizeF s = m_image.size();
        s.scale(size(), Qt::KeepAspectRatio);
        target = QRectF(QPointF(0, 0), s);
        target.moveCenter(QRectF(rect()).center());
        if (m_mirrored) {
            p.save();
            p.translate(target.center());
            p.scale(-1, 1);
            p.translate(-target.center());
            p.drawImage(target, m_image);
            p.restore();
        } else {
            p.drawImage(target, m_image);
        }
    }

    if (!m_title.isEmpty()) {
        if (!m_image.isNull()) p.fillRect(rect(), QColor(0, 0, 0, 185));
        const QRectF box = QRectF(rect()).adjusted(24, 0, -24, 0);
        const QFont tf = titleFont(font()), df = detailFont(font());
        const QFontMetricsF tfm(tf), dfm(df);
        const QRectF detailRect =
            dfm.boundingRect(QRectF(0, 0, std::min(box.width(), 460.0), 1000), Qt::TextWordWrap, m_detail);
        const double button = m_action->isVisibleTo(this) ? m_action->sizeHint().height() + 14 : 0;
        const double total = tfm.height() + (m_detail.isEmpty() ? 0 : 10 + detailRect.height()) + button;
        double y = box.center().y() - total / 2;
        // A short rule above the title: red when something is wrong, grey otherwise.
        p.fillRect(QRectF(box.center().x() - 18, y - 14, 36, 3), m_problem ? theme::accent() : theme::line());
        p.setFont(tf);
        p.setPen(theme::text());
        p.drawText(QRectF(box.left(), y, box.width(), tfm.height()), Qt::AlignHCenter | Qt::AlignTop, m_title);
        y += tfm.height() + 10;
        if (!m_detail.isEmpty()) {
            p.setFont(df);
            p.setPen(theme::muted());
            QRectF dr(0, y, detailRect.width(), detailRect.height());
            dr.moveLeft(box.center().x() - dr.width() / 2);
            p.drawText(dr.adjusted(-2, 0, 2, 2), Qt::AlignHCenter | Qt::TextWordWrap, m_detail);
        }
    }

    const QRectF area = target.isValid() ? target.intersected(rect()) : QRectF(rect());
    drawChip(p, area.topLeft() + QPointF(12, 12), m_chipTop, m_chipDot, Qt::AlignTop | Qt::AlignLeft);
    drawChip(p, area.bottomLeft() + QPointF(12, -12), m_chipBottom, ChipDot::None, Qt::AlignBottom | Qt::AlignLeft);
    const double room = area.width() - 24 - (m_chipBottom.isEmpty() ? 0 : chipWidth(m_chipBottom, ChipDot::None) + 8);
    m_drawnBottomRight.clear();
    for (const QString &t : {m_chipBottomRight, m_chipBottomRightShort})
        if (!t.isEmpty() && chipWidth(t, ChipDot::None) <= room) {
            m_drawnBottomRight = t;
            break;
        }
    drawChip(p, area.bottomRight() + QPointF(-12, -12), m_drawnBottomRight, ChipDot::None,
             Qt::AlignBottom | Qt::AlignRight);
}
