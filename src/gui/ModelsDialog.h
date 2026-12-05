// "Models": the models the app uses and does not carry (the OCR model, the
// picture model of video-verified sync, the source separation model) and
// the romaji list, each with what of it is on the machine, and buttons to
// fetch what is missing and to check the files. Opened from the settings
// window's "Manage Models..." button and from the Tools menu.
//
// Not the Python app's model manager, which browses the audio-separator
// package's own list of models: this app has a list of its own, of the
// models it runs (net/models.h).
//
// The window holds no rule: the rows are the engine's answer
// (Engine::models, an EventModels); the buttons ask for a fetch or a check
// and show how far it is and how it ended.

#ifndef VSG_GUI_MODELSDIALOG_H
#define VSG_GUI_MODELSDIALOG_H

#include <QDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QStringList>

#include "engine/events.h"

class QLabel;
class QProgressBar;
class QPushButton;
class QTableWidget;

// What joins the window to the engine: the window asks through it, the main
// window sends the question on and hands back the engine's answers.
class ModelsLink : public QObject {
    Q_OBJECT

  public:
    using QObject::QObject;

  Q_SIGNALS:
    // "list", "verify", "fetch"; the models meant (none: all)
    void asked(const QString &action, const QStringList &ids);
    void stopAsked();
    void arrived(const vsg::EventModels &models);
    void progress(const QString &doing, double done);
    // how the command ended: "ok", "failed", "cancelled"; the errors it logged
    void ended(const QString &status, const QStringList &errors);
};

class ModelsDialog : public QDialog {
    Q_OBJECT

  public:
    explicit ModelsDialog(ModelsLink *link, QWidget *parent = nullptr);

    // the one that is open, for the tests
    static ModelsDialog *current() { return current_; }
    bool testStep(const QJsonObject &step);
    QJsonObject state() const;
    // In a test no message box is put on the screen; they are in state() either way.
    static void setQuiet(bool quiet) { quiet_ = quiet; }

  private:
    void ask(const QString &action, const QStringList &ids = {});
    void arrived(const vsg::EventModels &models);
    void ended(const QString &status, const QStringList &errors);
    void say(bool warning, const QString &title, const QString &text);
    QStringList pickedIds() const;
    void setWorking(bool working);

    ModelsLink *link_;
    vsg::EventModels models_;
    QString action_;      // what is being done: "list", "verify", "fetch"; empty for nothing
    double stopAt_ = -1;  // a test's: stop once a fetch is this far
    QJsonArray messages_; // every message box since the window opened: [kind, title, text]

    QTableWidget *table_ = nullptr;
    QLabel *doing_ = nullptr;
    QProgressBar *bar_ = nullptr;
    QPushButton *fetchPicked_ = nullptr, *fetchAll_ = nullptr, *verify_ = nullptr, *stop_ = nullptr,
                *refresh_ = nullptr;

    static QPointer<ModelsDialog> current_;
    static bool quiet_;
};

#endif
