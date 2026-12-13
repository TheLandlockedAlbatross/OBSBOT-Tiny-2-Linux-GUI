#pragma once
// The one theme source: the colour table lives in Theme.cpp, the stylesheet in
// resources/theme.qss refers to it by @token, and custom-painted widgets read
// the same table through these accessors.

#include <QColor>
#include <QString>

class QApplication;
class QStyle;

namespace theme {

QColor bg();         // window background
QColor surface();    // cards
QColor surface2();   // buttons, inputs, pad
QColor surface3();   // hover
QColor border();     // card edges
QColor line();       // control edges (3:1 against cards)
QColor track();      // slider track
QColor focus();      // keyboard focus ring
QColor text();
QColor muted();
QColor dim();        // disabled text
QColor accent();     // the one accent: red (see theme.qss for what red means)
QColor accentHover();
QColor accentPressed();
QColor accentText(); // red text that reads well on near-black
QColor accentDeep(); // dark red wash

inline constexpr int kSpace = 8;   // spacing unit
inline constexpr int kRadius = 10;

// The stylesheet with tokens resolved.
QString styleSheet();
// The app style: Fusion, but the wheel never changes a combo box and a click
// on a slider track jumps there.
QStyle *createStyle();
// Set palette, font size and stylesheet on the application.
void apply(QApplication &app);

}  // namespace theme
