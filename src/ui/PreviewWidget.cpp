#include "PreviewWidget.h"

#include "Theme.h"

#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>

PreviewWidget::PreviewWidget(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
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
    emit resized(size() * devicePixelRatioF());
}

void PreviewWidget::setMirrored(bool on)
{
    m_mirrored = on;
    update();
}

void PreviewWidget::setOverlay(const QString &title, const QString &detail)
{
    if (title == m_title && detail == m_detail) return;
    m_title = title;
    m_detail = detail;
    update();
}

void PreviewWidget::setChips(const QString &topLeft, bool topLeftAccent, const QString &bottomLeft)
{
    if (topLeft == m_chipTop && bottomLeft == m_chipBottom && topLeftAccent == m_chipTopAccent) return;
    m_chipTop = topLeft;
    m_chipTopAccent = topLeftAccent;
    m_chipBottom = bottomLeft;
    update();
}

void PreviewWidget::drawChip(QPainter &p, const QPointF &at, const QString &text, bool accent, bool bottom)
{
    if (text.isEmpty()) return;
    QFont f = font();
    f.setPixelSize(12);
    f.setBold(true);
    p.setFont(f);
    const QFontMetricsF fm(f);
    const double pad = 9, dot = accent ? 14 : 0;
    QRectF r(0, 0, fm.horizontalAdvance(text) + pad * 2 + dot, fm.height() + 8);
    r.moveTopLeft(bottom ? at - QPointF(0, r.height()) : at);
    QPainterPath path;
    path.addRoundedRect(r, r.height() / 2, r.height() / 2);
    p.fillPath(path, QColor(0, 0, 0, 170));
    if (accent) {
        p.setPen(Qt::NoPen);
        p.setBrush(theme::accent());
        p.drawEllipse(QPointF(r.left() + pad + 3, r.center().y()), 4, 4);
    }
    p.setPen(QColor(Qt::white));
    p.drawText(r.adjusted(pad + dot, 0, -pad, 0), Qt::AlignVCenter | Qt::AlignLeft, text);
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
        QFont tf = font();
        tf.setPixelSize(20);
        tf.setBold(true);
        QFont df = font();
        df.setPixelSize(14);
        const QFontMetricsF tfm(tf), dfm(df);
        const QRectF detailRect =
            dfm.boundingRect(QRectF(0, 0, std::min(box.width(), 460.0), 1000), Qt::TextWordWrap, m_detail);
        const double total = tfm.height() + (m_detail.isEmpty() ? 0 : 10 + detailRect.height());
        double y = box.center().y() - total / 2;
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
        // A thin red rule under the title keeps the accent present.
        p.fillRect(QRectF(box.center().x() - 18, box.center().y() - total / 2 - 14, 36, 3), theme::accent());
    }

    const QRectF area = target.isValid() ? target.intersected(rect()) : QRectF(rect());
    drawChip(p, area.topLeft() + QPointF(12, 12), m_chipTop, m_chipTopAccent, false);
    drawChip(p, area.bottomLeft() + QPointF(12, -12), m_chipBottom, false, true);
}
