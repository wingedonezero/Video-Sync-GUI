// A font file of the fonts folder as a QFont, so that a list can draw a
// font's name in the font itself. Qt's own drawing: it shows what a font
// looks like, not how libass lays a subtitle line out (the style editor's
// preview does that).

#ifndef VSG_GUI_FONTFACES_H
#define VSG_GUI_FONTFACES_H

#include <QFont>
#include <QString>

// The font in a file, at a size; `found` says whether Qt could load it (else the given fallback comes back).
// A file is handed to Qt once and stays known to it while the app runs.
QFont fontFace(const QString &path, int pointSize, const QFont &fallback, bool *found = nullptr);

#endif
