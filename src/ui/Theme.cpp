#include "Theme.h"

#include <QApplication>
#include <QFile>
#include <QFont>
#include <QPalette>
#include <QProxyStyle>
#include <QStyleFactory>
#include <algorithm>
#include <map>
#include <vector>

// Resources live in a static library, so they must be registered by hand.
static void initResources() { Q_INIT_RESOURCE(resources); }

namespace theme {

namespace {
// token -> colour. Everything visual derives from this table.
const std::map<QString, QString> &tokens()
{
    static const std::map<QString, QString> t = {
        {QStringLiteral("bg"), QStringLiteral("#09090a")},
        {QStringLiteral("surface"), QStringLiteral("#131315")},
        {QStringLiteral("surface2"), QStringLiteral("#1c1c1f")},
        {QStringLiteral("surface3"), QStringLiteral("#27272b")},
        {QStringLiteral("border"), QStringLiteral("#2c2c31")},  // card edges (decorative)
        {QStringLiteral("line"), QStringLiteral("#66666e")},    // control edges: 3:1 on cards
        {QStringLiteral("track"), QStringLiteral("#4a4a52")},   // slider track, scroll handle
        {QStringLiteral("focus"), QStringLiteral("#ffffff")},   // keyboard focus ring
        {QStringLiteral("text"), QStringLiteral("#ededee")},
        {QStringLiteral("muted"), QStringLiteral("#a1a1a9")},
        {QStringLiteral("dim"), QStringLiteral("#7a7a82")},
        {QStringLiteral("accent"), QStringLiteral("#d92b31")},
        {QStringLiteral("accentHover"), QStringLiteral("#c0262c")},  // darker, so white text keeps 5.9:1
        {QStringLiteral("accentPressed"), QStringLiteral("#a01f24")},
        {QStringLiteral("accentText"), QStringLiteral("#ff6166")},
        {QStringLiteral("accentDeep"), QStringLiteral("#2a0d0f")},
    };
    return t;
}

QColor tok(const char *name)
{
    return QColor(tokens().at(QLatin1String(name)));
}
}  // namespace

QColor bg() { return tok("bg"); }
QColor surface() { return tok("surface"); }
QColor surface2() { return tok("surface2"); }
QColor surface3() { return tok("surface3"); }
QColor border() { return tok("border"); }
QColor line() { return tok("line"); }
QColor track() { return tok("track"); }
QColor focus() { return tok("focus"); }
QColor text() { return tok("text"); }
QColor muted() { return tok("muted"); }
QColor dim() { return tok("dim"); }
QColor accent() { return tok("accent"); }
QColor accentHover() { return tok("accentHover"); }
QColor accentPressed() { return tok("accentPressed"); }
QColor accentText() { return tok("accentText"); }
QColor accentDeep() { return tok("accentDeep"); }

QString styleSheet()
{
    initResources();
    QFile f(QStringLiteral(":/theme.qss"));
    if (!f.open(QIODevice::ReadOnly)) return {};
    QString qss = QString::fromUtf8(f.readAll());
    // Longest tokens first so @accentHover is not eaten by @accent.
    std::vector<std::pair<QString, QString>> sorted(tokens().begin(), tokens().end());
    std::sort(sorted.begin(), sorted.end(), [](auto &a, auto &b) { return a.first.size() > b.first.size(); });
    for (const auto &[k, v] : sorted) qss.replace(QLatin1Char('@') + k, v);
    return qss;
}

namespace {
// Fusion with two behaviours changed: the mouse wheel never changes a combo
// box (it scrolls the panel instead), and clicking a slider's track jumps to
// that point instead of stepping.
class Style : public QProxyStyle {
public:
    Style() : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))) {}
    int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                  QStyleHintReturn *ret) const override
    {
        if (hint == SH_ComboBox_AllowWheelScrolling) return 0;
        if (hint == SH_Slider_AbsoluteSetButtons) return Qt::LeftButton;
        if (hint == SH_Slider_PageSetButtons) return Qt::NoButton;
        return QProxyStyle::styleHint(hint, option, widget, ret);
    }
};
}  // namespace

QStyle *createStyle()
{
    return new Style;
}

void apply(QApplication &app)
{
    app.setStyle(createStyle());
    QPalette p;
    p.setColor(QPalette::Window, bg());
    p.setColor(QPalette::WindowText, text());
    p.setColor(QPalette::Base, surface2());
    p.setColor(QPalette::AlternateBase, surface());
    p.setColor(QPalette::Text, text());
    p.setColor(QPalette::Button, surface2());
    p.setColor(QPalette::ButtonText, text());
    p.setColor(QPalette::Highlight, surface3());
    p.setColor(QPalette::HighlightedText, QColor(Qt::white));
    p.setColor(QPalette::ToolTipBase, surface2());
    p.setColor(QPalette::ToolTipText, text());
    p.setColor(QPalette::PlaceholderText, muted());
    p.setColor(QPalette::Disabled, QPalette::WindowText, dim());
    p.setColor(QPalette::Disabled, QPalette::Text, dim());
    p.setColor(QPalette::Disabled, QPalette::ButtonText, dim());
    app.setPalette(p);

    QFont font = app.font();
    font.setPixelSize(13);
    app.setFont(font);

    app.setStyleSheet(styleSheet());
}

}  // namespace theme
