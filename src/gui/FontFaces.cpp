#include "FontFaces.h"

#include <QFontDatabase>
#include <QHash>
#include <QRawFont>

QFont fontFace(const QString &path, int pointSize, const QFont &fallback, bool *found) {
    static QHash<QString, QFont> faces; // by path; an unusable file is remembered as such
    static QHash<QString, bool> usable;
    if (!usable.contains(path)) {
        bool ok = false;
        const int id = QFontDatabase::addApplicationFont(path);
        const QStringList families = id < 0 ? QStringList() : QFontDatabase::applicationFontFamilies(id);
        if (!families.isEmpty()) {
            // the file's own member of its family (its Bold, its Medium): the family alone would draw every
            // member of it alike
            const QRawFont own(path, 11);
            faces.insert(path, own.isValid() && !own.styleName().isEmpty()
                                   ? QFontDatabase::font(families.first(), own.styleName(), 11)
                                   : QFont(families.first()));
            ok = true;
        }
        usable.insert(path, ok);
    }
    if (found) *found = usable.value(path);
    QFont face = usable.value(path) ? faces.value(path) : fallback;
    face.setPointSize(pointSize);
    return face;
}
