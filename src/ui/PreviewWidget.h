#pragma once
// Paints the newest preview frame, a plain-words overlay when there is no
// picture (with an optional action button under it), and small status chips.

#include <QImage>
#include <QWidget>

class QPushButton;

class PreviewWidget : public QWidget {
    Q_OBJECT
public:
    // How the top-left chip's dot is drawn (see theme.qss for what red means).
    enum class ChipDot { None, Live, Pending };

    explicit PreviewWidget(QWidget *parent = nullptr);

    void setImage(const QImage &image);
    void clearFrame();
    bool hasFrame() const { return !m_image.isNull(); }
    void setMirrored(bool on);
    bool isMirrored() const { return m_mirrored; }
    // `problem`: something is wrong (a red rule above the title); otherwise the
    // overlay is just information (grey rule).
    void setOverlay(const QString &title, const QString &detail, bool problem = false);
    QString overlayTitle() const { return m_title; }
    QString overlayDetail() const { return m_detail; }
    bool overlayIsProblem() const { return m_problem; }
    // A button under the overlay text; empty text hides it.
    void setOverlayAction(const QString &text);
    QPushButton *overlayButton() const { return m_action; }
    // The bottom-right chip falls back to `bottomRightShort`, then to nothing,
    // when the picture is too narrow for it.
    void setChips(const QString &topLeft, ChipDot dot, const QString &bottomLeft, const QString &bottomRight = {},
                  const QString &bottomRightShort = {});
    QString topChip() const { return m_chipTop; }
    ChipDot topChipDot() const { return m_chipDot; }
    QString bottomChip() const { return m_chipBottom; }
    QString bottomRightChip() const { return m_chipBottomRight; }
    // What the last paint actually drew in the bottom-right corner.
    QString drawnBottomRightChip() const { return m_drawnBottomRight; }

    QSize sizeHint() const override { return {800, 450}; }
    QSize minimumSizeHint() const override { return {160, 90}; }

signals:
    void resized(const QSize &size);
    void overlayActionTriggered();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *e) override;

private:
    QRectF drawChip(QPainter &p, const QPointF &at, const QString &text, ChipDot dot, Qt::Alignment corner);
    double chipWidth(const QString &text, ChipDot dot) const;
    void placeAction();
    double overlayTextBottom() const;

    QImage m_image;
    bool m_mirrored = true;
    QString m_title, m_detail;
    bool m_problem = false;
    QString m_chipTop, m_chipBottom, m_chipBottomRight, m_chipBottomRightShort, m_drawnBottomRight;
    ChipDot m_chipDot = ChipDot::None;
    QPushButton *m_action = nullptr;
};
