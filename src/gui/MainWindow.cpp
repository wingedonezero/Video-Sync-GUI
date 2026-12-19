#include "MainWindow.h"

#include <csignal>
#include <cstdio>
#include <format>
#include <set>
#include <utility>

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QStatusBar>
#include <QTextCharFormat>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUrl>
#include <QVBoxLayout>

#include "AddJobDialog.h"
#include "FavoriteColorsDialog.h"
#include "FontsDialog.h"
#include "ModelsDialog.h"
#include "OcrDictionaryDialog.h"
#include "SettingsDialog.h"
#include "SetupDialog.h"
#include "SourceSettingsDialog.h"
#include "StyleEditorDialog.h"
#include "TrackNamesDialog.h"
#include "TrackSettingsDialog.h"
#include "engine/text.h"

namespace {

enum Column { C_JOB, C_STATUS, C_DELAYS, C_SOURCES, C_COUNT };
const int kEntryRole = Qt::UserRole, kJobRole = Qt::UserRole + 1, kSourceRole = Qt::UserRole + 2;

QString text(const std::string &s) {
    return QString::fromStdString(s);
}

// The last part of a path, for a row's name.
QString nameOf(const QString &path) {
    const QString name = QFileInfo(path).fileName();
    return name.isEmpty() ? path : name;
}

template <class List> int count(const List &list) {
    return static_cast<int>(list.size());
}

QByteArray key(const std::string &path) {
    return QByteArray(path.data(), static_cast<qsizetype>(path.size()));
}

} // namespace

MainWindow::MainWindow(vsg::EngineOptions options, Start start) : start_(std::move(start)) {
    setWindowTitle(QStringLiteral("Video Sync %1").arg(QStringLiteral(VSG_VERSION)));
    setAcceptDrops(true);

    auto *central = new QWidget;
    auto *layout = new QVBoxLayout(central);

    queueLabel_ = new QLabel;
    queueLabel_->setStyleSheet(QStringLiteral("font-weight: 600;"));

    // ---- the buttons ----
    auto *buttons = new QHBoxLayout;
    auto button = [&](const QString &title, const char *name) {
        auto *b = new QPushButton(title);
        b->setObjectName(QString::fromLatin1(name)); // the tests press buttons by these names
        buttons->addWidget(b);
        return b;
    };
    QPushButton *addButton = button(tr("Add Job(s)…"), "add");
    removeButton_ = button(tr("Remove Selected"), "remove");
    clearButton_ = button(tr("Clear"), "clear");
    upButton_ = button(tr("Move Up"), "up");
    downButton_ = button(tr("Move Down"), "down");
    QPushButton *settingsButton = button(tr("Settings…"), "settings");
    buttons->addStretch();
    QPushButton *analyzeButton = button(tr("Analyze Only"), "analyze");
    QPushButton *runButton = button(tr("Run Queue"), "run");
    QPushButton *stopButton = button(tr("Stop"), "stop");
    runButton->setToolTip(tr("Merge every job of the queue that is set up, top to bottom: the output goes into the "
                             "job's folder.\nA job that is not set up is passed over.\nNot built yet, and said by "
                             "every job: subtitle work (a job that asks for it is not started), chapters, the final "
                             "audit."));
    analyzeButton->setToolTip(tr("Measure the delay of every other source against Source 1, for every job of the "
                                 "queue.\nNothing is extracted or merged."));
    stopButton->setToolTip(tr("End the job that is running and start no other."));
    addButton_ = addButton;
    settingsButton_ = settingsButton;
    analyzeButton_ = analyzeButton;
    stopButton_ = stopButton;
    runButton_ = runButton;
    connect(analyzeButton, &QPushButton::clicked, this, &MainWindow::startAnalyze);
    connect(runButton, &QPushButton::clicked, this, &MainWindow::startMerge);
    connect(stopButton, &QPushButton::clicked, this, &MainWindow::stopQueue);

    // ---- the queue ----
    tree_ = new QTreeWidget;
    tree_->setColumnCount(C_COUNT);
    tree_->setHeaderLabels({tr("Job"), tr("Status"), tr("Delays"), tr("Sources")});
    tree_->header()->setSectionResizeMode(QHeaderView::Interactive);
    tree_->header()->setStretchLastSection(true);
    tree_->setColumnWidth(C_JOB, 380);
    tree_->setColumnWidth(C_STATUS, 170);
    tree_->setColumnWidth(C_DELAYS, 260);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setUniformRowHeights(true);
    tree_->setTextElideMode(Qt::ElideMiddle);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    // a double click is for the job's set-up, not for opening the row
    tree_->setExpandsOnDoubleClick(false);

    details_ = new QPlainTextEdit;
    details_->setReadOnly(true);

    log_ = new QPlainTextEdit;
    log_->setReadOnly(true);
    log_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    log_->setMaximumBlockCount(20000);

    auto *centerSplit = new QSplitter(Qt::Horizontal);
    centerSplit->addWidget(tree_);
    centerSplit->addWidget(details_);
    centerSplit->setStretchFactor(0, 2);
    centerSplit->setStretchFactor(1, 1);
    auto *mainSplit = new QSplitter(Qt::Vertical);
    mainSplit->addWidget(centerSplit);
    mainSplit->addWidget(log_);
    mainSplit->setStretchFactor(0, 3);
    mainSplit->setStretchFactor(1, 1);

    layout->addWidget(queueLabel_);
    layout->addLayout(buttons);
    layout->addWidget(mainSplit, 1);
    setCentralWidget(central);

    // ---- the engine ----
    host_ = new EngineHost(std::move(options));
    host_->moveToThread(&engineThread_);
    connect(&engineThread_, &QThread::finished, host_, &QObject::deleteLater);
    connect(&engineThread_, &QThread::started, host_, &EngineHost::start);
    // Queued, whichever thread a line comes from: a line Qt itself writes
    // while the window is being drawn must not change the window right then.
    connect(host_, &EngineHost::eventReady, this, &MainWindow::onEvent, Qt::QueuedConnection);
    connect(host_, &EngineHost::ready, this, &MainWindow::onReady);
    connect(host_, &EngineHost::windowSettings, this, [this](bool logAutoscroll) { autoscroll_ = logAutoscroll; });
    connect(host_, &EngineHost::failedToStart, this, [this] {
        statusBar()->showMessage(tr("The engine could not start: see the log."));
        if (start_.smokeTest || testing_ || !start_.testScript.isEmpty()) QApplication::exit(1);
    });

    // ---- menus ----
    QMenu *file = menuBar()->addMenu(tr("&File"));
    QAction *add = file->addAction(tr("&Add Job(s)…"));
    add->setShortcut(QKeySequence::Open);
    file->addSeparator();
    QAction *quit = file->addAction(tr("&Quit"));
    quit->setShortcut(QKeySequence::Quit);
    connect(quit, &QAction::triggered, this, &QWidget::close);

    QMenu *queue = menuBar()->addMenu(tr("&Queue"));
    configure_ = queue->addAction(tr("&Configure…"));
    queue->addSeparator();
    remove_ = queue->addAction(tr("&Remove from Queue"));
    remove_->setShortcut(QKeySequence::Delete);
    clear_ = queue->addAction(tr("C&lear"));
    up_ = queue->addAction(tr("Move &Up"));
    up_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Up));
    down_ = queue->addAction(tr("Move &Down"));
    down_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Down));
    queue->addSeparator();
    copyLayout_ = queue->addAction(tr("Copy Layout"));
    pasteLayout_ = queue->addAction(tr("Paste Layout"));
    connect(configure_, &QAction::triggered, this, [this] {
        const QList<QTreeWidgetItem *> selected = tree_->selectedItems();
        if (selected.size() == 1) openSetup(placeOf(selected.first()));
    });
    // the saved track names: a window asks, the engine answers, every window that shows them hears
    previewLink_ = new PreviewLink(this);
    connect(previewLink_, &PreviewLink::openAsked, this, [this](const QString &video, const QString &fonts) {
        askPreview([host = host_, video, fonts] { host->runPreviewOpen(video, fonts); });
    });
    connect(previewLink_, &PreviewLink::showAsked, this,
            [this](const QString &script, bool withScript, const QStringList &fontFiles, bool withFonts,
                   qlonglong frame, bool played) {
                askPreview([host = host_, script, withScript, fontFiles, withFonts, frame, played] {
                    host->runPreviewShow(script, withScript, fontFiles, withFonts, frame, played);
                });
            });
    connect(previewLink_, &PreviewLink::fontsAsked, this, [this] { askPreview([host = host_] { host->runFonts(); }); });
    connect(previewLink_, &PreviewLink::favoritesAsked, this,
            [this](const QString &action, const QString &first, const QString &second, const QString &third) {
                askPreview([host = host_, action, first, second, third] {
                    host->runFavoriteColors(action, first, second, third);
                });
            });
    connect(previewLink_, &PreviewLink::closeAsked, this,
            [this] { askPreview([host = host_] { host->runPreviewClose(); }); });
    namesLink_ = new TrackNamesLink(this);
    connect(
        namesLink_, &TrackNamesLink::asked, this,
        [this](const QString &action, const QString &first, const QString &second, bool audio) {
            ask([host = host_, action, first, second, audio] { host->runTrackNames(action, first, second, audio); });
        });
    modelsLink_ = new ModelsLink(this);
    connect(modelsLink_, &ModelsLink::asked, this, [this](const QString &action, const QStringList &ids) {
        modelsWorking_ = true;
        ask([host = host_, action, ids, list = modelListFile_] { host->runModels(action, ids, list); });
    });
    connect(modelsLink_, &ModelsLink::stopAsked, this, [this] { host_->cancel(); });
    fontsLink_ = new FontsLink(this);
    connect(fontsLink_, &FontsLink::asked, this, [this](const QString &action, const QStringList &from) {
        if (action != QLatin1String("look")) fontsChanged_ = true;
        ask([host = host_, action, from] { host->runFontsLibrary(action, from); });
    });
    connect(fontsLink_, &FontsLink::ocrFontAsked, this, [this](const QString &name) {
        ocrFontAsked_ = true;
        ask([host = host_, name] { host->runSet({{QStringLiteral("ocr.font_name"), name}}); });
    });
    dictLink_ = new DictLink(this);
    connect(dictLink_, &DictLink::asked, this,
            [this](const QString &request) { ask([host = host_, request] { host->runOcrDictionaries(request); }); });
    connect(dictLink_, &DictLink::romajiAsked, this, [this](const QString &action, const QStringList &addresses) {
        romajiBuilding_ = true;
        ask([host = host_, action, addresses] { host->runRomaji(action, addresses); });
    });
    connect(copyLayout_, &QAction::triggered, this, &MainWindow::copyLayout);
    connect(pasteLayout_, &QAction::triggered, this, &MainWindow::pasteLayout);
    queue->setToolTipsVisible(true);

    QMenu *tools = menuBar()->addMenu(tr("&Tools"));
    QAction *settings = tools->addAction(tr("&Settings…"));
    settings_ = settings;
    add_ = add;
    connect(settings, &QAction::triggered, this, &MainWindow::openSettings);
    connect(settingsButton, &QPushButton::clicked, this, &MainWindow::openSettings);
    connect(tools->addAction(tr("&Models…")), &QAction::triggered, this, [this] { openModels(this); });
    connect(tools->addAction(tr("&Fonts…")), &QAction::triggered, this, [this] { openFonts(this); });
    tools->addSeparator();
    // what the engine can say about itself and a file, into the log
    connect(tools->addAction(tr("List the Settings")), &QAction::triggered, this,
            [this] { ask([host = host_] { host->runSettings(); }); });
    connect(tools->addAction(tr("List the External Programs")), &QAction::triggered, this,
            [this] { ask([host = host_] { host->runTools(); }); });
    connect(tools->addAction(tr("GPU Info")), &QAction::triggered, this,
            [this] { ask([host = host_] { host->runGpuInfo(); }); });
    connect(tools->addAction(tr("Probe a File…")), &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Media file"));
        if (!path.isEmpty()) ask([host = host_, path] { host->runProbe(path); });
    });
    connect(tools->addAction(tr("Mux Options of a Merge Plan…")), &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Merge plan"), QString(), tr("Merge plan (*.json)"));
        if (!path.isEmpty()) ask([host = host_, path] { host->runMuxOptions(path); });
    });

    // ---- what the buttons and the tree do ----
    connect(addButton, &QPushButton::clicked, this, [this] { openAddDialog({}); });
    connect(add, &QAction::triggered, this, [this] { openAddDialog({}); });
    connect(removeButton_, &QPushButton::clicked, this, &MainWindow::removeSelected);
    connect(remove_, &QAction::triggered, this, &MainWindow::removeSelected);
    connect(clearButton_, &QPushButton::clicked, this, &MainWindow::clearQueue);
    connect(clear_, &QAction::triggered, this, &MainWindow::clearQueue);
    connect(upButton_, &QPushButton::clicked, this, [this] { moveSelected(-1); });
    connect(up_, &QAction::triggered, this, [this] { moveSelected(-1); });
    connect(downButton_, &QPushButton::clicked, this, [this] { moveSelected(1); });
    connect(down_, &QAction::triggered, this, [this] { moveSelected(1); });

    connect(tree_, &QTreeWidget::itemSelectionChanged, this, [this] {
        if (filling_) return;
        updateControls();
        updateDetails();
    });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this] {
        if (!filling_) updateDetails();
    });
    auto remember = [this](QTreeWidgetItem *item, bool open) {
        if (filling_) return;
        const Place place = placeOf(item);
        if (place.entry < 0 || place.source >= 0) return;
        if (place.job < 0) {
            queue_[place.entry].open = open;
        } else {
            queue_[place.entry].jobs[place.job].open = open;
        }
    };
    connect(tree_, &QTreeWidget::itemExpanded, this, [remember](QTreeWidgetItem *item) { remember(item, true); });
    connect(tree_, &QTreeWidget::itemCollapsed, this, [remember](QTreeWidgetItem *item) { remember(item, false); });
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) { openSetup(placeOf(item)); });
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, &MainWindow::contextMenu);

    resize(1300, 850);
    fillTree({});
    updateStatus();
    engineThread_.start();
}

MainWindow::~MainWindow() {
    host_->cancel();
    engineThread_.quit();
    engineThread_.wait();
}

void MainWindow::closeEvent(QCloseEvent *event) {
    // During a run the engine's thread is busy with the queue: nothing asked of it below could be done before the
    // queue ends (the window froze until its last job). So the run is stopped first, and the window closes when it
    // has ended.
    if (running_ && closeWhenStopped_) { // (asked already: the run is stopping, and the window closes as it ends)
        event->ignore();
        return;
    }
    if (running_) {
        const bool stop =
            testing_ || QMessageBox::question(this, tr("A queue is running"),
                                              tr("Stop the job that is running and close?")) == QMessageBox::Yes;
        if (!stop) {
            event->ignore();
            return;
        }
        // (the queue may have ended while the question was open: then there is nothing to stop, the window
        // closes now)
        if (running_) {
            closeWhenStopped_ = true;
            stopQueue();
            event->ignore();
            return;
        }
    }
    // The window's size is a kept setting: stored through the engine, in its
    // thread. A test's window is not the user's.
    if (ready_ && (!testing_ || closeAsUser_) && !start_.smokeTest) {
        const QSize size = this->size();
        QMetaObject::invokeMethod(
            host_,
            [host = host_, size] {
                host->storeSetting(QStringLiteral("gui.window_width"), QString::number(size.width()));
                host->storeSetting(QStringLiteral("gui.window_height"), QString::number(size.height()));
            },
            Qt::BlockingQueuedConnection);
    }
    // The layouts are kept for the queue of the window that is open: gone when it closes, as in the Python app.
    if (ready_ && !start_.smokeTest) {
        QMetaObject::invokeMethod(host_, [host = host_] { host->runLayoutClear(); }, Qt::BlockingQueuedConnection);
        // ... and what an open set-up window's style editor took out of the files
        if (setupDialog_ && setupDialog_->editedSomething())
            QMetaObject::invokeMethod(
                host_, [host = host_, session = editSession_] { host->runEditClose(session); },
                Qt::BlockingQueuedConnection);
    }
    event->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event) {
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event) {
    QStringList paths;
    const QList<QUrl> urls = event->mimeData()->urls();
    for (const QUrl &url : urls)
        if (url.isLocalFile()) paths.append(url.toLocalFile());
    if (paths.isEmpty()) return;
    event->acceptProposedAction();
    openAddDialog(paths);
}

void MainWindow::onReady(int width, int height) {
    ready_ = true;
    if (start_.testScript.isEmpty()) resize(width, height);
    updateStatus();
    if (start_.smokeTest) {
        ask([host = host_] { host->runSettings(); });
        return;
    }
    if (!start_.testScript.isEmpty()) {
        QFile script(start_.testScript);
        const QJsonDocument steps =
            script.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(script.readAll()) : QJsonDocument();
        if (!steps.isArray()) {
            std::fprintf(stderr, "vsg-gui: %s is no list of steps\n", qPrintable(start_.testScript));
            QApplication::exit(3);
            return;
        }
        testSteps_ = steps.array();
        testing_ = true;
        scheduleTest();
        return;
    }
    if (!start_.paths.isEmpty()) openAddDialog(start_.paths);
}

// ---------------------------------------------------------------- engine

template <class Call> void MainWindow::askPreview(Call call) {
    ++previewPending_;
    QMetaObject::invokeMethod(host_, std::move(call), Qt::QueuedConnection);
}

template <class Call> void MainWindow::ask(Call call) {
    ++pending_;
    updateStatus();
    QMetaObject::invokeMethod(host_, std::move(call), Qt::QueuedConnection);
}

void MainWindow::onEvent(const vsg::Event &event) {
    if (const auto *found = std::get_if<vsg::EventJobs>(&event)) {
        // the queue shows them; the log only says how many
        foundJobs_ = *found;
        appendLine(found->batch
                       ? tr("%1 job(s) found, a batch from %2").arg(found->jobs.size()).arg(text(found->folder))
                       : tr("%1 job(s) found").arg(found->jobs.size()),
                   vsg::LogLevel::Info);
        return;
    }
    if (const auto *setting = std::get_if<vsg::EventSetting>(&event)) {
        if (gatheringSettings_) {
            gathered_.append(*setting); // for the settings window, not for the log
            return;
        }
        if (settingsDialog_) settingsDialog_->stored(text(setting->name), text(setting->value));
        if (setting->name == "log.autoscroll")
            autoscroll_ = setting->value == "true"; // changed in the settings window: from now on
    }
    if (const auto *started = std::get_if<vsg::EventJobStarted>(&event)) {
        jobStarted(*started); // the row shows it; the job's own lines follow in the log
        return;
    }
    if (const auto *finished = std::get_if<vsg::EventJobFinished>(&event)) {
        jobFinished(*finished);
        return;
    }
    if (const auto *archived = std::get_if<vsg::EventLogsArchived>(&event)) {
        // the batch's logs are in one zip now: its jobs say where their log is
        if (archived->entry >= 0 && archived->entry < count(queue_))
            for (QueueJob &job : queue_[static_cast<int>(archived->entry)].jobs)
                for (const std::string &name : archived->files)
                    if (!job.logFile.isEmpty() && QFileInfo(job.logFile).fileName() == text(name))
                        job.logFile = tr("%1 (in %2)").arg(text(name), text(archived->zip));
        updateDetails();
        return;
    }
    if (const auto *setup = std::get_if<vsg::EventSetup>(&event)) {
        openedSetup_ = *setup; // its window shows it; the log only says what was found
        int tracks = 0;
        for (const auto &[source, list] : setup->setup.tracks) tracks += count(list);
        appendLine(setup->setup.from_saved
                       ? tr("Set-up of %1: %2 track(s) in %3 source(s), its saved layout put back (%4 row(s))")
                             .arg(QFileInfo(text(setup->job.sources.front().path)).fileName())
                             .arg(tracks)
                             .arg(setup->setup.tracks.size())
                             .arg(setup->setup.rows.size())
                       : tr("Set-up of %1: %2 track(s) in %3 source(s)")
                             .arg(QFileInfo(text(setup->job.sources.front().path)).fileName())
                             .arg(tracks)
                             .arg(setup->setup.tracks.size()),
                   vsg::LogLevel::Info);
        return;
    }
    if (const auto *layout = std::get_if<vsg::EventLayout>(&event)) {
        layoutArrived(*layout);
        if (layout->what == "shown") return; // a layout read to be copied: the log says so in a line of its own
        // (a saved or pasted one: its line in the log, below)
    }
    if (const auto *track = std::get_if<vsg::EventEditTrack>(&event)) {
        readyTrack_ = *track; // the set-up window opens the editor on it, once the command has ended
        appendLine(tr("Track made ready for the style editor: %1 line(s), %2 style(s), %3 font(s)")
                       .arg(track->view.lines.size())
                       .arg(track->view.styles.size())
                       .arg(track->fonts.size()),
                   vsg::LogLevel::Info);
        return;
    }
    if (const auto *preview = std::get_if<vsg::EventPreview>(&event)) {
        Q_EMIT previewLink_->opened(*preview);
        // (the line in the log, below)
    }
    if (const auto *fonts = std::get_if<vsg::EventFonts>(&event)) {
        if (settingsDialog_) settingsDialog_->setFonts(*fonts); // "Default Font" offers them
        // (asked for by the settings window alone: the style editor's panel, if one is open, is left as it is)
        if (!std::exchange(fontsForSettings_, false)) Q_EMIT previewLink_->fontsArrived(*fonts);
        return;
    }
    if (const auto *colors = std::get_if<vsg::EventFavoriteColors>(&event)) {
        if (colors->changed)
            appendLine(tr("Favorite colors: %1, kept in %2").arg(colors->colors.size()).arg(text(colors->file)),
                       vsg::LogLevel::Info);
        Q_EMIT previewLink_->favoritesArrived(*colors); // the editor and the manage window show them
        return;
    }
    if (const auto *picture = std::get_if<vsg::EventPreviewFrame>(&event)) {
        Q_EMIT previewLink_->shown(*picture); // the editor shows it
        return;
    }
    if (const auto *external = std::get_if<vsg::EventExternalSubtitles>(&event)) {
        externalFound_ = external->tracks; // the set-up window lists them, once the command has ended
        return;
    }
    if (const auto *library = std::get_if<vsg::EventFontLibrary>(&event)) {
        Q_EMIT fontsLink_->arrived(*library);
        return;
    }
    if (const auto *added = std::get_if<vsg::EventFontsAdded>(&event)) {
        Q_EMIT fontsLink_->added(*added);
        return;
    }
    if (const auto *models = std::get_if<vsg::EventModels>(&event); models && settingsDialog_)
        settingsDialog_->setModels(*models); // "Separation Model" offers the app's
    if (const auto *models = std::get_if<vsg::EventModels>(&event)) {
        Q_EMIT modelsLink_->arrived(*models); // the models window shows them (the fetch's own lines are in the log)
        return;
    }
    if (const auto *shown = std::get_if<vsg::EventOcrDictionaries>(&event)) {
        Q_EMIT dictLink_->arrived(*shown); // the editor shows it (nothing of it for the log)
        return;
    }
    if (const auto *romaji = std::get_if<vsg::EventRomaji>(&event)) {
        romajiBuilding_ = false;
        if (romaji->built) appendLine(text(romaji->message), romaji->ok ? vsg::LogLevel::Info : vsg::LogLevel::Error);
        Q_EMIT dictLink_->romajiArrived(*romaji);
        return;
    }
    if (const auto *names = std::get_if<vsg::EventTrackNames>(&event)) {
        QStringList all;
        for (const std::string &name : names->names) all.append(text(name));
        if (names->changed)
            appendLine(
                (names->audio ? tr("Saved audio track names: %1, kept in %2") : tr("Saved track names: %1, kept in %2"))
                    .arg(all.size())
                    .arg(text(names->file)),
                vsg::LogLevel::Info);
        Q_EMIT namesLink_->arrived(all, names->changed, names->audio); // the windows show them
        return;
    }
    if (const auto *states = std::get_if<vsg::EventLayoutStates>(&event)) {
        statesArrived(*states); // the rows show them
        return;
    }
    if (const auto *list = std::get_if<vsg::EventTrackList>(&event)) {
        tracksArrived(*list); // the details panel shows them
        return;
    }
    if (const auto *progress = std::get_if<vsg::EventProgress>(&event)) {
        statusBar()->showMessage(tr("Working: %1 (%2%)").arg(text(progress->task)).arg(int(progress->done * 100)));
        // (an image track being read for the style editor: the set-up window says how far it is)
        if (setupDialog_) setupDialog_->trackProgress(text(progress->task), progress->done);
        if (romajiBuilding_) Q_EMIT dictLink_->romajiProgress(text(progress->task), progress->done);
        if (modelsWorking_) Q_EMIT modelsLink_->progress(text(progress->task), progress->done);
        return;
    }

    // The same wording the command line prints (engine/text.h).
    const std::string line = vsg::event_text(event);
    vsg::LogLevel level = vsg::LogLevel::Info;
    if (const auto *log = std::get_if<vsg::EventLog>(&event)) {
        level = log->line.level;
        if (level == vsg::LogLevel::Error) errors_.append(text(log->line.text));
        // (what a build of the romaji list is doing, for the editor's progress line)
        if (romajiBuilding_ && level == vsg::LogLevel::Info) Q_EMIT dictLink_->romajiProgress(text(log->line.text), -1);
    }

    if (const auto *result = std::get_if<vsg::EventResult>(&event);
        result && (result->command.starts_with("preview-") || result->command == "edit-close" ||
                   result->command == "fonts" || result->command == "favorite-colors")) {
        // the style editor's own commands: not the window's "Working…", and no line unless one failed
        if (previewPending_ > 0) --previewPending_;
        if (result->status != vsg::Status::Ok) {
            if (!line.empty()) appendLine(text(line), vsg::LogLevel::Error);
            if (result->command.starts_with("preview-"))
                Q_EMIT previewLink_->failed(errors_.isEmpty() ? text(line) : errors_.last());
        }
        errors_.clear();
        if (testing_) scheduleTest();
        return;
    }
    if (const auto *result = std::get_if<vsg::EventResult>(&event)) {
        if (result->status != vsg::Status::Ok) level = vsg::LogLevel::Error;
        if (!line.empty()) appendLine(text(line), level);
        if (pending_ > 0) --pending_;
        if (result->command == "jobs") jobsDone(result->status);
        if (result->command == "settings" && gatheringSettings_) settingsListed(result->status);
        if (result->command == "set") {
            if (std::exchange(ocrFontAsked_,
                              false)) // the fonts window's "Use as OCR Font": not the settings window's Save
                Q_EMIT fontsLink_->ended(
                    result->status == vsg::Status::Ok ? QStringLiteral("ok") : QStringLiteral("failed"), errors_);
            else
                settingsStored(result->status);
        }
        if (result->command == "external-subtitles" && setupDialog_)
            setupDialog_->addExternal(std::exchange(externalFound_, {}), std::exchange(externalAsked_, 0));
        if (result->command == "setup") setupArrived(result->status);
        if (result->command == "setup-save") setupSaved(result->status);
        const QString lastError = errors_.isEmpty() ? QString() : errors_.last();
        if (result->command == "fonts-library") {
            Q_EMIT fontsLink_->ended(
                result->status == vsg::Status::Ok ? QStringLiteral("ok") : QStringLiteral("failed"), errors_);
            // the folder may hold other fonts now: the settings window's list is filled again
            if (settingsDialog_ && fontsChanged_) listFontsForSettings();
            fontsChanged_ = false;
        }
        if (result->command == "models") {
            modelsWorking_ = false;
            Q_EMIT modelsLink_->ended(result->status == vsg::Status::Ok          ? QStringLiteral("ok")
                                      : result->status == vsg::Status::Cancelled ? QStringLiteral("cancelled")
                                                                                 : QStringLiteral("failed"),
                                      errors_);
        }
        errors_.clear();
        updateStatus();
        // (after the status line was set to "Ready": these say how the copy or the paste went)
        if (result->command == "edit-track" && setupDialog_) {
            const std::optional<vsg::EventEditTrack> ready = std::exchange(readyTrack_, std::nullopt);
            if (result->status == vsg::Status::Ok && ready)
                setupDialog_->trackReady(*ready);
            else
                setupDialog_->trackFailed(result->status == vsg::Status::Cancelled ? tr("Stopped.") : lastError);
        }
        if (result->command == "layout") layoutCopied(result->status);
        if (result->command == "layout-paste") layoutPasted(result->status, lastError);
        if (result->command == "analyze" || result->command == "merge") queueDone(result->status);
        if (start_.smokeTest) QApplication::exit(result->status == vsg::Status::Ok ? 0 : 1);
        if (testing_) scheduleTest();
        return;
    }
    if (!line.empty()) appendLine(text(line), level);
}

void MainWindow::jobsDone(vsg::Status status) {
    const std::optional<vsg::EventJobs> found = std::exchange(foundJobs_, std::nullopt);
    if (!addDialog_) return;
    addDialog_->setBusy(false);
    if (status != vsg::Status::Ok) {
        addDialog_->showProblem(errors_.isEmpty() ? tr("The jobs could not be looked for: see the log.")
                                                  : errors_.last());
    } else if (!found || found->jobs.empty()) {
        addDialog_->showProblem(tr("No matching jobs could be discovered from the provided paths."));
    } else {
        addToQueue(*found);
        addDialog_->accept();
    }
}

// ---------------------------------------------------------- running the queue

void MainWindow::startAnalyze() {
    startQueue(false);
}

void MainWindow::startMerge() {
    startQueue(true);
}

void MainWindow::startQueue(bool merge) {
    if (running_ || !ready_ || queue_.isEmpty()) return;
    std::vector<vsg::Engine::QueueEntry> queue;
    for (QueueEntry &entry : queue_) {
        vsg::Engine::QueueEntry one;
        one.batch = entry.batch;
        for (QueueJob &job : entry.jobs) {
            one.jobs.push_back(job.job);
            job.status = tr("Waiting");
            job.delays.clear();
            job.error.clear();
            job.notes.clear();
            job.stability.clear();
            job.result.clear();
            job.output.clear();
            job.damaged = 0;
            // (and what the details panel shows of the last run: a job this run does not reach shows none of it)
            job.audit.clear();
            job.madeFlac.clear();
            job.debugFolder.clear();
            job.logFile.clear();
            job.folder.clear();
        }
        queue.push_back(std::move(one));
    }
    running_ = true;
    stopping_ = false;
    closeWhenStopped_ = false; // (a close of a run before is not this run's)
    merging_ = merge;
    analyzed_ = failed_ = skipped_ = damaged_ = 0;
    QList<Place> selected;
    for (const QTreeWidgetItem *item : tree_->selectedItems()) selected.append(placeOf(item));
    fillTree(selected);
    if (merge)
        ask([host = host_, queue] { host->runMerge(queue); });
    else
        ask([host = host_, queue] { host->runAnalyze(queue); });
}

void MainWindow::stopQueue() {
    if (!running_ || stopping_) return;
    stopping_ = true;
    host_->cancel();
    updateControls();
    statusBar()->showMessage(tr("Stopping…"));
}

void MainWindow::showJob(Place place) {
    QTreeWidgetItem *row = itemAt(place);
    if (!row) return;
    const QueueJob &job = queue_[place.entry].jobs[place.job];
    row->setText(C_DELAYS, job.delays);
    paintJob(row, job);
    if (queue_[place.entry].batch && row->parent()) row->parent()->setText(C_STATUS, batchStatus(queue_[place.entry]));
    updateDetails();
}

void MainWindow::paintJob(QTreeWidgetItem *row, const QueueJob &job) const {
    row->setText(C_STATUS, job.status);
    // red: it failed, or its output has a damaged track; amber: it went through and something wants a look;
    // green: it went through
    const QColor colour = job.result == QLatin1String("Failed") || job.damaged > 0 ? QColor(0xd0, 0x30, 0x30)
                          : !job.notes.isEmpty()                                   ? QColor(0xb0, 0x80, 0x00)
                          : job.result == QLatin1String("Analyzed")                ? QColor(0x20, 0x90, 0x40)
                          : job.result == QLatin1String("Merged")                  ? QColor(0x20, 0x90, 0x40)
                                                                                   : QColor();
    row->setData(C_STATUS, Qt::ForegroundRole, colour.isValid() ? QVariant(colour) : QVariant());
    // the tip: why it failed, what wants a look, or (before a run) what of its layout does not fit: the engine's words
    std::vector<std::string> issues;
    for (const QString &issue : job.issues) issues.push_back(issue.toStdString());
    row->setToolTip(C_STATUS, job.result == QLatin1String("Failed") ? job.error
                              : !job.notes.isEmpty()                ? job.notes.join(QLatin1Char('\n'))
                              : job.result.isEmpty()                ? text(vsg::setup::issues_tip(issues))
                                                                    : QString());
}

QString MainWindow::batchStatus(const QueueEntry &entry) const {
    int analyzed = 0, merged = 0, failed = 0, noted = 0, skipped = 0, damaged = 0;
    for (const QueueJob &job : entry.jobs) {
        damaged += job.damaged > 0 ? 1 : 0;
        analyzed += job.result == QLatin1String("Analyzed") ? 1 : 0;
        merged += job.result == QLatin1String("Merged") ? 1 : 0;
        failed += job.result == QLatin1String("Failed") ? 1 : 0;
        skipped += job.result == QLatin1String("Skipped") ? 1 : 0;
        noted += job.notes.isEmpty() ? 0 : 1;
    }
    QString said = tr("%1 job(s)").arg(entry.jobs.size());
    if (merged + skipped > 0) {
        said += tr(": %1 merged").arg(merged);
        if (damaged > 0) said += tr(", %1 with a damaged track").arg(damaged);
        if (noted > 0) said += tr(", %1 with notes").arg(noted);
        if (failed > 0) said += tr(", %1 failed").arg(failed);
        if (skipped > 0) said += tr(", %1 not set up").arg(skipped);
        return said;
    }
    if (analyzed + failed == 0) {
        // before a run: how many are set up
        int configured = 0;
        for (const QueueJob &job : entry.jobs) configured += job.configured ? 1 : 0;
        if (configured == 0) return said;
        return said +
               (configured == entry.jobs.size() ? tr(", all configured") : tr(", %1 configured").arg(configured));
    }
    said += tr(": %1 analyzed").arg(analyzed);
    if (noted > 0) said += tr(", %1 with notes").arg(noted);
    if (failed > 0) said += tr(", %1 failed").arg(failed);
    return said;
}

void MainWindow::jobStarted(const vsg::EventJobStarted &started) {
    const Place place{static_cast<int>(started.entry), static_cast<int>(started.job), -1};
    if (place.entry >= count(queue_) || place.job >= count(queue_[place.entry].jobs)) return;
    QueueJob &job = queue_[place.entry].jobs[place.job];
    job.status = merging_ ? tr("Merging…") : tr("Analyzing…");
    job.folder = text(started.folder);
    job.logFile = text(started.log_file);
    showJob(place);
    if (QTreeWidgetItem *row = itemAt(place)) tree_->scrollToItem(row);
    if (stopAtJob_ > 0 && started.number == stopAtJob_) stopQueue(); // (the tests)
    // a Stop asked before the queue began was undone by the engine's start: asked again now
    if (stopping_) host_->cancel();
    if (closeAtJob_ > 0 && started.number == closeAtJob_) { // (the tests: closed as the user closes it)
        closeAsUser_ = true;
        close();
    }
}

void MainWindow::jobFinished(const vsg::EventJobFinished &finished) {
    const Place place{static_cast<int>(finished.entry), static_cast<int>(finished.job), -1};
    if (place.entry >= count(queue_) || place.job >= count(queue_[place.entry].jobs)) return;
    QueueJob &job = queue_[place.entry].jobs[place.job];
    job.result = text(finished.status);
    job.error = text(finished.error);
    job.output = text(finished.output);
    if (finished.status == "Skipped") {
        // a job of a merge that was never set up: passed over, and it says so
        ++skipped_;
        job.status = tr("Not run: not set up");
        showJob(place);
        return;
    }
    job.notes.clear();
    for (const std::string &note : finished.notes) job.notes.append(text(note));
    // the final audit's verdict, said for a clean job too (its findings are among the notes)
    job.audit = finished.status != "Merged" ? QString()
                : !finished.audited         ? tr("the output could not be read back: nothing was checked")
                : finished.audit_issues.empty() && finished.audit_not_built.empty() ? tr("passed, no issues")
                : finished.audit_issues.empty()
                    ? tr("no issues; %1 check(s) not built yet").arg(finished.audit_not_built.size())
                    : tr("%1 issue(s), listed below").arg(finished.audit_issues.size());
    job.madeFlac.clear();
    for (const std::string &track : finished.flac_conversions) job.madeFlac.append(text(track));
    job.debugFolder = text(finished.debug_folder);
    // the status says when something wants a look; the panel says what
    job.damaged = static_cast<int>(finished.damaged_tracks);
    if (job.damaged > 0) ++damaged_;
    job.status = job.damaged == 1        ? tr("%1 · damaged track").arg(job.result)
                 : job.damaged > 1       ? tr("%1 · %2 damaged tracks").arg(job.result).arg(job.damaged)
                 : job.notes.isEmpty()   ? job.result
                 : job.notes.size() == 1 ? tr("%1 · 1 note").arg(job.result)
                                         : tr("%1 · %2 notes").arg(job.result).arg(job.notes.size());
    job.stability.clear();
    for (const vsg::analysis::SyncStability &s : finished.sync_stability) {
        const QString source = text(s.source);
        if (s.reason) {
            job.stability.append(tr("%1: not checked (too few windows: %2)").arg(source).arg(s.chunk_count));
        } else if (s.is_stepping) {
            job.stability.append(s.variance_detected
                                     ? tr("%1: in %2 steps; varies inside them by up to %3 ms")
                                           .arg(source)
                                           .arg(s.cluster_count)
                                           .arg(s.max_variance_ms, 0, 'f', 3)
                                     : tr("%1: in %2 steps, steady inside each").arg(source).arg(s.cluster_count));
        } else if (s.variance_detected) {
            job.stability.append(tr("%1: varies by up to %2 ms; %3 of %4 windows stand out")
                                     .arg(source)
                                     .arg(s.max_variance_ms, 0, 'f', 3)
                                     .arg(s.outlier_count)
                                     .arg(s.chunk_count));
        } else {
            job.stability.append(tr("%1: steady over %2 windows (spread %3 ms)")
                                     .arg(source)
                                     .arg(s.chunk_count)
                                     .arg(s.std_dev_ms.value_or(0.0), 0, 'f', 3));
        }
    }
    QStringList delays;
    for (const vsg::EventJobFinished::SourceDelay &delay : finished.delays)
        if (delay.source != "Source 1")
            delays.append(QStringLiteral("%1: %2%3 ms")
                              .arg(text(delay.source), delay.delay.value >= 0 ? QStringLiteral("+") : QString())
                              .arg(delay.delay.value));
    job.delays = delays.join(QStringLiteral(",  "));
    if (finished.status == "Analyzed" || finished.status == "Merged") {
        ++analyzed_;
        if (finished.delays.empty()) job.delays = tr("(only Source 1)");
    }
    if (finished.status == "Failed") ++failed_;
    showJob(place);
}

void MainWindow::queueDone(vsg::Status status) {
    running_ = false;
    stopping_ = false;
    // what was not reached keeps saying so
    for (QueueEntry &entry : queue_)
        for (QueueJob &job : entry.jobs)
            if (job.status == tr("Waiting")) job.status = tr("Not run");
    QList<Place> selected;
    for (const QTreeWidgetItem *item : tree_->selectedItems()) selected.append(placeOf(item));
    fillTree(selected);
    QString said = (status == vsg::Status::Cancelled ? tr("Stopped: %1 %2, %3 failed") : tr("Done: %1 %2, %3 failed"))
                       .arg(analyzed_)
                       .arg(merging_ ? tr("merged") : tr("analyzed"))
                       .arg(failed_);
    if (skipped_ > 0) said += tr(", %1 not set up (passed over)").arg(skipped_);
    if (damaged_ > 0) said += tr(", %1 with a damaged track").arg(damaged_);
    statusBar()->showMessage(said);
    // the window was closed during the run: now it can be
    if (closeWhenStopped_) QTimer::singleShot(0, this, [this] { close(); });
}

void MainWindow::openSettings() {
    if (settingsDialog_ || gatheringSettings_ || !ready_) return;
    gatheringSettings_ = true;
    gathered_.clear();
    ask([host = host_] { host->runSettings(); });
}

void MainWindow::openFonts(QWidget *parent) {
    if (FontsDialog::current()) {
        FontsDialog::current()->raise();
        return;
    }
    FontsDialog::setQuiet(testing_);
    auto *fonts = new FontsDialog(fontsLink_, parent);
    fonts->setAttribute(Qt::WA_DeleteOnClose);
    fonts->open();
}

void MainWindow::openModels(QWidget *parent) {
    if (ModelsDialog::current()) {
        ModelsDialog::current()->raise();
        return;
    }
    ModelsDialog::setQuiet(testing_);
    auto *models = new ModelsDialog(modelsLink_, parent);
    models->setAttribute(Qt::WA_DeleteOnClose);
    models->open();
}

void MainWindow::settingsListed(vsg::Status status) {
    gatheringSettings_ = false;
    const QList<vsg::EventSetting> settings = std::exchange(gathered_, {});
    if (status != vsg::Status::Ok) return;
    settingsDialog_ = new SettingsDialog(settings, this);
    settingsDialog_->setAttribute(Qt::WA_DeleteOnClose);
    connect(settingsDialog_, &SettingsDialog::trackNamesRequested, this, [this] {
        auto *names = new TrackNamesDialog(namesLink_, false, false, QString(), settingsDialog_);
        names->setAttribute(Qt::WA_DeleteOnClose);
        names->open();
    });
    connect(settingsDialog_, &SettingsDialog::modelsRequested, this, [this] { openModels(settingsDialog_); });
    connect(settingsDialog_, &SettingsDialog::fontsRequested, this, [this] { openFonts(settingsDialog_); });
    connect(settingsDialog_, &SettingsDialog::dictionariesRequested, this, [this] {
        OcrDictionaryDialog::setQuiet(testing_);
        auto *editor = new OcrDictionaryDialog(dictLink_, settingsDialog_);
        editor->setAttribute(Qt::WA_DeleteOnClose);
        editor->open();
    });
    connect(settingsDialog_, &SettingsDialog::saveRequested, this, [this](const SettingsDialog::Changes &changes) {
        settingsDialog_->setBusy(true);
        ask([host = host_, changes] { host->runSet(changes); });
    });
    settingsDialog_->open();
    listFontsForSettings();
    // (the models, for "Separation Model": listed as the models window lists them)
    ask([host = host_, list = modelListFile_] { host->runModels(QStringLiteral("list"), {}, list); });
}

void MainWindow::listFontsForSettings() {
    fontsForSettings_ = true;
    askPreview(
        [host = host_] { host->runFonts(); }); // (counted as the style editor's own questions are: its result is)
}

void MainWindow::settingsStored(vsg::Status status) {
    if (!settingsDialog_) return;
    settingsDialog_->setBusy(false);
    if (status == vsg::Status::Ok) {
        settingsDialog_->accept();
    } else {
        // what was refused stays as typed, to be put right; the rest is stored
        settingsDialog_->showProblem(errors_.isEmpty() ? tr("The settings could not be stored: see the log.")
                                                       : errors_.join(QLatin1Char('\n')));
    }
}

void MainWindow::openSetup(Place place) {
    // a job's row, or one of its sources' rows; one set-up at a time, and none while the queue runs
    // (the engine may still be listing a source's tracks for the details panel: the set-up is asked for after it)
    if (place.entry < 0 || place.job < 0 || setupDialog_ || setupAsked_ || running_ || !ready_) return;
    setupAsked_ = true;
    ask([host = host_, job = queue_[place.entry].jobs[place.job].job] { host->runSetup(job); });
}

void MainWindow::setupArrived(vsg::Status status) {
    const std::optional<vsg::EventSetup> opened = std::exchange(openedSetup_, std::nullopt);
    setupAsked_ = false;
    if (status != vsg::Status::Ok || !opened) return;
    setupDialog_ = new SetupDialog(opened->job, opened->setup, namesLink_, previewLink_, this);
    setupDialog_->setAttribute(Qt::WA_DeleteOnClose);
    // the style editor's files of this visit: one folder, by a name of its own, gone when the window closes
    static int visits = 0;
    editSession_ = std::format("window_{}_{}", QCoreApplication::applicationPid(), ++visits);
    connect(setupDialog_, &SetupDialog::editRequested, this, [this](int row) {
        ask([host = host_, setup = setupDialog_->setup(), row, session = editSession_, answers = ocrAnswers_] {
            host->runEditRow(setup, static_cast<size_t>(row), session, answers);
        });
    });
    // "Stop" while a track is made ready (an image track's OCR takes its time)
    connect(setupDialog_, &SetupDialog::stopRequested, this, [this] { host_->cancel(); });
    connect(setupDialog_, &QDialog::finished, this, [this, dialog = setupDialog_.data()] {
        if (dialog->editedSomething())
            askPreview([host = host_, session = editSession_] { host->runEditClose(session); });
    });
    connect(setupDialog_, &SetupDialog::externalRequested, this, [this](const QStringList &files) {
        externalAsked_ = count(files);
        ask([host = host_, files] { host->runExternalSubtitles(files); });
    });
    connect(setupDialog_, &SetupDialog::saveRequested, this, [this] {
        setupDialog_->setBusy(true);
        ask([host = host_, job = setupDialog_->job(), setup = setupDialog_->setup()] {
            host->runSetupSave(job, setup);
        });
    });
    setupDialog_->open();
}

void MainWindow::setupSaved(vsg::Status) {
    // saved, or not (a set-up with no track is none: the log says so): either way the window is done, as in the Python
    // app
    if (setupDialog_) setupDialog_->accept();
}

void MainWindow::setConfigured(const std::string &jobId, bool configured, const std::vector<std::string> &issues) {
    for (QueueEntry &entry : queue_)
        for (QueueJob &job : entry.jobs) {
            if (vsg::setup::job_id(job.job) != jobId) continue;
            job.configured = configured;
            job.issues.clear();
            for (const std::string &issue : issues) job.issues << text(issue);
            // a job that has run shows how that went; its details say whether it is set up
            if (job.result.isEmpty() && !running_)
                job.status = !configured            ? tr("Needs Configuration")
                             : job.issues.isEmpty() ? tr("Configured")
                                                    : tr("Configured ⚠️");
        }
}

void MainWindow::layoutArrived(const vsg::EventLayout &layout) {
    if (layout.what == "shown") {
        if (!copying_) return;
        copied_ = layout.layout;
        copiedFrom_ = QFileInfo(text(layout.job.sources.front().path)).fileName();
        appendLine(tr("[Queue] Copied layout from %1.").arg(copiedFrom_), vsg::LogLevel::Info);
        return;
    }
    if (layout.what == "pasted") ++pasted_;
    QList<Place> selected;
    const QList<QTreeWidgetItem *> items = tree_->selectedItems();
    for (const QTreeWidgetItem *item : items) selected.append(placeOf(item));
    setConfigured(layout.layout.job_id, true, layout.issues);
    fillTree(selected);
}

void MainWindow::statesArrived(const vsg::EventLayoutStates &states) {
    QList<Place> selected;
    const QList<QTreeWidgetItem *> items = tree_->selectedItems();
    for (const QTreeWidgetItem *item : items) selected.append(placeOf(item));
    int configured = 0;
    for (const vsg::EventLayoutStates::One &one : states.jobs) {
        setConfigured(one.job_id, one.configured, one.issues);
        configured += one.configured ? 1 : 0;
    }
    if (configured > 0)
        appendLine(tr("%1 of %2 job(s) have a saved layout").arg(configured).arg(states.jobs.size()),
                   vsg::LogLevel::Info);
    fillTree(selected);
}

std::optional<std::pair<int, std::vector<size_t>>> MainWindow::pasteTargets() const {
    if (!copied_) return std::nullopt;
    // the selected rows must be of one batch: the one the layout was copied in
    int entry = -1;
    bool whole = false;
    std::set<int> jobs;
    const QList<QTreeWidgetItem *> selected = tree_->selectedItems();
    for (const QTreeWidgetItem *item : selected) {
        const Place place = placeOf(item);
        if (place.entry < 0 || (entry >= 0 && place.entry != entry)) return std::nullopt;
        entry = place.entry;
        if (place.job < 0)
            whole = true; // the batch's own row: every job of it
        else
            jobs.insert(place.job);
    }
    if (entry < 0 || !queue_[entry].batch) return std::nullopt;
    bool copiedHere = false;
    for (const QueueJob &job : queue_[entry].jobs)
        copiedHere = copiedHere || vsg::setup::job_id(job.job) == copied_->job_id;
    if (!copiedHere) return std::nullopt;
    std::vector<size_t> onto;
    for (int j = 0; j < count(queue_[entry].jobs); ++j)
        if (whole || jobs.contains(j)) onto.push_back(static_cast<size_t>(j));
    return std::pair{entry, onto};
}

void MainWindow::copyLayout() {
    const QList<QTreeWidgetItem *> selected = tree_->selectedItems();
    if (selected.size() != 1 || running_ || !ready_ || copying_) return;
    const Place place = placeOf(selected.first());
    if (place.entry < 0 || place.job < 0 || !queue_[place.entry].batch ||
        !queue_[place.entry].jobs[place.job].configured)
        return;
    copying_ = true;
    copied_.reset();
    ask([host = host_, job = queue_[place.entry].jobs[place.job].job] { host->runLayout(job); });
}

void MainWindow::layoutCopied(vsg::Status status) {
    if (!std::exchange(copying_, false)) return;
    if (status != vsg::Status::Ok || !copied_) {
        copied_.reset();
        statusBar()->showMessage(tr("Copy failed: the layout file could not be read (see the log)."), 8000);
    } else {
        statusBar()->showMessage(tr("Layout of %1 copied: select jobs of its batch and paste.").arg(copiedFrom_), 8000);
    }
    updateControls();
}

void MainWindow::pasteLayout() {
    const auto targets = pasteTargets();
    if (!targets || running_ || !ready_) return;
    vsg::Engine::QueueEntry entry;
    entry.batch = true;
    for (const QueueJob &job : std::as_const(queue_[targets->first].jobs)) entry.jobs.push_back(job.job);
    pasted_ = 0;
    ask([host = host_, copied = *copied_, entry, onto = targets->second] {
        host->runLayoutPaste(copied, entry, onto);
    });
}

void MainWindow::layoutPasted(vsg::Status status, const QString &error) {
    statusBar()->showMessage(status == vsg::Status::Ok
                                 ? tr("Layout of %1 pasted onto %2 job(s).").arg(copiedFrom_).arg(pasted_)
                             : error.isEmpty() ? tr("The layout was not pasted: see the log.")
                                               : error,
                             10000);
}

void MainWindow::tracksArrived(const vsg::EventTrackList &list) {
    if (trackRequests_.isEmpty()) return;
    const QByteArray path = trackRequests_.takeFirst();
    QStringList lines;
    for (const vsg::media::ListedTrack &track : list.tracks)
        lines.append(
            QStringLiteral("  #%1  %2  %3").arg(track.id).arg(text(track.type), -9).arg(text(track.description)));
    tracks_.insert(path, lines);
    updateDetails();
}

// ----------------------------------------------------------------- queue

void MainWindow::openAddDialog(const QStringList &paths) {
    if (addDialog_) return;
    addDialog_ = new AddJobDialog(this);
    addDialog_->setAttribute(Qt::WA_DeleteOnClose);
    if (!paths.isEmpty()) addDialog_->setPaths(paths);
    connect(addDialog_, &AddJobDialog::findRequested, this, [this](const QStringList &fields) {
        if (!ready_) {
            addDialog_->showProblem(tr("The engine is not up yet."));
            return;
        }
        addDialog_->setBusy(true);
        ask([host = host_, fields] { host->runJobs(fields); });
    });
    addDialog_->open();
}

void MainWindow::addToQueue(const vsg::EventJobs &found) {
    QueueEntry entry;
    entry.batch = found.batch;
    entry.folder = text(found.folder);
    for (const vsg::jobs::Job &job : found.jobs) {
        QueueJob added;
        added.job = job;
        added.status = tr("Needs Configuration");
        entry.jobs.append(std::move(added));
    }
    queue_.append(std::move(entry));
    const int at = count(queue_) - 1;
    fillTree({found.batch ? Place{at, -1, -1} : Place{at, 0, -1}});
    // a job that was set up before (in this queue, or from the command line) still has its layout
    ask([host = host_, jobs = found.jobs] { host->runLayoutStates(jobs); });
}

void MainWindow::removeSelected() {
    // a batch's own row takes the whole batch; a source's row stands for its job
    std::set<int> whole;
    std::set<std::pair<int, int>> jobs;
    const QList<QTreeWidgetItem *> selected = tree_->selectedItems();
    for (const QTreeWidgetItem *item : selected) {
        const Place place = placeOf(item);
        if (place.entry < 0) continue;
        if (place.job < 0) {
            whole.insert(place.entry);
        } else {
            jobs.insert({place.entry, place.job});
        }
    }
    std::vector<vsg::jobs::Job> removed; // their layouts go with them, as in the Python app's queue
    for (int e = count(queue_) - 1; e >= 0; --e) {
        if (whole.contains(e)) {
            for (const QueueJob &job : std::as_const(queue_[e].jobs)) removed.push_back(job.job);
            queue_.removeAt(e);
            continue;
        }
        for (int j = count(queue_[e].jobs) - 1; j >= 0; --j)
            if (jobs.contains({e, j})) {
                removed.push_back(queue_[e].jobs[j].job);
                queue_[e].jobs.removeAt(j);
            }
        if (queue_[e].jobs.isEmpty()) queue_.removeAt(e);
    }
    fillTree({});
    if (!removed.empty() && ready_) ask([host = host_, removed] { host->runLayoutRemove(removed); });
}

void MainWindow::clearQueue() {
    const bool any = !queue_.isEmpty();
    queue_.clear();
    copied_.reset();
    fillTree({});
    // the layouts are the queue's: with no queue there is none
    if (any && ready_) ask([host = host_] { host->runLayoutClear(); });
}

void MainWindow::moveSelected(int by) {
    const QList<QTreeWidgetItem *> selected = tree_->selectedItems();
    if (selected.size() != 1) return;
    Place place = placeOf(selected.first());
    if (place.entry < 0) return;
    place.source = -1;
    if (place.job < 0 || !queue_[place.entry].batch) {
        // a row at the top: a job added alone, or a batch as a whole
        const int to = place.entry + by;
        if (to < 0 || to >= count(queue_)) return;
        queue_.swapItemsAt(place.entry, to);
        place.entry = to;
    } else {
        // a job of a batch moves inside its batch
        QList<QueueJob> &jobs = queue_[place.entry].jobs;
        const int to = place.job + by;
        if (to < 0 || to >= count(jobs)) return;
        jobs.swapItemsAt(place.job, to);
        place.job = to;
    }
    fillTree({place});
}

MainWindow::Place MainWindow::placeOf(const QTreeWidgetItem *item) const {
    if (!item) return {};
    return {item->data(0, kEntryRole).toInt(), item->data(0, kJobRole).toInt(), item->data(0, kSourceRole).toInt()};
}

QTreeWidgetItem *MainWindow::itemAt(Place place) const {
    for (QTreeWidgetItemIterator it(tree_); *it; ++it)
        if (placeOf(*it) == place) return *it;
    return nullptr;
}

void MainWindow::fillTree(const QList<Place> &select) {
    filling_ = true;
    tree_->clear();
    auto mark = [](QTreeWidgetItem *item, Place place) {
        item->setData(0, kEntryRole, place.entry);
        item->setData(0, kJobRole, place.job);
        item->setData(0, kSourceRole, place.source);
    };
    for (int e = 0; e < count(queue_); ++e) {
        const QueueEntry &entry = queue_[e];
        QTreeWidgetItem *batch = nullptr;
        if (entry.batch) {
            batch = new QTreeWidgetItem(tree_);
            batch->setText(C_JOB, tr("%1  (batch)").arg(nameOf(entry.folder)));
            batch->setText(C_STATUS, batchStatus(entry));
            batch->setText(C_SOURCES, entry.folder);
            batch->setToolTip(C_SOURCES, entry.folder);
            QFont bold = batch->font(C_JOB);
            bold.setBold(true);
            batch->setFont(C_JOB, bold);
            mark(batch, {e, -1, -1});
        }
        for (int j = 0; j < count(entry.jobs); ++j) {
            const QueueJob &job = entry.jobs[j];
            auto *row = batch ? new QTreeWidgetItem(batch) : new QTreeWidgetItem(tree_);
            QStringList names, paths;
            for (const vsg::jobs::Source &source : job.job.sources) {
                names.append(text(source.name));
                paths.append(QStringLiteral("%1: %2").arg(text(source.name), text(source.path)));
            }
            row->setText(C_JOB, job.job.sources.empty() ? QString() : nameOf(text(job.job.sources.front().path)));
            row->setText(C_DELAYS, job.delays);
            paintJob(row, job);
            row->setText(C_SOURCES, names.join(QStringLiteral(" + ")));
            row->setToolTip(C_JOB, paths.join(QLatin1Char('\n')));
            row->setToolTip(C_SOURCES, paths.join(QLatin1Char('\n')));
            mark(row, {e, j, -1});
            for (int s = 0; s < count(job.job.sources); ++s) {
                auto *source = new QTreeWidgetItem(row);
                source->setText(C_JOB, text(job.job.sources[static_cast<size_t>(s)].name));
                source->setText(C_SOURCES, text(job.job.sources[static_cast<size_t>(s)].path));
                source->setToolTip(C_SOURCES, text(job.job.sources[static_cast<size_t>(s)].path));
                mark(source, {e, j, s});
            }
            row->setExpanded(job.open);
        }
        if (batch) batch->setExpanded(entry.open);
    }
    bool first = true;
    for (const Place &place : select) {
        QTreeWidgetItem *item = itemAt(place);
        if (!item) continue;
        if (first) tree_->setCurrentItem(item, 0, QItemSelectionModel::NoUpdate);
        first = false;
        item->setSelected(true);
    }
    filling_ = false;
    updateQueueLabel();
    updateControls();
    updateDetails();
}

void MainWindow::contextMenu(const QPoint &pos) {
    if (!tree_->itemAt(pos)) return;
    QMenu menu(this);
    menu.addAction(configure_);
    menu.addAction(remove_);
    menu.addSeparator();
    menu.addAction(copyLayout_);
    menu.addAction(pasteLayout_);
    menu.setToolTipsVisible(true);
    menu.exec(tree_->viewport()->mapToGlobal(pos));
}

void MainWindow::updateControls() {
    const QList<QTreeWidgetItem *> selected = tree_->selectedItems();
    const bool any = !selected.isEmpty();
    bool up = false, down = false;
    if (selected.size() == 1) {
        const Place place = placeOf(selected.first());
        if (place.entry >= 0) {
            const bool top = place.job < 0 || !queue_[place.entry].batch;
            const int at = top ? place.entry : place.job;
            const int size = top ? count(queue_) : count(queue_[place.entry].jobs);
            up = at > 0;
            down = at + 1 < size;
        }
    }
    // while the queue is worked through it stays as it is: only Stop is left
    const bool free = !running_;
    removeButton_->setEnabled(free && any);
    remove_->setEnabled(free && any);
    clearButton_->setEnabled(free && !queue_.isEmpty());
    clear_->setEnabled(free && !queue_.isEmpty());
    upButton_->setEnabled(free && up);
    up_->setEnabled(free && up);
    downButton_->setEnabled(free && down);
    down_->setEnabled(free && down);
    addButton_->setEnabled(free);
    add_->setEnabled(free);
    settingsButton_->setEnabled(free);
    settings_->setEnabled(free);
    configure_->setEnabled(free && ready_ && selected.size() == 1 && placeOf(selected.first()).job >= 0);
    // a layout is copied from one configured job of a batch, and pasted onto jobs of that batch
    const Place one = selected.size() == 1 ? placeOf(selected.first()) : Place{};
    const bool aJob = one.entry >= 0 && one.job >= 0;
    const bool inBatch = aJob && queue_[one.entry].batch;
    copyLayout_->setEnabled(free && ready_ && inBatch && queue_[one.entry].jobs[one.job].configured);
    copyLayout_->setToolTip(
        aJob && !inBatch ? tr("A layout is copied between the jobs of a batch (jobs added together from folders).")
        : inBatch && !queue_[one.entry].jobs[one.job].configured ? tr("This job has no layout yet: set it up first.")
                                                                 : QString());
    pasteLayout_->setEnabled(free && ready_ && pasteTargets().has_value());
    pasteLayout_->setToolTip(
        !copied_          ? tr("No layout was copied yet.")
        : !pasteTargets() ? tr("The copied layout (of %1) is pasted onto jobs of its own batch.").arg(copiedFrom_)
                          : tr("Paste the layout of %1 onto the selected job(s).").arg(copiedFrom_));
    analyzeButton_->setEnabled(free && ready_ && !queue_.isEmpty());
    runButton_->setEnabled(free && ready_ && !queue_.isEmpty());
    stopButton_->setEnabled(running_ && !stopping_);
}

void MainWindow::updateQueueLabel() {
    int jobs = 0, batches = 0;
    for (const QueueEntry &entry : std::as_const(queue_)) {
        jobs += count(entry.jobs);
        batches += entry.batch ? 1 : 0;
    }
    if (jobs == 0) {
        queueLabel_->setText(tr("Queue: empty. Add a job, or drop a file or a folder on the window."));
    } else if (batches == 0) {
        queueLabel_->setText(tr("Queue: %1 job(s)").arg(jobs));
    } else {
        queueLabel_->setText(tr("Queue: %1 job(s), %2 batch(es)").arg(jobs).arg(batches));
    }
}

void MainWindow::updateDetails() {
    const QList<QTreeWidgetItem *> selected = tree_->selectedItems();
    QTreeWidgetItem *item = tree_->currentItem();
    if (!item || !item->isSelected()) item = selected.isEmpty() ? nullptr : selected.first();
    const Place place = placeOf(item);
    if (place.entry < 0) {
        details_->setPlainText(queue_.isEmpty() ? QString()
                                                : tr("Select a batch, a job or a source to see what it is."));
        return;
    }
    const QueueEntry &entry = queue_[place.entry];
    QStringList lines;
    if (place.job < 0) {
        lines << tr("Batch: %1").arg(entry.folder) << tr("%1 job(s), run in this order:").arg(entry.jobs.size())
              << QString();
        for (const QueueJob &job : entry.jobs) {
            QStringList names;
            for (const vsg::jobs::Source &source : job.job.sources) names.append(text(source.name));
            lines << QStringLiteral("  %1   (%2)%3")
                         .arg(nameOf(text(job.job.sources.front().path)), names.join(QStringLiteral(" + ")),
                              job.result.isEmpty() ? QString() : QStringLiteral("   ") + job.status);
        }
    } else if (place.source < 0) {
        const QueueJob &job = entry.jobs[place.job];
        lines << tr("Job: %1").arg(nameOf(text(job.job.sources.front().path))) << tr("Status: %1").arg(job.status);
        if (!job.result.isEmpty())
            lines << tr("Set-up: %1")
                         .arg(!job.configured        ? tr("Needs Configuration")
                              : job.issues.isEmpty() ? tr("Configured")
                                                     : tr("Configured ⚠️"));
        if (!job.issues.isEmpty()) {
            lines << QString() << tr("The layout no longer fits the files:");
            for (const QString &issue : job.issues) lines << QStringLiteral("  ") + issue;
        }
        if (!job.output.isEmpty()) lines << tr("Output: %1").arg(job.output);
        if (!job.delays.isEmpty()) lines << tr("Delays: %1").arg(job.delays);
        if (!job.audit.isEmpty()) lines << tr("Final audit: %1").arg(job.audit);
        if (!job.madeFlac.isEmpty()) lines << tr("Made FLAC: %1").arg(job.madeFlac.join(QStringLiteral(", ")));
        if (!job.notes.isEmpty()) {
            lines << QString() << tr("To look at:");
            for (const QString &note : job.notes) lines << QStringLiteral("  ") + note;
        }
        if (!job.stability.isEmpty()) {
            lines << QString() << tr("How steady the delays were:");
            for (const QString &line : job.stability) lines << QStringLiteral("  ") + line;
        }
        if (!job.error.isEmpty()) lines << QString() << job.error;
        lines << QString();
        for (const vsg::jobs::Source &source : job.job.sources)
            lines << QStringLiteral("%1: %2").arg(text(source.name), text(source.path));
        if (!job.logFile.isEmpty())
            lines << QString() << tr("Folder: %1").arg(job.folder) << tr("Log: %1").arg(job.logFile);
        if (!job.debugFolder.isEmpty()) lines << tr("Debug folder: %1").arg(job.debugFolder);
    } else {
        const vsg::jobs::Source &source = entry.jobs[place.job].job.sources[static_cast<size_t>(place.source)];
        lines << text(source.name) << text(source.path) << QString();
        const QByteArray path = key(source.path);
        if (const auto known = tracks_.constFind(path); known != tracks_.constEnd()) {
            if (known->isEmpty()) {
                lines << tr("No tracks could be read from this file: see the log.");
            } else {
                lines << tr("%1 track(s):").arg(known->size()) << *known;
            }
        } else {
            lines << tr("Reading the tracks…");
            if (ready_ && !trackRequests_.contains(path)) {
                trackRequests_.append(path);
                ask([host = host_, file = source.path, role = source.name] { host->runTrackList(file, role); });
            }
        }
    }
    details_->setPlainText(lines.join(QLatin1Char('\n')));
}

void MainWindow::updateStatus() {
    statusBar()->showMessage(!ready_ ? tr("Starting…") : pending_ > 0 ? tr("Working…") : tr("Ready"));
}

void MainWindow::appendLine(const QString &line, vsg::LogLevel level) {
    QTextCharFormat format;
    switch (level) {
    case vsg::LogLevel::Error: format.setForeground(QColor(0xd0, 0x30, 0x30)); break;
    case vsg::LogLevel::Warning: format.setForeground(QColor(0xb0, 0x80, 0x00)); break;
    case vsg::LogLevel::Ok: format.setForeground(QColor(0x20, 0x90, 0x40)); break;
    case vsg::LogLevel::Detail: format.setForeground(palette().color(QPalette::Disabled, QPalette::Text)); break;
    case vsg::LogLevel::Info: break;
    }
    // added at the end without touching where the view or a selection is
    QScrollBar *bar = log_->verticalScrollBar();
    const int at = bar->value();
    QTextCursor cursor(log_->document());
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(line + QLatin1Char('\n'), format);
    bar->setValue(autoscroll_ ? bar->maximum() : at);
}

// ------------------------------------------------------- the tests' steps
//
// A test hands the window a list of steps (--test-script) that do what a
// user would: drop paths, fill the pop-up, press a button, select a row.
// Each step waits until the engine has ended what the one before set off.
// "state" writes what the window shows as JSON, "snapshot" as a picture.

void MainWindow::scheduleTest() {
    if (testScheduled_) return;
    testScheduled_ = true;
    QTimer::singleShot(0, this, &MainWindow::runTestStep);
}

void MainWindow::runTestStep() {
    testScheduled_ = false;
    if (pending_ > 0 || previewPending_ > 0) return; // the engine is at work: its result brings us back here
    if (StyleEditorDialog::current() && StyleEditorDialog::current()->busy()) {
        // the editor's video is playing, between two pictures: looked at again in a moment
        QTimer::singleShot(20, this, [this] { scheduleTest(); });
        return;
    }
    if (testAt_ >= testSteps_.size()) {
        QApplication::exit(0);
        return;
    }
    const QJsonObject step = testSteps_[testAt_++].toObject();
    if (!doTestStep(step)) {
        std::fprintf(stderr, "vsg-gui: step %lld cannot be done: %s\n", static_cast<long long>(testAt_),
                     QJsonDocument(step).toJson(QJsonDocument::Compact).constData());
        QApplication::exit(3);
        return;
    }
    scheduleTest();
}

bool MainWindow::doTestStep(const QJsonObject &step) {
    const QString what = step.value(QStringLiteral("do")).toString();
    auto strings = [&](const char *name) {
        QStringList out;
        const QJsonArray values = step.value(QLatin1String(name)).toArray();
        for (const QJsonValue &value : values) out.append(value.toString());
        return out;
    };
    // a row: [entry], [entry, job] or [entry, job, source]; [entry] is the row at the top
    auto rows = [&]() -> std::optional<QList<QTreeWidgetItem *>> {
        QList<QTreeWidgetItem *> out;
        const QJsonArray values = step.value(QLatin1String("rows")).toArray();
        for (const QJsonValue &value : values) {
            const QJsonArray at = value.toArray();
            Place place{at.at(0).toInt(-1), at.size() > 1 ? at.at(1).toInt(-1) : -1,
                        at.size() > 2 ? at.at(2).toInt(-1) : -1};
            if (place.entry < 0 || place.entry >= count(queue_)) return std::nullopt;
            if (place.job < 0 && !queue_[place.entry].batch) place.job = 0;
            QTreeWidgetItem *item = itemAt(place);
            if (!item) return std::nullopt;
            out.append(item);
        }
        return out;
    };

    if (what == QLatin1String("drop")) {
        openAddDialog(strings("paths"));
        return addDialog_ != nullptr;
    }
    if (what == QLatin1String("fields")) {
        if (!addDialog_) return false;
        addDialog_->setPaths(strings("paths"));
        return true;
    }
    if (what == QLatin1String("find")) {
        if (!addDialog_) return false;
        addDialog_->find();
        return true;
    }
    if (what == QLatin1String("cancel")) {
        if (!addDialog_) return false;
        addDialog_->reject();
        return true;
    }
    if (what == QLatin1String("ocr-answers")) {
        // the OCR model's saved answers, for the style editor's OCR run of the rows opened from now on
        ocrAnswers_ = step.value(QStringLiteral("file")).toString().toStdString();
        return true;
    }
    if (what.startsWith(QLatin1String("favorites-")))
        return FavoriteColorsDialog::current() && FavoriteColorsDialog::current()->testStep(step);
    if (what.startsWith(QLatin1String("names-")))
        return TrackNamesDialog::current() && TrackNamesDialog::current()->testStep(step);
    if (what == QLatin1String("model-list")) {
        // a model list of the test's own, for the models window's questions from now on
        modelListFile_ = step.value(QStringLiteral("file")).toString();
        return true;
    }
    if (what.startsWith(QLatin1String("fonts-")))
        return FontsDialog::current() && FontsDialog::current()->testStep(step);
    if (what.startsWith(QLatin1String("models-")))
        return ModelsDialog::current() && ModelsDialog::current()->testStep(step);
    if (what.startsWith(QLatin1String("dict-")))
        return OcrDictionaryDialog::current() && OcrDictionaryDialog::current()->testStep(step);
    if (what.startsWith(QLatin1String("track-")))
        return TrackSettingsDialog::current() && TrackSettingsDialog::current()->testStep(step);
    if (what.startsWith(QLatin1String("source-")))
        return SourceSettingsDialog::current() && SourceSettingsDialog::current()->testStep(step);
    if (what.startsWith(QLatin1String("setup-"))) return setupDialog_ && setupDialog_->testStep(step);
    if (what.startsWith(QLatin1String("editor-")))
        return StyleEditorDialog::current() && StyleEditorDialog::current()->testStep(step);
    if (what == QLatin1String("set-value")) {
        return settingsDialog_ && settingsDialog_->setValue(step.value(QStringLiteral("name")).toString(),
                                                            step.value(QStringLiteral("value")).toString());
    }
    if (what == QLatin1String("settings-tab")) {
        return settingsDialog_ && settingsDialog_->showTab(step.value(QStringLiteral("title")).toString());
    }
    if (what == QLatin1String("save-settings")) {
        if (!settingsDialog_) return false;
        settingsDialog_->save();
        return true;
    }
    if (what == QLatin1String("close-settings")) {
        if (!settingsDialog_) return false;
        settingsDialog_->reject();
        return true;
    }
    if (what == QLatin1String("menu")) {
        // an entry of the menus, by its text without the shortcut mark
        const QString wanted = step.value(QStringLiteral("text")).toString();
        const QList<QAction *> actions = findChildren<QAction *>();
        for (QAction *action : actions) {
            if (QString(action->text()).remove(QLatin1Char('&')) != wanted) continue;
            action->trigger(); // does nothing while the entry is off, as for a user
            return true;
        }
        return false;
    }
    if (what == QLatin1String("close-at")) {
        // the window closed by the user as that job of the next run begins (counted from 1)
        closeAtJob_ = step.value(QStringLiteral("job")).toInt();
        return true;
    }
    if (what == QLatin1String("stop-at")) {
        // Stop pressed as that job of the next run begins (counted from 1)
        stopAtJob_ = step.value(QStringLiteral("job")).toInt();
        return true;
    }
    if (what == QLatin1String("press")) {
        auto *pressed = findChild<QPushButton *>(step.value(QStringLiteral("button")).toString());
        if (!pressed) return false;
        pressed->click(); // does nothing while the button is off, as for a user
        return true;
    }
    if (what == QLatin1String("select")) {
        const auto items = rows();
        if (!items) return false;
        tree_->clearSelection();
        for (QTreeWidgetItem *item : *items) {
            if (item == items->first()) tree_->setCurrentItem(item, 0, QItemSelectionModel::NoUpdate);
            item->setSelected(true);
        }
        return true;
    }
    if (what == QLatin1String("expand") || what == QLatin1String("collapse")) {
        const auto items = rows();
        if (!items) return false;
        for (QTreeWidgetItem *item : *items) item->setExpanded(what == QLatin1String("expand"));
        return true;
    }
    if (what == QLatin1String("double-click")) {
        const auto items = rows();
        if (!items || items->isEmpty()) return false;
        Q_EMIT tree_->itemDoubleClicked(items->first(), 0);
        return true;
    }
    if (what == QLatin1String("stderr")) {
        // as a library would: straight to the terminal's error stream
        std::fputs(qPrintable(step.value(QStringLiteral("text")).toString() + QLatin1Char('\n')), stderr);
        std::fflush(stderr);
        // the line comes back through the log: give it the time to
        QTimer::singleShot(300, this, &MainWindow::runTestStep);
        testScheduled_ = true;
        return true;
    }
    if (what == QLatin1String("crash")) {
        // a library's last words, and the program dies before anything could read them
        std::fputs(qPrintable(step.value(QStringLiteral("text")).toString() + QLatin1Char('\n')), stderr);
        std::fflush(stderr);
        std::raise(SIGSEGV);
        return true;
    }
    if (what == QLatin1String("qt-warning")) {
        qWarning("%s", qPrintable(step.value(QStringLiteral("text")).toString()));
        return true;
    }
    if (what == QLatin1String("close")) {
        close(); // as the user closes the window: the program ends
        return true;
    }
    if (what == QLatin1String("resize")) {
        resize(step.value(QStringLiteral("width")).toInt(1300), step.value(QStringLiteral("height")).toInt(850));
        return true;
    }
    if (what == QLatin1String("snapshot")) {
        QApplication::processEvents();
        const QString of = step.value(QStringLiteral("of")).toString();
        QWidget *shown = of == QLatin1String("dialog")         ? static_cast<QWidget *>(addDialog_.data())
                         : of == QLatin1String("settings")     ? static_cast<QWidget *>(settingsDialog_.data())
                         : of == QLatin1String("setup")        ? static_cast<QWidget *>(setupDialog_.data())
                         : of == QLatin1String("track")        ? static_cast<QWidget *>(TrackSettingsDialog::current())
                         : of == QLatin1String("source")       ? static_cast<QWidget *>(SourceSettingsDialog::current())
                         : of == QLatin1String("names")        ? static_cast<QWidget *>(TrackNamesDialog::current())
                         : of == QLatin1String("dictionaries") ? static_cast<QWidget *>(OcrDictionaryDialog::current())
                         : of == QLatin1String("models")       ? static_cast<QWidget *>(ModelsDialog::current())
                         : of == QLatin1String("fonts")        ? static_cast<QWidget *>(FontsDialog::current())
                         : of == QLatin1String("editor")       ? static_cast<QWidget *>(StyleEditorDialog::current())
                         : of == QLatin1String("favorites")    ? static_cast<QWidget *>(FavoriteColorsDialog::current())
                                                               : this;
        return shown && shown->grab().save(step.value(QStringLiteral("file")).toString());
    }
    if (what == QLatin1String("state")) {
        QApplication::processEvents();
        QFile out(step.value(QStringLiteral("file")).toString());
        return out.open(QIODevice::WriteOnly) && out.write(QJsonDocument(state()).toJson()) > 0;
    }
    return false;
}

QJsonObject MainWindow::state() const {
    auto row = [](const QTreeWidgetItem *item, const auto &self) -> QJsonObject {
        QJsonArray cells, children;
        for (int c = 0; c < C_COUNT; ++c) cells.append(item->text(c));
        for (int i = 0; i < item->childCount(); ++i) children.append(self(item->child(i), self));
        return {{QStringLiteral("cells"), cells},
                {QStringLiteral("tip"), item->toolTip(C_STATUS)},
                {QStringLiteral("open"), item->isExpanded()},
                {QStringLiteral("selected"), item->isSelected()},
                {QStringLiteral("children"), children}};
    };
    QJsonArray tree;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) tree.append(row(tree_->topLevelItem(i), row));

    QJsonObject buttons;
    const QList<QPushButton *> all = centralWidget()->findChildren<QPushButton *>();
    for (const QPushButton *b : all)
        if (!b->objectName().isEmpty()) buttons.insert(b->objectName(), b->isEnabled());

    QJsonValue dialog = QJsonValue::Null;
    if (addDialog_) {
        dialog = QJsonObject{{QStringLiteral("fields"), QJsonArray::fromStringList(addDialog_->fields())},
                             {QStringLiteral("problem"), addDialog_->problem()},
                             {QStringLiteral("busy"), addDialog_->busy()}};
    }
    return {{QStringLiteral("title"), windowTitle()},
            {QStringLiteral("queue_label"), queueLabel_->text()},
            {QStringLiteral("tree"), tree},
            {QStringLiteral("details"), details_->toPlainText()},
            {QStringLiteral("buttons"), buttons},
            {QStringLiteral("dialog"), dialog},
            {QStringLiteral("settings"),
             settingsDialog_ ? QJsonValue(settingsDialog_->state()) : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("setup"), setupDialog_ ? QJsonValue(setupDialog_->state()) : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("track_settings"), TrackSettingsDialog::current()
                                                   ? QJsonValue(TrackSettingsDialog::current()->state())
                                                   : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("source_settings"), SourceSettingsDialog::current()
                                                    ? QJsonValue(SourceSettingsDialog::current()->state())
                                                    : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("track_names"), TrackNamesDialog::current()
                                                ? QJsonValue(TrackNamesDialog::current()->state())
                                                : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("fonts"),
             FontsDialog::current() ? QJsonValue(FontsDialog::current()->state()) : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("models"),
             ModelsDialog::current() ? QJsonValue(ModelsDialog::current()->state()) : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("ocr_dictionaries"), OcrDictionaryDialog::current()
                                                     ? QJsonValue(OcrDictionaryDialog::current()->state())
                                                     : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("favorite_colors"), FavoriteColorsDialog::current()
                                                    ? QJsonValue(FavoriteColorsDialog::current()->state())
                                                    : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("style_editor"), StyleEditorDialog::current()
                                                 ? QJsonValue(StyleEditorDialog::current()->state())
                                                 : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("actions"), QJsonObject{{QStringLiteral("configure"), configure_->isEnabled()},
                                                    {QStringLiteral("copy_layout"), copyLayout_->isEnabled()},
                                                    {QStringLiteral("paste_layout"), pasteLayout_->isEnabled()}}},
            {QStringLiteral("copied"), copied_ ? QJsonValue(copiedFrom_) : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("status"), statusBar()->currentMessage()},
            {QStringLiteral("log"), log_->toPlainText()},
            {QStringLiteral("log_at_end"), log_->verticalScrollBar()->value() == log_->verticalScrollBar()->maximum()},
            {QStringLiteral("log_can_scroll"), log_->verticalScrollBar()->maximum() > 0}};
}
