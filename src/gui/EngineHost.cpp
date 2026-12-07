#include "EngineHost.h"

#include <utility>
#include <vector>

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
    Q_EMIT windowSettings(config.get_bool("log.autoscroll"));
    Q_EMIT ready(static_cast<int>(config.get_int("gui.window_width")),
                 static_cast<int>(config.get_int("gui.window_height")));
}

void EngineHost::runSettings() {
    engine_->settings();
}

void EngineHost::runTools() {
    engine_->tools();
}

void EngineHost::runProbe(const QString &path) {
    engine_->probe(path.toStdString());
}

void EngineHost::runGpuInfo() {
    engine_->gpu_info();
}

void EngineHost::runMuxOptions(const QString &planPath) {
    engine_->mux_options(planPath.toStdString());
}

void EngineHost::runJobs(const QStringList &fields) {
    std::vector<std::string> paths;
    for (const QString &field : fields) paths.push_back(field.toStdString());
    engine_->jobs(paths);
}

void EngineHost::runTrackList(const std::string &path, const std::string &role) {
    engine_->track_list(path, role);
}

void EngineHost::runSet(const QList<QPair<QString, QString>> &changes) {
    std::vector<std::pair<std::string, std::string>> pairs;
    for (const auto &[name, value] : changes) pairs.emplace_back(name.toStdString(), value.toStdString());
    engine_->set_settings(pairs);
}

void EngineHost::runAnalyze(const std::vector<vsg::Engine::QueueEntry> &queue) {
    engine_->analyze(queue);
}

void EngineHost::runMerge(const std::vector<vsg::Engine::QueueEntry> &queue) {
    // (a job that was never set up is passed over, as the Python queue passes over it)
    engine_->merge(queue, {}, true);
}

void EngineHost::runSetup(const vsg::jobs::Job &job) {
    engine_->setup(job);
}

void EngineHost::runSetupSave(const vsg::jobs::Job &job, const vsg::jobs::Setup &setup) {
    engine_->setup_save(job, setup);
}

void EngineHost::runLayout(const vsg::jobs::Job &job) {
    engine_->layout(job);
}

void EngineHost::runLayoutStates(const std::vector<vsg::jobs::Job> &jobs) {
    engine_->layout_states(jobs);
}

void EngineHost::runLayoutRemove(const std::vector<vsg::jobs::Job> &jobs) {
    engine_->layout_remove(jobs);
}

void EngineHost::runLayoutClear() {
    engine_->layout_clear();
}

void EngineHost::runLayoutPaste(const vsg::jobs::LayoutData &copied, const vsg::Engine::QueueEntry &entry,
                                const std::vector<size_t> &onto) {
    engine_->layout_paste(copied, entry, onto);
}

void EngineHost::runTrackNames(const QString &action, const QString &first, const QString &second, bool audio) {
    engine_->track_names(action.toStdString(), first.toStdString(), second.toStdString(), audio);
}

void EngineHost::runOcrDictionaries(const QString &request) {
    engine_->ocr_dictionaries(request.toStdString());
}

void EngineHost::runRomaji(const QString &action, const QStringList &addresses) {
    std::vector<std::string> from;
    for (const QString &address : addresses) from.push_back(address.toStdString());
    engine_->romaji(action.toStdString(), from);
}

void EngineHost::runModels(const QString &action, const QStringList &ids, const QString &listFile) {
    std::vector<std::string> meant;
    for (const QString &id : ids) meant.push_back(id.toStdString());
    engine_->models(action.toStdString(), meant, listFile.toStdString());
}

void EngineHost::runFontsLibrary(const QString &action, const QStringList &from) {
    if (action == QLatin1String("add")) {
        std::vector<std::string> paths;
        for (const QString &one : from) paths.push_back(one.toStdString());
        engine_->fonts_add(paths);
        return;
    }
    const bool remove = action == QLatin1String("remove");
    engine_->fonts_tidy({}, remove || action == QLatin1String("tidy"), remove);
}

void EngineHost::runExternalSubtitles(const QStringList &files) {
    std::vector<std::string> paths;
    for (const QString &file : files) paths.push_back(file.toStdString());
    engine_->external_subtitles(paths);
}

void EngineHost::runEditRow(const vsg::jobs::Setup &setup, size_t row, const std::string &session,
                            const std::string &ocrAnswers) {
    engine_->edit_row(setup, row, engine_->edit_session_folder(session), ocrAnswers);
}

void EngineHost::runEditClose(const std::string &session) {
    engine_->edit_close(session);
}

void EngineHost::runPreviewOpen(const QString &video, const QString &fonts) {
    engine_->preview_open({video.toStdString(), fonts.toStdString()});
}

void EngineHost::runPreviewShow(const QString &script, bool withScript, const QStringList &fontFiles, bool withFonts,
                                qlonglong frame, bool played) {
    vsg::Engine::PreviewShow show;
    if (withScript) show.script = script.toStdString();
    if (withFonts) {
        show.font_files.emplace();
        for (const QString &file : fontFiles) show.font_files->push_back(file.toStdString());
    }
    show.frame = frame;
    show.played = played;
    engine_->preview_show(show);
}

void EngineHost::runFonts() {
    engine_->fonts();
}

void EngineHost::runFavoriteColors(const QString &action, const QString &first, const QString &second,
                                   const QString &third) {
    engine_->favorite_colors(action.toStdString(), first.toStdString(), second.toStdString(), third.toStdString());
}

void EngineHost::runPreviewClose() {
    engine_->preview_close();
}

void EngineHost::storeSetting(const QString &name, const QString &value) {
    engine_->store_setting(name.toStdString(), value.toStdString());
}
