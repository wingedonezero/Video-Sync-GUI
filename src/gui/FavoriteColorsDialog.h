// "Manage Favorite Colors": the colours kept for a subtitle style's colours,
// looked after: a name changed, a colour changed, one added, one deleted.
// Opened from the style editor's menu of favourites. Laid out as the Python
// app's (vsg_qt/favorites_dialog/ui.py): the list, a line to change the one
// picked (its colour, its name, "Change Color", "Save"), "Add Color...",
// "Delete", "Close".
//
// The list is the engine's (Engine::favorite_colors): the window asks for
// every change through the editor's link and shows what comes back; what a
// typed name becomes and how a colour is listed are the engine's rules.

#ifndef VSG_GUI_FAVORITECOLORSDIALOG_H
#define VSG_GUI_FAVORITECOLORSDIALOG_H

#include <QColor>
#include <QDialog>
#include <QJsonObject>
#include <QPointer>

#include "StyleEditorDialog.h"

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

class FavoriteColorsDialog : public QDialog {
    Q_OBJECT

  public:
    FavoriteColorsDialog(PreviewLink *link, const vsg::EventFavoriteColors &known, QWidget *parent = nullptr);

    // the one that is open, for the tests
    static FavoriteColorsDialog *current() { return current_; }
    bool testStep(const QJsonObject &step);
    QJsonObject state() const;

  private:
    void arrived(const vsg::EventFavoriteColors &colors);
    void refresh();
    void picked(int row);
    void setSwatch(const QString &hex);
    void changeColor(const QColor &color); // "Change Color", closed with OK on this colour
    void save();
    void addColor(const QColor &color); // "Add Color...", closed with OK on this colour
    void removeCurrent();               // "Delete", confirmed

    PreviewLink *link_;
    vsg::EventFavoriteColors colors_;
    QString currentId_;         // the favourite picked; empty for none
    QString currentHex_;        // the colour the line holds for it
    bool colorChanged_ = false; // another colour was picked for it and is not saved yet
    QString selectNext_;        // the id to stand on once the list is back
    bool editNext_ = false;     // ... with its name ready to be typed over (one just added)
    bool awaitingAdd_ = false;  // the next list that comes back holds the colour just added

    QListWidget *list_ = nullptr;
    QLabel *swatch_ = nullptr;
    QLineEdit *name_ = nullptr;
    QPushButton *change_ = nullptr, *save_ = nullptr, *delete_ = nullptr;
    QString swatchColor_;
    static QPointer<FavoriteColorsDialog> current_;
};

#endif
