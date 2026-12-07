// The engine inside the GUI. It lives in its own thread, so a command never
// blocks the window: the GUI asks through the calls here (each run in that
// thread), and every event the engine produces comes back as the struct
// itself through eventReady(), delivered in the GUI's thread.

#ifndef VSG_GUI_ENGINEHOST_H
#define VSG_GUI_ENGINEHOST_H

#include <memory>
#include <string>

#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QStringList>

#include "engine/engine.h"

Q_DECLARE_METATYPE(vsg::Event)

class EngineHost : public QObject {
    Q_OBJECT

  public:
    explicit EngineHost(vsg::EngineOptions options);

    // Safe from the GUI's thread while a command runs.
    void cancel();

    // Commands; to be called in this object's thread. Each ends with an EventResult.
    void runJobs(const QStringList &fields);
    void runTrackList(const std::string &path, const std::string &role);
    void runSet(const QList<QPair<QString, QString>> &changes);                  // settings changed and written
    void runAnalyze(const std::vector<vsg::Engine::QueueEntry> &queue);          // every job of the queue analysed
    void runMerge(const std::vector<vsg::Engine::QueueEntry> &queue);            // ... merged (those set up)
    void runSetup(const vsg::jobs::Job &job);                                    // what a job's set-up opens with
    void runSetupSave(const vsg::jobs::Job &job, const vsg::jobs::Setup &setup); // the set-up saved as the job's layout
    // a job's saved layout (to copy it); which jobs have one; layouts removed; a copied layout onto jobs of its batch
    void runLayout(const vsg::jobs::Job &job);
    void runLayoutStates(const std::vector<vsg::jobs::Job> &jobs);
    void runLayoutRemove(const std::vector<vsg::jobs::Job> &jobs);
    void runLayoutClear();
    void runLayoutPaste(const vsg::jobs::LayoutData &copied, const vsg::Engine::QueueEntry &entry,
                        const std::vector<size_t> &onto);
    // the saved track names: the list, or a name added, renamed, removed
    void runTrackNames(const QString &action, const QString &first, const QString &second, bool audio);
    // subtitle files that are in no source, looked at to be taken into a set-up
    void runExternalSubtitles(const QStringList &files);
    // the style editor: a row's track made ready (in the folder of this set-up window's visit), that folder removed,
    // and the preview that stays open while the editor is
    // ocrAnswers: saved answers of the OCR model to read from (a test's; empty: the model is asked)
    void runEditRow(const vsg::jobs::Setup &setup, size_t row, const std::string &session,
                    const std::string &ocrAnswers = {});
    void runEditClose(const std::string &session);
    void runPreviewOpen(const QString &video, const QString &fonts);
    void runPreviewShow(const QString &script, bool withScript, const QStringList &fontFiles, bool withFonts,
                        qlonglong frame, bool played);
    void runFonts(); // the user's fonts folder
    void runFavoriteColors(const QString &action, const QString &first, const QString &second, const QString &third);
    void runPreviewClose();
    // the OCR dictionary editor: steps done and the folder shown (a steps file's text); the romaji list built
    void runOcrDictionaries(const QString &request);
    void runRomaji(const QString &action, const QStringList &addresses);
    // the models: listed, verified, or fetched (listFile: a test's own model list; empty: the app's)
    void runModels(const QString &action, const QStringList &ids, const QString &listFile);
    // the fonts folder as a library: looked at ("look"), tidied ("tidy"; "remove" also removes the files there
    // twice), fonts added from files and folders ("add")
    void runFontsLibrary(const QString &action, const QStringList &from);

  public Q_SLOTS:
    void start(); // reads the settings; ready() when the engine can take commands
    void runSettings();
    void runTools();
    void runProbe(const QString &path);
    void runGpuInfo();
    void runMuxOptions(const QString &planPath);
    void storeSetting(const QString &name, const QString &value);

  Q_SIGNALS:
    void eventReady(const vsg::Event &event);
    // The engine is up; the kept window size, to restore.
    void ready(int windowWidth, int windowHeight);
    // The settings the window itself goes by, as they stand when the engine is up.
    void windowSettings(bool logAutoscroll);
    void failedToStart();

  private:
    vsg::EngineOptions options_;
    std::unique_ptr<vsg::Engine> engine_;
};

#endif
