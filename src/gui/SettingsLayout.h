// How the settings window is laid out: the Python app's options window, tab
// by tab and row by row (settings_layout.inc, made from that window itself),
// and where the settings go that the Python window has no control for.
//
// A row of the Python window is a control here when the engine has a setting
// for it, and a greyed row saying "not built yet" when it has none: the
// window shows what is there and what is still missing. Which native setting
// stands behind a Python one is found by name (nativeFor), so a setting that
// is added to the engine under its usual name turns its row on by itself.

#ifndef VSG_GUI_SETTINGSLAYOUT_H
#define VSG_GUI_SETTINGSLAYOUT_H

#include <span>

#include <QString>
#include <QStringList>

struct LayoutRow {
    const char *tab;
    const char *group;   // the box it is in; empty: in none
    const char *heading; // the bold line it stands under inside the box; empty: none
    const char *python;  // the Python app's name of the setting
    const char *label;
    const char *kind;    // bool, choice, int, number, text
    const char *tooltip; // the Python window's
    // a number box: how far one press of an arrow goes, the decimals shown, what stands after the number
    double step;
    int decimals;
    const char *suffix;
};

// A button of the Python window that holds no setting and opens something
// (the model manager, the dictionary editor).
struct LayoutButton {
    const char *tab;
    const char *group; // an existing box of the tab, or a box of its own
    const char *text;
    const char *tooltip;
};

// A grey line of the Python window that says what the rows after it are for: under a heading, or before a row.
QString noteUnderHeading(const QString &heading);
QString noteBefore(const QString &python);
// A whole number the Python window offers as a list ("8", "16", ...); empty: a number box.
QStringList numberList(const QString &python);
// The Python window's tip of this row says what is not so in this app (another tool, another place, models this
// app does not run): the app's own help is shown alone.
bool tipIsNativeOnly(const QString &python);

// Every control of the Python window, in its order, and its buttons.
std::span<const LayoutRow> pythonLayout();
std::span<const LayoutButton> pythonButtons();
// A control of the Python window that this window does not show, because
// what it sets has no use in this app (the maintainer's word, 2026-12-04).
bool leftOut(const QString &python);
int leftOutCount();

// The engine's setting ("group.key") behind a Python one, among the names the
// engine has; empty when there is none.
QString nativeFor(const QString &python, const QStringList &native);

// A setting the Python window has no control for, and where it is shown.
struct NativePlace {
    const char *native;
    const char *tab;
    const char *group; // an existing box of the tab, or a new one at its end
    const char *label;
};
std::span<const NativePlace> nativePlaces();

#endif
