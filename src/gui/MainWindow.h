// The main window. For now it is the engine's commands as buttons and a log
// view of the events they produce: enough to show the GUI drives the engine
// directly, the way the command line does. The real dialogs are added with
// the modules they drive.

#ifndef VSG_GUI_MAINWINDOW_H
#define VSG_GUI_MAINWINDOW_H

#include <QMainWindow>
#include <QThread>

#include "EngineHost.h"

class QAction;
class QCloseEvent;
class QPlainTextEdit;

class MainWindow : public QMainWindow {
    Q_OBJECT

  public:
    // smokeTest: run one command through the engine and quit with its result
    // (0 ok, 1 not), for the tests.
    MainWindow(vsg::EngineOptions options, bool smokeTest);
    ~MainWindow() override;

  protected:
    void closeEvent(QCloseEvent *event) override;

  private Q_SLOTS:
    void onEvent(const vsg::Event &event);
    void onReady(int width, int height);

  private:
    QThread engineThread_;
    EngineHost *host_ = nullptr; // lives in engineThread_
    QPlainTextEdit *log_ = nullptr;
    QAction *cancel_ = nullptr;
    QList<QAction *> commands_;
    bool smokeTest_ = false;
    bool running_ = false;

    void setRunning(bool running, const QString &what);
    void appendLine(const QString &text, vsg::LogLevel level);
};

#endif
