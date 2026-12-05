#include "SetupDialog.h"

#include "SourceSettingsDialog.h"
#include "StyleEditorDialog.h"
#include "TrackNamesDialog.h"
#include "TrackSettingsDialog.h"

#include <QAbstractItemModel>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardItemModel>
#include <QTimer>
#include <QVBoxLayout>

namespace {

QString text(const std::string &s) {
    return QString::fromStdString(s);
}
template <class List> int count(const List &list) {
    return static_cast<int>(list.size());
}

// "V", "A", "S": the first letter of a track's type
QString letter(const std::string &type) {
    return type.empty() ? QStringLiteral("?") : QString(text(type).at(0).toUpper());
}

QString fileName(const std::string &path) {
    return QFileInfo(text(path)).fileName();
}

// a list row that cannot be taken: grey, not to be picked
void switchOff(QListWidgetItem *item, const QString &why) {
    item->setFlags(item->flags() & ~Qt::ItemIsEnabled & ~Qt::ItemIsDragEnabled);
    item->setForeground(QColor(0x88, 0x88, 0x88));
    item->setToolTip(why);
}

// how many names a JSON object's text holds (a row's font replacements)
qsizetype namesIn(const std::string &jsonText) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(jsonText)).object().size();
}

} // namespace

// One row of the output. The top line says which track it is and what is
// set on it (as the Python window's row: the track, the marks, the
// options); the bottom line has the boxes and the buttons.
struct SetupDialog::Row : QWidget {
    QLabel *summary, *badges, *options, *syncLabel;
    QComboBox *syncTo; // an external subtitle: the source it is timed to
    QCheckBox *isDefault, *forced, *name;
    QPushButton *style, *settings;

    explicit Row(QWidget *parent) : QWidget(parent) {
        summary = new QLabel(this);
        summary->setStyleSheet(QStringLiteral("font-weight: bold;"));
        // A row is as wide as the list, whatever its text: a long description is cut short (its tip has all of it)
        // rather than pushing the row's boxes and buttons out of sight.
        summary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        summary->setMinimumWidth(0);
        badges = new QLabel(this);
        badges->setStyleSheet(QStringLiteral("color: #E0A800; font-weight: bold;"));
        options = new QLabel(this);
        isDefault = new QCheckBox(SetupDialog::tr("Default"), this);
        forced = new QCheckBox(SetupDialog::tr("Forced"), this);
        name = new QCheckBox(SetupDialog::tr("Set Name"), this);
        style = new QPushButton(SetupDialog::tr("Style Editor..."), this);
        settings = new QPushButton(SetupDialog::tr("Settings..."), this);

        auto *top = new QHBoxLayout;
        top->addWidget(summary, 1);
        top->addWidget(badges);
        top->addWidget(options);
        auto *bottom = new QHBoxLayout;
        bottom->addStretch();
        syncLabel = new QLabel(SetupDialog::tr("Sync to Source:"), this);
        syncTo = new QComboBox(this);
        bottom->addWidget(syncLabel);
        bottom->addWidget(syncTo);
        bottom->addWidget(isDefault);
        bottom->addWidget(forced);
        bottom->addWidget(name);
        bottom->addWidget(style);
        bottom->addWidget(settings);
        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(5, 5, 5, 5);
        root->addLayout(top);
        root->addLayout(bottom);
    }

    void show(const vsg::jobs::LayoutItem &t, const vsg::jobs::Setup &setup) {
        const bool subs = t.type == "subtitles", audio = t.type == "audio";
        const QString lang =
            !t.custom_lang.empty() && t.custom_lang != t.lang ? QStringLiteral(" → ") + text(t.custom_lang) : QString();
        // (a subtitle file that is in no source has no description: its file's name stands for it)
        const QString what = t.source == "External" ? fileName(t.original_path)
                                                    : text(t.description.empty() ? t.codec_id : t.description);
        QString line =
            QStringLiteral("[%1] [%2-%3] %4%5").arg(text(t.source), letter(t.type)).arg(t.id).arg(what, lang);
        if (t.is_generated)
            line += SetupDialog::tr(" [Generated from %1 Track %2]")
                        .arg(text(t.source),
                             t.source_track_id ? QString::number(*t.source_track_id) : QStringLiteral("N/A"));
        summary->setText(line);
        summary->setToolTip(line);

        // what is set for the row's source (another source than Source 1: which of its tracks is measured)
        const vsg::jobs::SourceSettings *ofSource = nullptr;
        for (const vsg::jobs::SourceSettings &s : setup.source_settings)
            if (s.source == t.source && audio && t.source != "Source 1" && !s.is_default()) ofSource = &s;

        QStringList marks;
        // a generated track's filter: which styles it keeps (chosen in the style editor; until then it needs
        // configuring)
        const QJsonObject filter = QJsonDocument::fromJson(QByteArray::fromStdString(t.filter_config)).object();
        const QJsonArray filterStyles = filter.value(QStringLiteral("filter_styles")).toArray();
        const bool needsConfig = QJsonDocument::fromJson(QByteArray::fromStdString(t.extra))
                                     .object()
                                     .value(QStringLiteral("needs_configuration"))
                                     .toBool() ||
                                 filterStyles.isEmpty();
        if (t.is_generated)
            marks << (needsConfig ? SetupDialog::tr("🔗 Generated ⚠️ Needs Config") : SetupDialog::tr("🔗 Generated"));
        if (ofSource) marks << SetupDialog::tr("🎯 Correlation Settings");
        if (t.is_default) marks << SetupDialog::tr("Default");
        if (subs && t.is_forced_display) marks << SetupDialog::tr("Forced");
        if (!t.sync_exclusion_styles.empty()) marks << SetupDialog::tr("⚡ Sync Exclusions");
        if (!t.style_patch.empty()) marks << SetupDialog::tr("Styled");
        if (!t.font_replacements.empty()) marks << SetupDialog::tr("Fonts: %1").arg(namesIn(t.font_replacements));
        for (const std::string &mark : vsg::setup::script_edit_marks(t.script_edits)) marks << text(mark);
        if (!lang.isEmpty()) marks << SetupDialog::tr("Lang: %1").arg(text(t.custom_lang));
        if (!t.custom_name.empty()) {
            const QString custom = text(t.custom_name);
            marks << SetupDialog::tr("Name: %1")
                         .arg(custom.size() <= 20 ? custom : custom.left(17) + QStringLiteral("..."));
        }
        badges->setText(marks.join(QStringLiteral(" | ")));
        badges->setVisible(!marks.isEmpty());

        QStringList parts;
        if (ofSource) {
            QStringList how;
            if (ofSource->correlation_source_track)
                how << SetupDialog::tr("Using Track %1").arg(*ofSource->correlation_source_track);
            if (ofSource->use_source_separation) how << SetupDialog::tr("Source Separation");
            parts << QStringLiteral("🎯 ") + how.join(QStringLiteral(", "));
        }
        if (audio && t.convert_to_flac) parts << QStringLiteral("→FLAC");
        if (t.is_generated) {
            QStringList styles;
            for (int i = 0; i < filterStyles.size() && i < 3; ++i) styles << filterStyles.at(i).toString();
            QString list = styles.join(QStringLiteral(", "));
            if (filterStyles.size() > 3) list += SetupDialog::tr(", +%1 more").arg(filterStyles.size() - 3);
            parts << (filter.value(QStringLiteral("filter_mode")).toString(QStringLiteral("exclude")) ==
                              QLatin1String("exclude")
                          ? SetupDialog::tr("Excluding: %1")
                          : SetupDialog::tr("Including: %1"))
                         .arg(list);
        }
        if (subs) {
            if (t.perform_ocr) parts << QStringLiteral("OCR");
            if (t.convert_to_ass) parts << QStringLiteral("→ASS");
            if (t.rescale) parts << SetupDialog::tr("Rescale");
            if (qAbs(t.size_multiplier - 1.0) > 1e-6)
                parts << SetupDialog::tr("%1x Size").arg(t.size_multiplier, 0, 'f', 2);
        }
        options->setText(parts.isEmpty() ? QString() : QStringLiteral("└ ⚙ ") + parts.join(QStringLiteral(", ")));

        // "Sync to Source": for an external subtitle only
        const bool external = subs && t.source == "External";
        syncLabel->setVisible(external);
        syncTo->setVisible(external);
        syncTo->clear();
        if (external) {
            for (const auto &[label, source] : vsg::setup::sync_to_choices(setup))
                syncTo->addItem(text(label), text(source));
            syncTo->setCurrentIndex(qMax(0, syncTo->findData(text(t.sync_to.value_or("Source 1")))));
        }
        isDefault->setChecked(t.is_default);
        forced->setVisible(subs);
        forced->setChecked(subs && t.is_forced_display);
        name->setChecked(t.apply_track_name);
        style->setVisible(subs);
    }
};

SetupDialog::SetupDialog(vsg::jobs::Job job, vsg::jobs::Setup setup, TrackNamesLink *names, PreviewLink *preview,
                         QWidget *parent)
    : QDialog(parent), job_(std::move(job)), setup_(std::move(setup)), names_(names), preview_(preview) {
    setWindowTitle(tr("Manual Track Selection"));
    setMinimumSize(1200, 700);

    auto *root = new QVBoxLayout(this);
    // what the window says, and "Stop" beside it while a track is made ready
    auto *said = new QHBoxLayout;
    info_ = new QLabel(this);
    info_->setVisible(false);
    stop_ = new QPushButton(tr("Stop"), this);
    stop_->setVisible(false);
    connect(stop_, &QPushButton::clicked, this, [this] {
        stop_->setEnabled(false);
        Q_EMIT stopRequested();
    });
    said->addStretch();
    said->addWidget(info_);
    said->addWidget(stop_);
    said->addStretch();
    root->addLayout(said);

    auto *panes = new QHBoxLayout;

    // ---- left: every source's tracks ----
    auto *left = new QWidget(this);
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea(left);
    scroll->setWidgetResizable(true);
    auto *inside = new QWidget(scroll);
    auto *sources = new QVBoxLayout(inside);
    sources->setContentsMargins(0, 0, 0, 0);
    for (const std::string &source : vsg::setup::available_sources(setup_.tracks)) {
        QString file = tr("N/A");
        for (const auto &[name, list] : setup_.tracks)
            if (name == source && !list.empty()) file = fileName(list.front().original_path);
        auto *box = new QGroupBox(source == "Source 1" ? tr("%1 (Reference) Tracks ('%2')").arg(text(source), file)
                                                       : tr("%1 Tracks ('%2')").arg(text(source), file),
                                  inside);
        box->setObjectName(QStringLiteral("source:") + text(source));
        auto *list = new QListWidget(box);
        list->setSelectionMode(QAbstractItemView::SingleSelection);
        (new QVBoxLayout(box))->addWidget(list);
        connect(list, &QListWidget::itemDoubleClicked, this,
                [this, name = text(source)](QListWidgetItem *item) { addFrom(name, item); });
        // a source's own settings (which of its audio tracks is correlated, source separation): a right click on it
        box->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(box, &QWidget::customContextMenuRequested, this, [this, box, name = text(source)](const QPoint &pos) {
            QMenu *menu = sourceMenu(name);
            menu->exec(box->mapToGlobal(pos));
            menu->deleteLater();
        });
        sourceBoxes_.append(box);
        sourceLists_.insert(text(source), list);
        sources->addWidget(box);
    }
    // subtitle files that are in no source: listed here once one was added
    externalBox_ = new QGroupBox(tr("External Subtitles"), inside);
    externalList_ = new QListWidget(externalBox_);
    externalList_->setSelectionMode(QAbstractItemView::SingleSelection);
    (new QVBoxLayout(externalBox_))->addWidget(externalList_);
    externalBox_->setVisible(false);
    connect(externalList_, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem *item) { addFrom(QStringLiteral("External"), item); });
    sourceLists_.insert(QStringLiteral("External"), externalList_);
    sources->addWidget(externalBox_);
    // a listed track's own menu: "Create Signs Track..." for a text subtitle track
    for (auto it = sourceLists_.begin(); it != sourceLists_.end(); ++it) {
        QListWidget *list = it.value();
        list->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(list, &QWidget::customContextMenuRequested, this, [this, list, source = it.key()](const QPoint &pos) {
            if (QMenu *menu = trackMenu(source, list->itemAt(pos))) {
                menu->exec(list->mapToGlobal(pos));
                menu->deleteLater();
            }
        });
    }
    sources->addStretch(1);
    scroll->setWidget(inside);
    addExternal_ = new QPushButton(tr("Add External Subtitle(s)..."), left);
    addExternal_->setObjectName(QStringLiteral("add-external"));
    connect(addExternal_, &QPushButton::clicked, this, [this] {
        const QStringList files =
            QFileDialog::getOpenFileNames(this, tr("Select External Subtitle Files"), QString(),
                                          tr("Subtitle Files (*.srt *.ass *.ssa *.sup);;All Files (*)"));
        if (!files.isEmpty()) Q_EMIT externalRequested(files);
    });
    leftLayout->addWidget(scroll);
    leftLayout->addWidget(addExternal_);
    panes->addWidget(left, 1);

    // ---- right: the output, and what goes with it ----
    auto *right = new QWidget(this);
    auto *rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    auto *output = new QGroupBox(tr("Final Output (Drag to reorder)"), right);
    rows_ = new QListWidget(output);
    rows_->setSelectionMode(QAbstractItemView::SingleSelection);
    rows_->setDragDropMode(QAbstractItemView::InternalMove);
    rows_->setDefaultDropAction(Qt::MoveAction);
    rows_->setContextMenuPolicy(Qt::CustomContextMenu);
    rows_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    (new QVBoxLayout(output))->addWidget(rows_);
    connect(rows_, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const int row = rows_->row(rows_->itemAt(pos));
        if (row < 0) return;
        QMenu *menu = rowMenu(row);
        menu->exec(rows_->mapToGlobal(pos));
        menu->deleteLater();
    });
    // a drag moved a row: the set-up follows, and the rows are drawn from it again
    connect(rows_->model(), &QAbstractItemModel::rowsMoved, this,
            [this](const QModelIndex &, int start, int, const QModelIndex &, int to) {
                if (!filling_) rowsDragged(start, to > start ? to - 1 : to);
            });

    auto *attachments = new QGroupBox(tr("Attachments"), right);
    auto *attachmentsLayout = new QHBoxLayout(attachments);
    attachmentsLayout->addWidget(new QLabel(tr("Include attachments from:"), attachments));
    for (const std::string &source : vsg::setup::available_sources(setup_.tracks)) {
        auto *box = new QCheckBox(text(source), attachments);
        connect(box, &QCheckBox::clicked, this, [this] { attachmentsClicked(); });
        attachments_.insert(text(source), box);
        attachmentBoxes_.append(box);
        attachmentsLayout->addWidget(box);
    }
    attachmentsLayout->addStretch();

    auto *chapters = new QGroupBox(tr("Chapters"), right);
    auto *chaptersLayout = new QHBoxLayout(chapters);
    chaptersLayout->addWidget(new QLabel(tr("Chapters from:"), chapters));
    chapters_ = new QComboBox(chapters);
    chapters_->setMinimumContentsLength(28);
    chapters_->setModel(new QStandardItemModel(chapters_));
    chaptersLayout->addWidget(chapters_);
    chaptersLayout->addStretch();
    connect(chapters_, &QComboBox::activated, this, [this](int index) { chaptersPicked(index); });

    rightLayout->addWidget(output);
    rightLayout->addWidget(attachments);
    rightLayout->addWidget(chapters);
    panes->addWidget(right, 2);
    root->addLayout(panes);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    ok_ = buttons->button(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { Q_EMIT saveRequested(); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    fillSources();
    fillRows(-1);
    fillBelow();
    if (setup_.from_saved) say(tr("✅ Pre-populated with the layout from the previous file."), false);
}

void SetupDialog::setBusy(bool busy) {
    ok_->setEnabled(!busy);
    stop_->setVisible(busy);
    stop_->setEnabled(busy);
}

void SetupDialog::trackProgress(const QString &task, double done) {
    if (awaitedRow_ < 0 || task != QLatin1String("ocr")) return;
    say(tr("Reading the track with OCR… %1%").arg(static_cast<int>(done * 100)), false);
}

void SetupDialog::say(const QString &line, bool problem) {
    info_->setStyleSheet(problem ? QStringLiteral("color: #C0392B; font-weight: bold;")
                                 : QStringLiteral("color: green; font-weight: bold;"));
    info_->setText(line);
    info_->setVisible(!line.isEmpty());
}

void SetupDialog::fillSources() {
    for (const auto &[source, list] : setup_.tracks) {
        QListWidget *shown = sourceLists_.value(text(source));
        if (!shown) continue;
        shown->clear();
        for (const vsg::media::ListedTrack &t : list) {
            auto *item = new QListWidgetItem(
                QStringLiteral("[%1-%2] %3").arg(letter(t.type)).arg(t.id).arg(text(t.description)), shown);
            item->setData(Qt::UserRole, static_cast<qlonglong>(t.id));
            item->setData(Qt::UserRole + 1, vsg::setup::can_make_signs(t.type, t.codec_id));
            if (vsg::setup::is_blocked_video(t.type, t.source))
                switchOff(item, tr("Video from other sources is disabled.\nOnly Source 1 video is allowed."));
        }
    }
}

void SetupDialog::fillExternal() {
    externalList_->clear();
    for (int i = 0; i < count(setup_.external); ++i) {
        const vsg::media::ListedTrack &t = setup_.external[static_cast<size_t>(i)];
        // (the Python window's line for such a file is empty but for "[S-0]": here it says which file)
        auto *item = new QListWidgetItem(QStringLiteral("[%1-%2] %3  (%4, %5)")
                                             .arg(letter(t.type))
                                             .arg(t.id)
                                             .arg(fileName(t.original_path), text(t.codec_id), text(t.lang)),
                                         externalList_);
        item->setToolTip(text(t.original_path));
        item->setData(Qt::UserRole, static_cast<qlonglong>(i)); // its place among the files: each is track 0 of its own
        item->setData(Qt::UserRole + 1, vsg::setup::can_make_signs(t.type, t.codec_id));
    }
    externalBox_->setVisible(!setup_.external.empty());
}

void SetupDialog::addExternal(const std::vector<vsg::media::ListedTrack> &tracks, int asked) {
    for (const vsg::media::ListedTrack &track : tracks) vsg::setup::add_external(setup_, track);
    fillExternal();
    if (count(tracks) < asked)
        say(tr("%1 of %2 file(s) have no subtitle stream and were not added: see the log.")
                .arg(asked - count(tracks))
                .arg(asked),
            true);
}

QMenu *SetupDialog::trackMenu(const QString &source, QListWidgetItem *item) {
    if (!item || !item->data(Qt::UserRole + 1).toBool()) return nullptr; // (only a text subtitle track has one)
    auto *menu = new QMenu(this);
    connect(menu->addAction(tr("Create Signs Track...")), &QAction::triggered, this,
            [this, source, id = item->data(Qt::UserRole).toLongLong()] { makeSigns(source, id); });
    return menu;
}

void SetupDialog::makeSigns(const QString &source, qlonglong id) {
    const auto done = vsg::setup::add_generated_track(setup_, source.toStdString(), id);
    if (done) say(tr("✅ Generated track created. Use Style Editor to configure filtering."), false);
    after(done, count(setup_.rows) - 1);
}

void SetupDialog::fillRows(int current) {
    filling_ = true;
    rows_->clear();
    rowWidgets_.clear();
    for (int i = 0; i < count(setup_.rows); ++i) {
        auto *item = new QListWidgetItem(rows_);
        auto *row = new Row(rows_);
        row->show(setup_.rows[static_cast<size_t>(i)], setup_);
        connect(row->isDefault, &QCheckBox::clicked, this,
                [this, i] { after(vsg::setup::click_default(setup_, static_cast<size_t>(i)), i); });
        connect(row->forced, &QCheckBox::clicked, this,
                [this, i] { after(vsg::setup::click_forced(setup_, static_cast<size_t>(i)), i); });
        connect(row->name, &QCheckBox::clicked, this,
                [this, i] { after(vsg::setup::click_name(setup_, static_cast<size_t>(i)), i); });
        connect(row->settings, &QPushButton::clicked, this, [this, i] { openTrackSettings(i); });
        connect(row->style, &QPushButton::clicked, this, [this, i] { askForTrack(i, false); });
        connect(row->syncTo, &QComboBox::activated, this, [this, i, row](int index) {
            after(vsg::setup::set_sync_to(setup_, static_cast<size_t>(i),
                                          row->syncTo->itemData(index).toString().toStdString()),
                  i);
        });
        item->setSizeHint(QSize(0, row->sizeHint().height())); // the list's width, the row's own height
        rows_->setItemWidget(item, row);
        rowWidgets_.append(row);
    }
    if (current >= 0 && current < rows_->count()) {
        rows_->setCurrentRow(current);
        rows_->scrollToItem(rows_->item(current));
    }
    filling_ = false;
}

void SetupDialog::fillBelow() {
    filling_ = true;
    for (auto it = attachments_.begin(); it != attachments_.end(); ++it)
        it.value()->setChecked(std::find(setup_.attachment_sources.begin(), setup_.attachment_sources.end(),
                                         it.key().toStdString()) != setup_.attachment_sources.end());

    auto *model = static_cast<QStandardItemModel *>(chapters_->model());
    model->clear();
    int current = 0;
    for (const vsg::jobs::ChapterChoice &choice : setup_.chapter_choices) {
        const QString source = text(choice.source);
        QString label = source, tip;
        if (choice.source == "Source 1") {
            label = tr("Source 1 (default)");
        } else if (choice.source == "None") {
            label = tr("None (no chapters)");
            tip = tr("Skip chapters entirely (no chapters in output).");
        } else if (!choice.usable && !choice.probed) {
            label = tr("%1 (probe unavailable)").arg(source);
            tip = tr("Could not probe video stream for compatibility check.");
        } else if (!choice.usable) {
            label = tr("%1 (incompatible: %2)").arg(source, text(choice.why_not));
            tip = tr("Cannot use %1 as chapter donor: %2.\nFalls back to Source 1 if selected.")
                      .arg(source, text(choice.why_not));
        } else {
            tip = tr("Use chapters from %1.").arg(source);
        }
        auto *item = new QStandardItem(label);
        item->setData(source, Qt::UserRole);
        item->setToolTip(tip);
        if (!choice.usable) item->setFlags(item->flags() & ~Qt::ItemIsEnabled & ~Qt::ItemIsSelectable);
        model->appendRow(item);
        if (choice.source == setup_.chapter_source) current = model->rowCount() - 1;
    }
    chapters_->setCurrentIndex(current);
    filling_ = false;
}

void SetupDialog::after(const vsg::Result<void> &done, int current) {
    if (!done) say(text(done.error().text), true);
    fillRows(current);
}

void SetupDialog::addFrom(const QString &source, QListWidgetItem *item) {
    if (!item || !(item->flags() & Qt::ItemIsEnabled)) return;
    const auto done = vsg::setup::add_track(setup_, source.toStdString(), item->data(Qt::UserRole).toLongLong());
    after(done, count(setup_.rows) - 1);
}

void SetupDialog::moveCurrent(int by) {
    const int row = rows_->currentRow();
    if (row < 0) return;
    const int to = qBound(0, row + by, count(setup_.rows) - 1);
    after(vsg::setup::move_row(setup_, static_cast<size_t>(row), by), to);
}

void SetupDialog::removeCurrent() {
    const int row = rows_->currentRow();
    if (row < 0) return;
    after(vsg::setup::remove_row(setup_, static_cast<size_t>(row)), qMin(row, count(setup_.rows) - 2));
}

void SetupDialog::rowsDragged(int from, int to) {
    // one place at a time, as the rule moves a row
    for (int at = from; at != to; at += at < to ? 1 : -1)
        if (!vsg::setup::move_row(setup_, static_cast<size_t>(at), at < to ? 1 : -1)) break;
    // the list is in the middle of its own move: drawn again once that is over
    QTimer::singleShot(0, this, [this, to] { fillRows(to); });
}

QMenu *SetupDialog::rowMenu(int row) {
    const vsg::jobs::LayoutItem &t = setup_.rows[static_cast<size_t>(row)];
    const bool subs = t.type == "subtitles";
    auto *menu = new QMenu(this);
    menu->setToolTipsVisible(true);
    connect(menu->addAction(tr("Move Up")), &QAction::triggered, this, [this, row] {
        rows_->setCurrentRow(row);
        moveCurrent(-1);
    });
    connect(menu->addAction(tr("Move Down")), &QAction::triggered, this, [this, row] {
        rows_->setCurrentRow(row);
        moveCurrent(1);
    });
    menu->addSeparator();
    if (t.is_generated) {
        // which lines a signs track keeps: the editor, on its Filtering panel
        connect(menu->addAction(tr("Edit Generated Track...")), &QAction::triggered, this,
                [this, row] { askForTrack(row, false, true); });
        menu->addSeparator();
    }
    // a row's style changes and font replacements, to another subtitle row
    QAction *copy = menu->addAction(tr("✂️ Copy Style Edits"));
    copy->setEnabled(subs && (!t.style_patch.empty() || !t.font_replacements.empty()));
    connect(copy, &QAction::triggered, this, [this, row] {
        const auto copied = vsg::setup::copy_style_edits(setup_, static_cast<size_t>(row));
        say(text(copied ? *copied : copied.error().text), !copied);
    });
    QAction *paste = menu->addAction(tr("📋 Paste Style Edits"));
    paste->setEnabled(subs && setup_.style_clip.has_value());
    connect(paste, &QAction::triggered, this, [this, row] { askForTrack(row, true); });
    menu->addSeparator();
    connect(menu->addAction(tr("Make Default")), &QAction::triggered, this, [this, row] {
        if (!setup_.rows[static_cast<size_t>(row)].is_default)
            after(vsg::setup::click_default(setup_, static_cast<size_t>(row)), row);
    });
    if (subs)
        connect(menu->addAction(tr("Toggle Forced")), &QAction::triggered, this,
                [this, row] { after(vsg::setup::click_forced(setup_, static_cast<size_t>(row)), row); });
    menu->addSeparator();
    connect(menu->addAction(tr("Delete")), &QAction::triggered, this, [this, row] {
        rows_->setCurrentRow(row);
        removeCurrent();
    });
    return menu;
}

QMenu *SetupDialog::sourceMenu(const QString &source) {
    // (a source has settings when something other than "Auto" and "no separation" is kept for it)
    bool modified = false;
    for (const vsg::jobs::SourceSettings &kept : setup_.source_settings)
        modified = modified || (text(kept.source) == source && !kept.is_default());
    auto *menu = new QMenu(this);
    connect(menu->addAction(modified ? tr("Configure Correlation Settings... (Modified)")
                                     : tr("Configure Correlation Settings...")),
            &QAction::triggered, this, [this, source] { openSourceSettings(source); });
    if (modified) {
        menu->addSeparator();
        connect(menu->addAction(tr("Clear Source Settings")), &QAction::triggered, this, [this, source] {
            if (vsg::setup::clear_source_settings(setup_, source.toStdString()))
                say(tr("Correlation settings cleared for %1.").arg(source), false);
            fillRows(rows_->currentRow());
        });
    }
    return menu;
}

void SetupDialog::openSourceSettings(const QString &source) {
    const auto offer = vsg::setup::source_settings_offer(setup_, source.toStdString());
    if (!offer) return;
    auto *dialog = new SourceSettingsDialog(*offer, vsg::setup::source_settings_of(setup_, source.toStdString()), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    // OK: the window's values kept for the source, by the engine's rule; the rows of its audio tracks say so
    connect(dialog, &QDialog::accepted, this, [this, dialog, source] {
        const vsg::jobs::SourceSettings values = dialog->values();
        const auto done = vsg::setup::set_source_settings(setup_, values);
        if (done && !values.is_default()) say(tr("Correlation settings configured for %1.").arg(source), false);
        after(done, rows_->currentRow());
    });
    dialog->open();
}

void SetupDialog::openTrackSettings(int row) {
    if (row < 0 || row >= count(setup_.rows)) return;
    auto *dialog = new TrackSettingsDialog(setup_.rows[static_cast<size_t>(row)], names_, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    // OK: the window's values onto the row, by the engine's rule; the row is then drawn from the set-up again
    connect(dialog, &QDialog::accepted, this, [this, dialog, row] {
        after(vsg::setup::set_track_settings(setup_, static_cast<size_t>(row), dialog->values()), row);
    });
    dialog->open();
}

void SetupDialog::askForTrack(int row, bool toPaste, bool forFilter) {
    if (row < 0 || row >= count(setup_.rows) || awaitedRow_ >= 0) return;
    // what the editor does not open for is said at once, by the rule (an image track without OCR, ...)
    if (const auto request = vsg::setup::edit_request(setup_, static_cast<size_t>(row)); !request) {
        say(text(request.error().text), true);
        return;
    }
    awaitedRow_ = row;
    awaitedToPaste_ = toPaste;
    awaitedForFilter_ = forFilter;
    editedSomething_ = true;
    setBusy(true);
    say(tr("Taking the track out of its file…"), false);
    Q_EMIT editRequested(row);
}

void SetupDialog::trackFailed(const QString &why) {
    awaitedRow_ = -1;
    setBusy(false);
    say(why.isEmpty() ? tr("Failed to prepare the subtitle file.") : why, true);
}

void SetupDialog::trackReady(const vsg::EventEditTrack &track) {
    const int row = std::exchange(awaitedRow_, -1);
    setBusy(false);
    say(QString(), false);
    if (row < 0 || row >= count(setup_.rows)) return;
    if (awaitedToPaste_) {
        // the copied edits onto the row, for the styles its track has
        std::vector<std::string> styles;
        for (const vsg::editor::EditorStyle &style : track.view.styles) styles.push_back(style.style.name);
        const auto pasted = vsg::setup::paste_style_edits(setup_, static_cast<size_t>(row), styles);
        fillRows(row);
        say(text(pasted ? pasted->said : pasted.error().text), !pasted);
        return;
    }
    auto *editor = new StyleEditorDialog(track, preview_, this);
    editor->setAttribute(Qt::WA_DeleteOnClose);
    if (awaitedForFilter_) editor->showPanel(tr("Filtering"));
    // OK: what the editor hands back onto the row, by the engine's rule; the row is then drawn from the set-up again
    connect(editor, &QDialog::accepted, this, [this, editor, row] {
        const vsg::editor::EditorDoc &doc = editor->doc();
        after(vsg::setup::set_style_edits(setup_, static_cast<size_t>(row),
                                          {vsg::editor::style_patch_json(vsg::editor::style_changes(doc)),
                                           vsg::editor::font_replacements_json(doc.fonts),
                                           vsg::editor::filter_config_json(doc.filter), vsg::editor::styles_in_use(doc),
                                           vsg::editor::script_edits_json(doc.edits)}),
              row);
    });
    editor->open();
}

void SetupDialog::attachmentsClicked() {
    std::vector<std::string> picked;
    for (auto it = attachments_.begin(); it != attachments_.end(); ++it)
        if (it.value()->isChecked()) picked.push_back(it.key().toStdString());
    vsg::setup::set_attachments(setup_, picked);
    fillBelow();
}

void SetupDialog::chaptersPicked(int index) {
    if (filling_) return;
    if (const auto done = vsg::setup::set_chapter_source(setup_, chapters_->itemData(index).toString().toStdString());
        !done)
        say(text(done.error().text), true);
    fillBelow();
}

void SetupDialog::keyPressEvent(QKeyEvent *event) {
    if (event->modifiers() == Qt::ControlModifier && (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down)) {
        moveCurrent(event->key() == Qt::Key_Up ? -1 : 1);
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Delete && rows_->currentRow() >= 0) {
        removeCurrent();
        event->accept();
        return;
    }
    QDialog::keyPressEvent(event);
}

// ---------------------------------------------------------------- the tests

bool SetupDialog::testStep(const QJsonObject &step) {
    const QString what = step.value(QStringLiteral("do")).toString();
    const int row = step.value(QStringLiteral("row")).toInt(-1);
    const bool rowThere = row >= 0 && row < rows_->count();
    if (what == QLatin1String("setup-add")) {
        // a double click on a source's track; one that is greyed out takes no click
        QListWidget *list = sourceLists_.value(step.value(QStringLiteral("source")).toString());
        if (!list) return false;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->data(Qt::UserRole).toLongLong() != step.value(QStringLiteral("id")).toInteger(-1))
                continue;
            if (list->item(i)->flags() & Qt::ItemIsEnabled) Q_EMIT list->itemDoubleClicked(list->item(i));
            return true;
        }
        return false;
    }
    if (what == QLatin1String("setup-external")) {
        // "Add External Subtitle(s)..." with these files picked
        QStringList files;
        const QJsonArray paths = step.value(QStringLiteral("paths")).toArray();
        for (const QJsonValue &path : paths) files.append(path.toString());
        if (files.isEmpty()) return false;
        Q_EMIT externalRequested(files);
        return true;
    }
    if (what == QLatin1String("setup-signs")) {
        // "Create Signs Track..." in a listed track's menu; a track that has no such entry takes none
        const QString source = step.value(QStringLiteral("source")).toString();
        QListWidget *list = sourceLists_.value(source);
        if (!list) return false;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->data(Qt::UserRole).toLongLong() != step.value(QStringLiteral("id")).toInteger(-1))
                continue;
            if (QMenu *menu = trackMenu(source, list->item(i))) {
                menu->actions().first()->trigger();
                menu->deleteLater();
            }
            return true;
        }
        return false;
    }
    if (what == QLatin1String("setup-sync")) {
        // a row's "Sync to Source" list; one that is not shown takes no choice
        if (!rowThere) return false;
        QComboBox *list = rowWidgets_[row]->syncTo;
        if (list->isHidden()) return true;
        const int index = list->findData(step.value(QStringLiteral("source")).toString());
        if (index < 0) return false;
        list->setCurrentIndex(index);
        Q_EMIT list->activated(index);
        return true;
    }
    if (what == QLatin1String("setup-click")) {
        if (!rowThere) return false;
        const QString box = step.value(QStringLiteral("box")).toString();
        QCheckBox *clicked = box == QLatin1String("default")  ? rowWidgets_[row]->isDefault
                             : box == QLatin1String("forced") ? rowWidgets_[row]->forced
                             : box == QLatin1String("name")   ? rowWidgets_[row]->name
                                                              : nullptr;
        if (!clicked) return false;
        if (!clicked->isHidden()) clicked->click(); // a box that is not shown takes no click
        return true;
    }
    if (what == QLatin1String("setup-key")) {
        if (!rowThere) return false;
        rows_->setCurrentRow(row);
        const QString key = step.value(QStringLiteral("key")).toString();
        QKeyEvent event(QEvent::KeyPress,
                        key == QLatin1String("up")     ? Qt::Key_Up
                        : key == QLatin1String("down") ? Qt::Key_Down
                                                       : Qt::Key_Delete,
                        key == QLatin1String("delete") ? Qt::NoModifier : Qt::ControlModifier);
        keyPressEvent(&event);
        return key == QLatin1String("up") || key == QLatin1String("down") || key == QLatin1String("delete");
    }
    if (what == QLatin1String("setup-drag")) {
        // as a drag moves a row: the list's own move, which the window then follows
        const int to = step.value(QStringLiteral("to")).toInt(-1);
        if (!rowThere || to < 0 || to >= rows_->count()) return false;
        if (to != row) rows_->model()->moveRow(QModelIndex(), row, QModelIndex(), to > row ? to + 1 : to);
        return true;
    }
    if (what == QLatin1String("setup-menu")) {
        // an entry of a row's menu, by its text; one that is off does nothing
        if (!rowThere) return false;
        QMenu *menu = rowMenu(row);
        bool found = false;
        const QList<QAction *> actions = menu->actions();
        for (QAction *action : actions) {
            if (action->text() != step.value(QStringLiteral("text")).toString()) continue;
            found = true;
            action->trigger();
            break;
        }
        menu->deleteLater();
        return found;
    }
    if (what == QLatin1String("setup-source-menu")) {
        // an entry of a source's menu (a right click on the source), by its text
        const QString source = step.value(QStringLiteral("source")).toString();
        if (!sourceLists_.contains(source)) return false;
        QMenu *menu = sourceMenu(source);
        bool found = false;
        const QList<QAction *> actions = menu->actions();
        for (QAction *action : actions) {
            if (action->text() != step.value(QStringLiteral("text")).toString()) continue;
            found = true;
            action->trigger();
            break;
        }
        menu->deleteLater();
        return found;
    }
    if (what == QLatin1String("setup-style")) {
        // the row's "Style Editor..." button
        if (!rowThere || rowWidgets_[row]->style->isHidden() || !rowWidgets_[row]->style->isEnabled()) return false;
        rowWidgets_[row]->style->click();
        // (a test: "Stop" pressed that long after)
        if (const int after = step.value(QStringLiteral("stop_after_ms")).toInt(-1); after >= 0)
            QTimer::singleShot(after, this, [this] {
                if (stop_->isVisible() && stop_->isEnabled()) stop_->click();
            });
        return true;
    }
    if (what == QLatin1String("setup-settings")) {
        // the row's "Settings..." button
        if (!rowThere) return false;
        rowWidgets_[row]->settings->click();
        return true;
    }
    if (what == QLatin1String("setup-attachments")) {
        QCheckBox *box = attachments_.value(step.value(QStringLiteral("source")).toString());
        if (!box) return false;
        box->click();
        return true;
    }
    if (what == QLatin1String("setup-chapters")) {
        // a choice that is greyed out cannot be picked
        const int index = chapters_->findData(step.value(QStringLiteral("source")).toString());
        if (index < 0) return false;
        if (static_cast<QStandardItemModel *>(chapters_->model())->item(index)->flags() & Qt::ItemIsEnabled) {
            chapters_->setCurrentIndex(index);
            Q_EMIT chapters_->activated(index);
        }
        return true;
    }
    if (what == QLatin1String("setup-ok")) {
        ok_->click();
        return true;
    }
    if (what == QLatin1String("setup-cancel")) {
        reject();
        return true;
    }
    return false;
}

QJsonObject SetupDialog::state() const {
    QJsonArray sources;
    for (const QGroupBox *box : sourceBoxes_) {
        const QListWidget *list = box->findChild<QListWidget *>();
        QJsonArray tracks;
        for (int i = 0; i < list->count(); ++i)
            tracks.append(QJsonObject{{QStringLiteral("text"), list->item(i)->text()},
                                      {QStringLiteral("enabled"), bool(list->item(i)->flags() & Qt::ItemIsEnabled)},
                                      {QStringLiteral("signs"), list->item(i)->data(Qt::UserRole + 1).toBool()}});
        // (the source's menu, as a right click on it would show it)
        QMenu *menu = const_cast<SetupDialog *>(this)->sourceMenu(box->objectName().mid(7));
        QJsonArray entries;
        const QList<QAction *> actions = menu->actions();
        for (const QAction *action : actions)
            if (!action->isSeparator()) entries.append(action->text());
        delete menu;
        sources.append(QJsonObject{{QStringLiteral("title"), box->title()},
                                   {QStringLiteral("tracks"), tracks},
                                   {QStringLiteral("menu"), entries}});
    }
    QJsonArray externalFiles;
    for (int i = 0; i < externalList_->count(); ++i)
        externalFiles.append(
            QJsonObject{{QStringLiteral("text"), externalList_->item(i)->text()},
                        {QStringLiteral("signs"), externalList_->item(i)->data(Qt::UserRole + 1).toBool()}});
    const QJsonObject external{{QStringLiteral("shown"), !externalBox_->isHidden()},
                               {QStringLiteral("files"), externalFiles}};
    QJsonArray rows;
    for (const Row *row : rowWidgets_) {
        rows.append(QJsonObject{
            {QStringLiteral("summary"), row->summary->text()},
            {QStringLiteral("badges"), row->badges->isHidden() ? QString() : row->badges->text()},
            {QStringLiteral("options"), row->options->text()},
            {QStringLiteral("default"), row->isDefault->isChecked()},
            {QStringLiteral("forced"), row->forced->isHidden() ? QJsonValue() : QJsonValue(row->forced->isChecked())},
            {QStringLiteral("name"), row->name->isChecked()},
            {QStringLiteral("sync_to"),
             row->syncTo->isHidden() ? QJsonValue() : QJsonValue(row->syncTo->currentData().toString())},
            {QStringLiteral("style_editor"),
             row->style->isHidden() ? QJsonValue() : QJsonValue(row->style->isEnabled())},
            {QStringLiteral("settings"), row->settings->isEnabled()}});
    }
    QJsonArray attachments;
    for (const QCheckBox *box : attachmentBoxes_)
        attachments.append(
            QJsonObject{{QStringLiteral("source"), box->text()}, {QStringLiteral("on"), box->isChecked()}});
    QJsonArray choices;
    const auto *model = static_cast<const QStandardItemModel *>(chapters_->model());
    for (int i = 0; i < model->rowCount(); ++i)
        choices.append(QJsonObject{{QStringLiteral("text"), model->item(i)->text()},
                                   {QStringLiteral("enabled"), bool(model->item(i)->flags() & Qt::ItemIsEnabled)}});
    return {{QStringLiteral("title"), windowTitle()},
            {QStringLiteral("info"), info_->isHidden() ? QString() : info_->text()},
            {QStringLiteral("sources"), sources},
            {QStringLiteral("rows"), rows},
            {QStringLiteral("current_row"), rows_->currentRow()},
            {QStringLiteral("attachments"), attachments},
            {QStringLiteral("chapters"), chapters_->currentText()},
            {QStringLiteral("chapter_choices"), choices},
            {QStringLiteral("add_external"), addExternal_->isEnabled()},
            {QStringLiteral("external"), external},
            {QStringLiteral("stop"), stop_->isVisible()},
            {QStringLiteral("ok"), ok_->isEnabled()}};
}
