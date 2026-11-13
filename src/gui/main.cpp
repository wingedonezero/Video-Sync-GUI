// vsg-gui: the GUI. A front end of the engine, like the command line: it
// takes the same --config and --set, and what it shows are the engine's
// events.

#include <cstdio>
#include <string_view>

#include <QApplication>

#include "MainWindow.h"

#if defined(__SANITIZE_ADDRESS__)
// Qt and the font libraries under it keep allocations until the process
// ends; the leak report at exit would be theirs, not ours. Every other check
// of the sanitizer stays on.
extern "C" const char *__asan_default_options() { return "detect_leaks=0"; }
#endif

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("vsg-gui"));
    QApplication::setApplicationVersion(QStringLiteral(VSG_VERSION));

    vsg::EngineOptions options;
    bool smokeTest = false;
    for (int i = 1; i < argc; i++) {
        std::string_view arg = argv[i];
        if (arg == "--config" && i + 1 < argc) {
            options.config_path = argv[++i];
        } else if (arg == "--set" && i + 1 < argc) {
            options.sets.emplace_back(argv[++i]);
        } else if (arg == "-v" || arg == "--verbose") {
            options.verbose = true;
        } else if (arg == "--smoke-test") {
            smokeTest = true;
        } else {
            std::fprintf(stderr, "usage: vsg-gui [--config <file>] [--set group.key=value] [-v]\n");
            return 2;
        }
    }

    MainWindow window(std::move(options), smokeTest);
    window.show();
    return QApplication::exec();
}
