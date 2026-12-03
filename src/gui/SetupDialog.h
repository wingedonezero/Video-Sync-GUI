// A job's set-up: which tracks of its sources go into the output, in which
// order, and what is ticked on each; where attachments and chapters come
// from. Laid out as the Python app's "Manual Track Selection" window: the
// sources' tracks on the left, the output on the right.
//
// The window holds the set-up the engine gave it (Engine::setup) and
// changes it only through the engine's rules (engine/setup.h): a double
// click adds a track, a click on Default asks the rule what that means for
// the other rows. What it shows is always that set-up. OK hands it back to
// be saved as the job's layout.
//
// A row's "Settings..." opens the track's settings (TrackSettingsDialog), a
// right click on a source its correlation settings (SourceSettingsDialog).
// What opens other windows that are not built yet (the style editor,
// external subtitles, signs tracks) is here already, switched off.

#ifndef VSG_GUI_SETUPDIALOG_H
#define VSG_GUI_SETUPDIALOG_H

#include <QDialog>
#include <QHash>
#include <QJsonObject>
#include <QList>

#include "EngineHost.h"

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QPushButton;
class TrackNamesLink;

class SetupDialog : public QDialog {
    Q_OBJECT

  public:
    // names: the saved track names, for a subtitle track's settings
    SetupDialog(vsg::jobs::Job job, vsg::jobs::Setup setup, TrackNamesLink *names, QWidget *parent = nullptr);

    const vsg::jobs::Job &job() const { return job_; }
    const vsg::jobs::Setup &setup() const { return setup_; }

    // While the engine saves the layout the window cannot be sent again.
    void setBusy(bool busy);

    // The tests: one step done as a user would, and what the window shows.
    bool testStep(const QJsonObject &step);
    QJsonObject state() const;

  Q_SIGNALS:
    // OK was pressed: the set-up is to be saved as the job's layout.
    void saveRequested();

  protected:
    void keyPressEvent(QKeyEvent *event) override;

  private:
    struct Row; // one row of the output: its labels and boxes

    void fillSources();
    void fillRows(int current);
    void fillBelow();
    void say(const QString &text, bool problem);
    // after a rule was asked: the rows as they now are, or why it was refused
    void after(const vsg::Result<void> &done, int current);
    void addFrom(const QString &source, QListWidgetItem *item);
    void moveCurrent(int by);
    void removeCurrent();
    void rowsDragged(int from, int to);
    QMenu *rowMenu(int row);
    QMenu *sourceMenu(const QString &source); // a source's own menu: its correlation settings
    void openSourceSettings(const QString &source);
    void attachmentsClicked();
    void chaptersPicked(int index);
    void openTrackSettings(int row);

    vsg::jobs::Job job_;
    vsg::jobs::Setup setup_;
    TrackNamesLink *names_ = nullptr;
    bool filling_ = false;

    QLabel *info_ = nullptr;
    QList<QGroupBox *> sourceBoxes_;
    QHash<QString, QListWidget *> sourceLists_;
    QPushButton *addExternal_ = nullptr;
    QListWidget *rows_ = nullptr;
    QList<Row *> rowWidgets_;
    QHash<QString, QCheckBox *> attachments_;
    QList<QCheckBox *> attachmentBoxes_;
    QComboBox *chapters_ = nullptr;
    QPushButton *ok_ = nullptr;
};

#endif
