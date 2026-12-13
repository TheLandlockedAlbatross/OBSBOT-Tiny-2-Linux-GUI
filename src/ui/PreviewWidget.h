#pragma once
// Paints the newest preview frame (converted lazily, only when painted), a
// plain-words overlay when there is no picture, and small status chips.

#include <QImage>
#include <QWidget>

class PreviewWidget : public QWidget {
    Q_OBJECT
public:
    explicit PreviewWidget(QWidget *parent = nullptr);

    void setImage(const QImage &image);
    void clearFrame();
    bool hasFrame() const { return !m_image.isNull(); }
    void setMirrored(bool on);
    bool isMirrored() const { return m_mirrored; }
    void setOverlay(const QString &title, const QString &detail);
    QString overlayTitle() const { return m_title; }
    void setChips(const QString &topLeft, bool topLeftAccent, const QString &bottomLeft);

    QSize sizeHint() const override { return {800, 450}; }
    QSize minimumSizeHint() const override { return {240, 135}; }

signals:
    void resized(const QSize &size);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *e) override;

private:
    void drawChip(QPainter &p, const QPointF &at, const QString &text, bool accent, bool bottom);

    QImage m_image;
    bool m_mirrored = true;
    QString m_title, m_detail;
    QString m_chipTop, m_chipBottom;
    bool m_chipTopAccent = false;
};
