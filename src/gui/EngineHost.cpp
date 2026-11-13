#include "EngineHost.h"

#include <utility>

EngineHost::EngineHost(vsg::EngineOptions options) : options_(std::move(options)) {
    qRegisterMetaType<vsg::Event>("vsg::Event");
}

void EngineHost::cancel() {
    if (engine_) engine_->cancel();
}

void EngineHost::start() {
    engine_ = std::make_unique<vsg::Engine>([this](const vsg::Event &event) { Q_EMIT eventReady(event); });
    if (engine_->init(options_) != vsg::Status::Ok) {
        Q_EMIT failedToStart();
        return;
    }
    const vsg::Settings &config = engine_->config();
    Q_EMIT ready(static_cast<int>(config.get_int("gui.window_width")),
               static_cast<int>(config.get_int("gui.window_height")));
}

void EngineHost::runSettings() { engine_->settings(); }

void EngineHost::runTools() { engine_->tools(); }

void EngineHost::runProbe(const QString &path) { engine_->probe(path.toStdString()); }

void EngineHost::runGpuInfo() { engine_->gpu_info(); }

void EngineHost::runMuxOptions(const QString &planPath) { engine_->mux_options(planPath.toStdString()); }

void EngineHost::storeSetting(const QString &name, const QString &value) {
    engine_->store_setting(name.toStdString(), value.toStdString());
}
