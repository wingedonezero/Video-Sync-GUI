// vsg-gui: the GUI. A front end of the engine, like the command line: it
// takes the same --config and --set, and what it shows are the engine's
// events. Files or folders named after the options are sources: the add
// pop-up opens with them.

#include <cstdio>
#include <string>
#include <string_view>
#include <utility>

#include <QApplication>

#include "MainWindow.h"
#include "base/log.h"

#if defined(__SANITIZE_ADDRESS__)
// Qt and the font libraries under it keep allocations until the process
// ends; the leak report at exit would be theirs, not ours. Every other check
// of the sanitizer stays on.
extern "C" const char *__asan_default_options() {
    return "detect_leaks=0";
}
#endif

namespace {

// What Qt itself has to say (a warning from a widget, a plugin that will not
// load) goes where every other line goes: the app log, and the window's log.
// Without this it is only on the terminal the program was started from.
void qtMessage(QtMsgType type, const QMessageLogContext &context, const QString &message) {
    vsg::LogLevel level = vsg::LogLevel::Info;
    switch (type) {
    case QtDebugMsg: level = vsg::LogLevel::Detail; break;
    case QtInfoMsg: level = vsg::LogLevel::Info; break;
    case QtWarningMsg: level = vsg::LogLevel::Warning; break;
    case QtCriticalMsg:
    case QtFatalMsg: level = vsg::LogLevel::Error; break;
    }
    std::string text = message.toStdString();
    if (context.category && std::string_view(context.category) != "default")
        text = std::string(context.category) + ": " + text;
    vsg::log_line({level, vsg::Msg::None, "Qt", std::move(text), false});
}

} // namespace

int main(int argc, char **argv) {
    qInstallMessageHandler(qtMessage);
    // Nobody watches the terminal of a program started from the desktop:
    // what a library writes there becomes a log line (the terminal still
    // gets it). Put back before the program ends, so nothing is lost on the way.
    struct Captured {
        Captured() {
            if (auto r = vsg::log_capture_stderr(); !r) vsg::log_error(r.error());
        }
        ~Captured() { vsg::log_release_stderr(); }
    } captured;
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("vsg-gui"));
    QApplication::setApplicationVersion(QStringLiteral(VSG_VERSION));

    vsg::EngineOptions options;
    options.program = "vsg-gui";
    options.session = true; // an app log for this start, and the folders made
    for (int i = 1; i < argc; i++) options.command_line += (i > 1 ? " " : "") + std::string(argv[i]);
    MainWindow::Start start;
    for (int i = 1; i < argc; i++) {
        std::string_view arg = argv[i];
        if (arg == "--config" && i + 1 < argc) {
            options.config_path = argv[++i];
        } else if (arg == "--set" && i + 1 < argc) {
            options.sets.emplace_back(argv[++i]);
        } else if (arg == "-v" || arg == "--verbose") {
            options.verbose = true;
        } else if (arg == "--smoke-test") {
            start.smokeTest = true;
        } else if (arg == "--test-script" && i + 1 < argc) {
            start.testScript = QString::fromLocal8Bit(argv[++i]);
        } else if (!arg.starts_with("-")) {
            start.paths.append(QString::fromLocal8Bit(argv[i]));
        } else {
            std::fprintf(
                stderr,
                "usage: vsg-gui [--config <file>] [--set group.key=value] [-v] [<source 1> [<source 2> ...]]\n");
            return 2;
        }
    }

    int result = 0;
    {
        MainWindow window(std::move(options), std::move(start));
        window.show();
        result = QApplication::exec();
    } // the window and the engine end here: the app log's last line is written
    return result;
}
