#include "MainWindow.h"

#include <utility>

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QFileDialog>
#include <QFontDatabase>
#include <QPlainTextEdit>
#include <QStatusBar>
#include <QTextCharFormat>
#include <QToolBar>

#include "engine/text.h"

MainWindow::MainWindow(vsg::EngineOptions options, bool smokeTest) : smokeTest_(smokeTest) {
    setWindowTitle(QStringLiteral("Video Sync"));

    log_ = new QPlainTextEdit(this);
    log_->setReadOnly(true);
    log_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    log_->setMaximumBlockCount(20000);
    setCentralWidget(log_);

    host_ = new EngineHost(std::move(options));
    host_->moveToThread(&engineThread_);
    connect(&engineThread_, &QThread::finished, host_, &QObject::deleteLater);
    connect(&engineThread_, &QThread::started, host_, &EngineHost::start);
    connect(host_, &EngineHost::eventReady, this, &MainWindow::onEvent);
    connect(host_, &EngineHost::ready, this, &MainWindow::onReady);
    connect(host_, &EngineHost::failedToStart, this, [this] {
        statusBar()->showMessage(tr("The engine could not start: see the log above."));
        if (smokeTest_) QApplication::exit(1);
    });

    QToolBar *bar = addToolBar(tr("Commands"));
    bar->setMovable(false);
    auto command = [&](const QString &title, auto slot) {
        QAction *action = bar->addAction(title);
        action->setEnabled(false);
        commands_.append(action);
        connect(action, &QAction::triggered, this, [this, title, slot] {
            setRunning(true, title);
            QMetaObject::invokeMethod(host_, slot, Qt::QueuedConnection);
        });
    };
    command(tr("Settings"), &EngineHost::runSettings);
    command(tr("Tools"), &EngineHost::runTools);
    command(tr("GPU info"), &EngineHost::runGpuInfo);

    QAction *probe = bar->addAction(tr("Probe file..."));
    probe->setEnabled(false);
    commands_.append(probe);
    connect(probe, &QAction::triggered, this, [this] {
        QString path = QFileDialog::getOpenFileName(this, tr("Media file"));
        if (path.isEmpty()) return;
        setRunning(true, tr("Probe"));
        QMetaObject::invokeMethod(host_, [this, path] { host_->runProbe(path); }, Qt::QueuedConnection);
    });

    QAction *muxOptions = bar->addAction(tr("Mux options..."));
    muxOptions->setEnabled(false);
    commands_.append(muxOptions);
    connect(muxOptions, &QAction::triggered, this, [this] {
        QString path = QFileDialog::getOpenFileName(this, tr("Merge plan"), QString(), tr("Merge plan (*.json)"));
        if (path.isEmpty()) return;
        setRunning(true, tr("Mux options"));
        QMetaObject::invokeMethod(host_, [this, path] { host_->runMuxOptions(path); }, Qt::QueuedConnection);
    });

    bar->addSeparator();
    cancel_ = bar->addAction(tr("Cancel"));
    cancel_->setEnabled(false);
    connect(cancel_, &QAction::triggered, this, [this] { host_->cancel(); });

    resize(1100, 700);
    statusBar()->showMessage(tr("Starting..."));
    engineThread_.start();
}

MainWindow::~MainWindow() {
    host_->cancel();
    engineThread_.quit();
    engineThread_.wait();
}

void MainWindow::closeEvent(QCloseEvent *event) {
    // The window's size is a kept setting: stored through the engine, in its thread.
    if (!commands_.isEmpty() && commands_.first()->isEnabled()) {
        const QSize size = this->size();
        QMetaObject::invokeMethod(
            host_,
            [host = host_, size] {
                host->storeSetting(QStringLiteral("gui.window_width"), QString::number(size.width()));
                host->storeSetting(QStringLiteral("gui.window_height"), QString::number(size.height()));
            },
            Qt::BlockingQueuedConnection);
    }
    event->accept();
}

void MainWindow::onReady(int width, int height) {
    resize(width, height);
    setRunning(false, QString());
    statusBar()->showMessage(tr("Ready"));
    if (smokeTest_) {
        setRunning(true, tr("Settings"));
        QMetaObject::invokeMethod(host_, &EngineHost::runSettings, Qt::QueuedConnection);
    }
}

void MainWindow::setRunning(bool running, const QString &what) {
    running_ = running;
    for (QAction *action : std::as_const(commands_)) action->setEnabled(!running);
    cancel_->setEnabled(running);
    if (running) statusBar()->showMessage(tr("Running: %1").arg(what));
}

void MainWindow::appendLine(const QString &text, vsg::LogLevel level) {
    QTextCharFormat format;
    switch (level) {
    case vsg::LogLevel::Error: format.setForeground(QColor(0xd0, 0x30, 0x30)); break;
    case vsg::LogLevel::Warning: format.setForeground(QColor(0xb0, 0x80, 0x00)); break;
    case vsg::LogLevel::Ok: format.setForeground(QColor(0x20, 0x90, 0x40)); break;
    case vsg::LogLevel::Detail: format.setForeground(palette().color(QPalette::Disabled, QPalette::Text)); break;
    case vsg::LogLevel::Info: break;
    }
    QTextCursor cursor = log_->textCursor();
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(text + QLatin1Char('\n'), format);
    log_->setTextCursor(cursor);
    log_->ensureCursorVisible();
}

void MainWindow::onEvent(const vsg::Event &event) {
    // The same wording the command line prints (engine/text.h).
    const std::string text = vsg::event_text(event);
    vsg::LogLevel level = vsg::LogLevel::Info;
    if (const auto *log = std::get_if<vsg::EventLog>(&event)) level = log->line.level;

    if (const auto *progress = std::get_if<vsg::EventProgress>(&event)) {
        statusBar()->showMessage(
            tr("Running: %1 (%2%)").arg(QString::fromStdString(progress->task)).arg(int(progress->done * 100)));
        return;
    }
    if (const auto *result = std::get_if<vsg::EventResult>(&event)) {
        if (result->status != vsg::Status::Ok) level = vsg::LogLevel::Error;
        if (!text.empty()) appendLine(QString::fromStdString(text), level);
        setRunning(false, QString());
        statusBar()->showMessage(tr("%1: %2")
                                     .arg(QString::fromStdString(result->command))
                                     .arg(QString::fromUtf8(vsg::status_name(result->status))));
        if (smokeTest_) QApplication::exit(result->status == vsg::Status::Ok ? 0 : 1);
        return;
    }
    if (!text.empty()) appendLine(QString::fromStdString(text), level);
}
