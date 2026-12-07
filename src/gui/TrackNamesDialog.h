// The saved track names: a list of names kept to be given to tracks. Opened
// from a subtitle track's settings to pick one for the custom name ("Use
// Selected", or a double click), and from the settings window to look after
// the list. Laid out as the Python app's (vsg_qt/track_names_dialog.py): a
// search box, the list, Add, Rename, Remove.
//
// The list is the engine's (Engine::track_names): the window asks for it,
// asks for every change, and shows what comes back. The search is the
// engine's rule too.

#ifndef VSG_GUI_TRACKNAMESDIALOG_H
#define VSG_GUI_TRACKNAMESDIALOG_H

#include <QDialog>
#include <QJsonObject>
#include <QPointer>
#include <QStringList>

class QLineEdit;
class QComboBox;
class QListWidget;

// What joins the windows that show the saved names to the engine: a window
// asks through it, the main window sends the question on and hands back the
// engine's answer.
class TrackNamesLink : public QObject {
    Q_OBJECT

  public:
    using QObject::QObject;

  Q_SIGNALS:
    // audio: the audio tracks' list, not the subtitle tracks'
    void asked(const QString &action, const QString &first, const QString &second, bool audio);
    void arrived(const QStringList &names, bool changed, bool audio);
};

class TrackNamesDialog : public QDialog {
    Q_OBJECT

  public:
    // selectMode: a name is picked for a track; else the list is only looked after.
    // audio: the audio tracks' list (a track's kind says which when a name is picked; when the lists are looked
    // after, the window has a box to go from one to the other).
    // initialText: what Add offers to start with (the track's custom name as typed so far).
    TrackNamesDialog(TrackNamesLink *link, bool selectMode, bool audio, const QString &initialText,
                     QWidget *parent = nullptr);

    QString selectedName() const { return selected_; }

    // the one that is open, for the tests
    static TrackNamesDialog *current() { return current_; }
    bool testStep(const QJsonObject &step);
    QJsonObject state() const;

  private:
    void refresh();
    QString currentName() const;
    void add(const QString &name);
    void rename(const QString &name);
    void remove();
    void useSelected();

    void ask(const QString &action, const QString &first = QString(), const QString &second = QString());

    TrackNamesLink *link_;
    bool selectMode_;
    bool audio_;
    QComboBox *kind_ = nullptr; // which list, when the lists are looked after
    QString initialText_, selected_;
    QString selectNext_; // the name to stand on once the list is back
    QStringList all_;    // the engine's list, sorted as it is shown
    QLineEdit *search_ = nullptr;
    QListWidget *list_ = nullptr;
    static QPointer<TrackNamesDialog> current_;
};

#endif
