// The main window: the queue of jobs, what the selected row is, and the log.
//
// A job is made from sources (the add pop-up, or a file or folder dropped on
// the window). A file gives one job, shown as a row of its own; a folder
// gives a batch, shown as one row that opens into its jobs, kept together.
// The queue runs from top to bottom.
//
// The window decides nothing about jobs itself: which files make a job, and
// their order, are the engine's answer (Engine::jobs), as a file's tracks
// are (Engine::track_list). What is not built yet is on the window already,
// switched off.

#ifndef VSG_GUI_MAINWINDOW_H
#define VSG_GUI_MAINWINDOW_H

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMainWindow>
#include <QPointer>
#include <QStringList>
#include <QThread>

#include "EngineHost.h"

class AddJobDialog;
class SettingsDialog;
class SetupDialog;
class PreviewLink;
class TrackNamesLink;
class DictLink;
class FontsLink;
class ModelsLink;
class QAction;
class QCloseEvent;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

class MainWindow : public QMainWindow {
    Q_OBJECT

  public:
    struct Start {
        // run one command through the engine and quit with its result (0 ok, 1 not)
        bool smokeTest = false;
        // a file of steps to do as a user would, then quit (the tests)
        QString testScript;
        // sources named on the command line: the add pop-up opens with them
        QStringList paths;
    };

    MainWindow(vsg::EngineOptions options, Start start);
    ~MainWindow() override;

  protected:
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

  private Q_SLOTS:
    void onEvent(const vsg::Event &event);
    void onReady(int width, int height);

  private:
    struct QueueJob {
        vsg::jobs::Job job;
        QString status;
        bool open = false;       // its sources are shown
        bool configured = false; // it has a saved layout
        // ... and what of that layout does not fit the job's files any more (the engine's check): "Configured ⚠️"
        QStringList issues;
        // What its last run left: the delays found, where it wrote, why it
        // failed, what wants a look (the engine's notes) and how steady each
        // source's delays were. Kept with the queue, not on disk: the job's
        // log is the record that stays.
        QString delays, folder, logFile, error, output;
        QString audit, debugFolder; // the final audit's verdict; the job's debug folder, when it has one
        QStringList madeFlac;       // the tracks made FLAC
        QStringList notes, stability;
        QString result;  // "Analyzed", "Merged", "Failed", "Stopped", "Skipped"; empty before a run
        int damaged = 0; // tracks of its output the final audit found different from what went in
    };
    // One row at the top of the queue: a job added alone, or a batch.
    struct QueueEntry {
        bool batch = false;
        QString folder; // a batch's Source 1 folder
        QList<QueueJob> jobs;
        bool open = true; // a batch's jobs are shown
    };
    // Where a row of the tree is in the queue. A batch's own row has no job;
    // a job's row has no source.
    struct Place {
        int entry = -1;
        int job = -1;
        int source = -1;
        bool operator==(const Place &) const = default;
    };

    // ---- the engine ----
    template <class Call> void ask(Call call); // one command, in the engine's thread
    void jobsDone(vsg::Status status);
    void startAnalyze(); // every job of the queue, top to bottom
    void startMerge();   // the same, each job merged by its layout (a job without one is passed over)
    void startQueue(bool merge);
    void stopQueue(); // the running job ends, the rest are not started
    void jobStarted(const vsg::EventJobStarted &started);
    void jobFinished(const vsg::EventJobFinished &finished);
    void queueDone(vsg::Status status);
    void showJob(Place place);                                      // a job's row brought up to date
    void paintJob(QTreeWidgetItem *row, const QueueJob &job) const; // its status, in the colour of how it went
    QString batchStatus(const QueueEntry &entry) const;
    void openSettings(); // asks the engine for every setting, then shows them
    void settingsListed(vsg::Status status);
    void settingsStored(vsg::Status status);
    void tracksArrived(const vsg::EventTrackList &list);
    void openSetup(Place place); // asks the engine what the job's set-up opens with, then shows its window
    void setupArrived(vsg::Status status);
    void setupSaved(vsg::Status status);
    void layoutArrived(const vsg::EventLayout &layout);       // a job has a layout now: its row says so
    void statesArrived(const vsg::EventLayoutStates &states); // which jobs have a layout: their rows say so
    void setConfigured(const std::string &jobId, bool configured, const std::vector<std::string> &issues = {});
    void copyLayout();  // the selected job's layout, kept to be pasted
    void pasteLayout(); // the copied layout onto the selected jobs of its batch
    void layoutCopied(vsg::Status status);
    void layoutPasted(vsg::Status status, const QString &error);
    // the batch a copied layout can be pasted in with the selection as it is, and onto which of its jobs
    std::optional<std::pair<int, std::vector<size_t>>> pasteTargets() const;

    // ---- the queue ----
    void openAddDialog(const QStringList &paths);
    void addToQueue(const vsg::EventJobs &found);
    void removeSelected();
    void clearQueue();
    void moveSelected(int by);
    void fillTree(const QList<Place> &select);
    Place placeOf(const QTreeWidgetItem *item) const;
    QTreeWidgetItem *itemAt(Place place) const;
    void contextMenu(const QPoint &pos);
    void updateControls();
    void updateQueueLabel();
    void updateDetails();
    void updateStatus();

    void appendLine(const QString &text, vsg::LogLevel level);

    // ---- the tests' steps ----
    void scheduleTest();
    void runTestStep();
    bool doTestStep(const QJsonObject &step);
    QJsonObject state() const;

    Start start_;
    QThread engineThread_;
    EngineHost *host_ = nullptr; // lives in engineThread_
    bool ready_ = false;
    int pending_ = 0; // commands sent to the engine and not ended yet
    // ... and those of the style editor's preview, which are many and quick: they do not make the window "Working…"
    int previewPending_ = 0;
    PreviewLink *previewLink_ = nullptr;            // the editor's pictures, between its window and the engine
    std::optional<vsg::EventEditTrack> readyTrack_; // a row's track made ready, until its command has ended
    std::string editSession_;                       // the folder name of the open set-up window's style editor files
    template <class Call> void askPreview(Call call);
    QStringList errors_; // the error lines of the command at work
    // the settings window: the engine's list being gathered for it
    bool gatheringSettings_ = false;
    QList<vsg::EventSetting> gathered_;
    std::optional<vsg::EventJobs> foundJobs_;
    std::optional<vsg::EventSetup> openedSetup_; // the set-up asked for, until its window opens
    bool setupAsked_ = false;                    // a set-up was asked of the engine and has not come yet
    // subtitle files asked of the engine for the open set-up: how many, and those it found to be such
    int externalAsked_ = 0;
    std::vector<vsg::media::ListedTrack> externalFound_;
    // a job's layout, copied to be pasted onto others of its batch; and the copy or paste the engine is at
    std::optional<vsg::jobs::LayoutData> copied_;
    QString copiedFrom_;
    bool copying_ = false;
    int pasted_ = 0;

    QList<QueueEntry> queue_;
    bool filling_ = false;
    bool autoscroll_ = true; // the log follows its newest line (the setting log.autoscroll)
    bool running_ = false;   // the queue is being worked through: it cannot be changed meanwhile
    bool stopping_ = false;  // Stop was pressed
    int analyzed_ = 0, failed_ = 0, skipped_ = 0, damaged_ = 0;
    bool merging_ = false;          // the run that is going, or the last one, was a merge
    int stopAtJob_ = 0;             // the tests: press Stop as this job (counted from 1) begins
    int closeAtJob_ = 0;            // the tests: close the window, as the user does, as this job begins
    bool closeAsUser_ = false;      // (that close: the window's size is kept, as on the user's own close)
    bool closeWhenStopped_ = false; // the window was closed during a run: it closes when the run has stopped
    // a file's tracks, once read; and the files asked for, in the order asked
    QHash<QByteArray, QStringList> tracks_;
    QList<QByteArray> trackRequests_;

    QLabel *queueLabel_ = nullptr;
    QTreeWidget *tree_ = nullptr;
    QPlainTextEdit *details_ = nullptr;
    QPlainTextEdit *log_ = nullptr;
    QPushButton *removeButton_ = nullptr, *clearButton_ = nullptr, *upButton_ = nullptr, *downButton_ = nullptr;
    QPushButton *addButton_ = nullptr, *settingsButton_ = nullptr, *analyzeButton_ = nullptr, *stopButton_ = nullptr,
                *runButton_ = nullptr;
    QAction *add_ = nullptr, *settings_ = nullptr;
    QAction *remove_ = nullptr, *clear_ = nullptr, *up_ = nullptr, *down_ = nullptr;
    QAction *configure_ = nullptr, *copyLayout_ = nullptr, *pasteLayout_ = nullptr;
    QPointer<AddJobDialog> addDialog_;
    QPointer<SettingsDialog> settingsDialog_;
    QPointer<SetupDialog> setupDialog_;
    FontsLink *fontsLink_ = nullptr;   // the fonts window, between it and the engine
    ModelsLink *modelsLink_ = nullptr; // the models window, between it and the engine
    bool modelsWorking_ = false;       // a list, check or fetch of the models is running
    QString modelListFile_;            // a test's own model list, in place of the app's
    void openModels(QWidget *parent);
    void openFonts(QWidget *parent);
    void listFontsForSettings();          // the fonts folder listed for the settings window's "Default Font"
    bool fontsForSettings_ = false;       // the list asked for is the settings window's, not the style editor's
    bool fontsChanged_ = false;           // the fonts window moved or added fonts
    bool ocrFontAsked_ = false;           // a "set" under way is the fonts window's "Use as OCR Font"
    DictLink *dictLink_ = nullptr;        // the OCR dictionary editor, between its window and the engine
    bool romajiBuilding_ = false;         // a build of the romaji list is running: its progress goes to the editor too
    TrackNamesLink *namesLink_ = nullptr; // the saved track names, between the windows that show them and the engine

    QJsonArray testSteps_;
    qsizetype testAt_ = 0;
    bool testing_ = false, testScheduled_ = false;
    std::string ocrAnswers_; // a test's saved answers of the OCR model, for the style editor's OCR run
};

#endif
