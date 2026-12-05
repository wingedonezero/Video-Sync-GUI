// "Fonts": the fonts folder as a library. The fonts by family, a font that
// is there in several versions with the newest first, and what a tidy would
// do; buttons to tidy the folder (after files were dropped into it), to
// remove the files that are there twice, and to add fonts from elsewhere.
// Opened from the settings window's fonts button and from the Tools menu.
//
// The window holds no rule: what it shows is the engine's answer
// (Engine::fonts_tidy, an EventFontLibrary); the buttons ask for a tidy or
// an add (Engine::fonts_add) and the folder is then looked at again.

#ifndef VSG_GUI_FONTSDIALOG_H
#define VSG_GUI_FONTSDIALOG_H

#include <QDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QStringList>

#include "engine/events.h"

class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;

// What joins the window to the engine: the window asks through it, the main
// window sends the question on and hands back the engine's answers.
class FontsLink : public QObject {
    Q_OBJECT

  public:
    using QObject::QObject;

  Q_SIGNALS:
    // "look", "tidy" (the fonts moved to their places), "remove" (a tidy that also removes the files there
    // twice), "add" (the files and folders to add fonts from)
    void asked(const QString &action, const QStringList &from);
    // "Use as OCR Font": the font, by the name a style names it by, to be the setting ocr.font_name
    void ocrFontAsked(const QString &name);
    void arrived(const vsg::EventFontLibrary &library);
    void added(const vsg::EventFontsAdded &added);
    // how the command ended: "ok", "failed"; the errors it logged
    void ended(const QString &status, const QStringList &errors);
};

class FontsDialog : public QDialog {
    Q_OBJECT

  public:
    explicit FontsDialog(FontsLink *link, QWidget *parent = nullptr);

    // the one that is open, for the tests
    static FontsDialog *current() { return current_; }
    bool testStep(const QJsonObject &step);
    QJsonObject state() const;
    // In a test no message box and no file window is put on the screen; the messages are in state() either way.
    static void setQuiet(bool quiet) { quiet_ = quiet; }

  private:
    void ask(const QString &action, const QStringList &from = {});
    void arrived(const vsg::EventFontLibrary &library);
    void ended(const QString &status, const QStringList &errors);
    void removeTwice(bool sure);
    void setWorking(bool working);
    void showSample();

    FontsLink *link_;
    vsg::EventFontLibrary library_;
    QString action_;      // what is being done; empty for nothing
    QString said_;        // what the last tidy or add did
    QJsonArray messages_; // every message box since the window opened: [kind, title, text]

    QLabel *folder_ = nullptr, *summary_ = nullptr, *doing_ = nullptr, *ocrFont_ = nullptr, *sample_ = nullptr;
    QLineEdit *sampleText_ = nullptr;
    QPushButton *useForOcr_ = nullptr;
    QTreeWidget *tree_ = nullptr;
    QPushButton *tidy_ = nullptr, *remove_ = nullptr, *addFiles_ = nullptr, *addFolder_ = nullptr, *rescan_ = nullptr;

    static QPointer<FontsDialog> current_;
    static bool quiet_;
};

#endif
