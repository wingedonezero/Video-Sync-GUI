#include "SettingsDialog.h"

#include <cmath>
#include <limits>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHash>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include <QStyledItemDelegate>

#include "FontFaces.h"
#include "SettingsLayout.h"
#include "engine/engine.h"

namespace {

QString text(const std::string &s) {
    return QString::fromStdString(s);
}

// The digits after the point in a number written as text ("0.75": 2).
int decimalsOf(const QString &number) {
    const qsizetype point = number.indexOf(QLatin1Char('.'));
    if (point < 0 || number.contains(QLatin1Char('e'), Qt::CaseInsensitive)) return 0;
    QString digits = number.mid(point + 1);
    while (digits.endsWith(QLatin1Char('0'))) digits.chop(1);
    return static_cast<int>(digits.size());
}

// A number as the engine takes it: with a decimal point, without needless zeros ("12.5", "7.0").
QString numberText(double value, int decimals) {
    QString out = QString::number(value, 'f', decimals);
    if (!out.contains(QLatin1Char('.'))) return out + QLatin1String(".0");
    while (out.endsWith(QLatin1Char('0')) && !out.endsWith(QLatin1String(".0"))) out.chop(1);
    return out;
}

double boxStep(const QWidget *editor) {
    if (const auto *box = qobject_cast<const QDoubleSpinBox *>(editor)) return box->singleStep();
    if (const auto *box = qobject_cast<const QSpinBox *>(editor)) return box->singleStep();
    return 0;
}

QString boxSuffix(const QWidget *editor) {
    if (const auto *box = qobject_cast<const QDoubleSpinBox *>(editor)) return box->suffix();
    if (const auto *box = qobject_cast<const QSpinBox *>(editor)) return box->suffix();
    return {};
}

QString boxText(const QWidget *editor) {
    const auto *box = qobject_cast<const QAbstractSpinBox *>(editor);
    return box ? box->text() : QString();
}

// A text setting that names a folder or a program gets a button to pick it.
enum class Pick { None, Folder, File };
Pick pickOf(const QString &native) {
    if (native.startsWith(QLatin1String("tools."))) return Pick::File;
    for (const char *end : {"_dir", "_folder", "_root", ".directory"})
        if (native.endsWith(QLatin1String(end))) return Pick::Folder;
    return Pick::None;
}

} // namespace

SettingsDialog::SettingsDialog(const QList<vsg::EventSetting> &settings, QWidget *parent) : QDialog(parent) {
    setWindowTitle(tr("Application Settings"));
    setMinimumSize(900, 600);
    resize(1000, 760);

    QHash<QString, vsg::EventSetting> byName;
    QStringList names;
    for (const vsg::EventSetting &setting : settings) {
        byName.insert(text(setting.name), setting);
        names.append(text(setting.name));
    }

    // ---- which rows there are: the Python window's, then the settings it has no control for ----
    QStringList tabTitles;
    QStringList placed;
    for (const LayoutRow &row : pythonLayout()) {
        if (leftOut(QString::fromUtf8(row.python))) continue; // (a control that has no use in this app)
        Row made{QString::fromUtf8(row.tab),
                 QString::fromUtf8(row.group),
                 QString::fromUtf8(row.heading),
                 QString::fromUtf8(row.python),
                 {},
                 QString::fromUtf8(row.label),
                 QString::fromUtf8(row.kind),
                 false,
                 nullptr,
                 {},
                 row.step,
                 row.decimals,
                 QString::fromUtf8(row.suffix)};
        made.pythonTip = QString::fromUtf8(row.tooltip);
        made.native = nativeFor(made.python, names);
        made.built = !made.native.isEmpty();
        if (made.built) placed.append(made.native);
        if (!tabTitles.contains(made.tab)) tabTitles.append(made.tab);
        rows_.append(made);
    }
    QList<Row> extra;
    for (const NativePlace &place : nativePlaces()) {
        const QString native = QString::fromLatin1(place.native);
        if (!names.contains(native) || placed.contains(native)) continue;
        placed.append(native);
        extra.append({QString::fromUtf8(place.tab),
                      QString::fromUtf8(place.group),
                      {},
                      {},
                      native,
                      QString::fromUtf8(place.label),
                      {},
                      true,
                      nullptr,
                      {},
                      0,
                      0,
                      {}});
    }
    // a setting nobody gave a place: never out of reach
    for (const QString &native : std::as_const(names))
        if (!placed.contains(native))
            extra.append({tr("Other"), {}, {}, {}, native, native + QLatin1Char(':'), {}, true, nullptr, {}, 0, 0, {}});
    for (const Row &row : std::as_const(extra))
        if (!tabTitles.contains(row.tab)) tabTitles.append(row.tab);

    // rows in the order they are shown: a tab's Python rows, then its other ones
    QList<Row> ordered;
    for (const QString &title : std::as_const(tabTitles)) {
        for (const Row &row : std::as_const(rows_))
            if (row.tab == title) ordered.append(row);
        for (const Row &row : std::as_const(extra))
            if (row.tab == title) ordered.append(row);
    }
    rows_ = ordered;

    // ---- the window ----
    auto *layout = new QVBoxLayout(this);
    tabs_ = new QTabWidget;
    layout->addWidget(tabs_, 1);

    int missingInAll = 0, pythonInAll = 0;
    for (const QString &title : std::as_const(tabTitles)) {
        auto *page = new QWidget;
        auto *column = new QVBoxLayout(page);
        auto *summary = new QLabel;
        summary->setWordWrap(true);
        column->addWidget(summary);

        QFormLayout *form = nullptr;
        QHash<QString, QFormLayout *> formOf; // a group's last box
        QStringList seenGroups;
        QString group, heading;
        bool first = true;
        auto startBox = [&](const QString &name) {
            form = new QFormLayout;
            if (name.isEmpty()) {
                column->addLayout(form);
            } else {
                auto *box = new QGroupBox(seenGroups.contains(name) ? tr("%1 (continued)").arg(name) : name);
                box->setLayout(form);
                column->addWidget(box);
            }
            seenGroups.append(name);
            formOf.insert(name, form);
            group = name;
            heading.clear();
            first = false;
        };

        // the Python window's buttons that open another window: after its rows, in the box each is in there
        bool buttonsDone = false;
        auto addButtons = [&] {
            if (buttonsDone) return;
            buttonsDone = true;
            for (const LayoutButton &python : pythonButtons()) {
                if (QString::fromUtf8(python.tab) != title) continue;
                const QString box = QString::fromUtf8(python.group);
                if (formOf.contains(box)) {
                    form = formOf.value(box);
                } else {
                    startBox(box);
                }
                auto *button = new QPushButton(QString::fromUtf8(python.text));
                if (button->text() == QStringLiteral("Manage Saved Track Names…")) {
                    // built: the saved names' window
                    button->setObjectName(QStringLiteral("manage-track-names"));
                    button->setToolTip(QString::fromUtf8(python.tooltip));
                    connect(button, &QPushButton::clicked, this, [this] { Q_EMIT trackNamesRequested(); });
                } else if (button->text() == QStringLiteral("Manage Models...")) {
                    // built: the models window (every model the app uses, not the separation models alone)
                    button->setObjectName(QStringLiteral("manage-models"));
                    button->setToolTip(tr("Open the models window: what of the app's models is on the machine, and "
                                          "what is missing fetched."));
                    connect(button, &QPushButton::clicked, this, [this] { Q_EMIT modelsRequested(); });
                } else if (button->text() == QStringLiteral("Edit Dictionaries...")) {
                    // built: the OCR dictionary editor
                    button->setObjectName(QStringLiteral("edit-dictionaries"));
                    button->setToolTip(QString::fromUtf8(python.tooltip));
                    connect(button, &QPushButton::clicked, this, [this] { Q_EMIT dictionariesRequested(); });
                } else if (button->text() == QStringLiteral("Scan")) {
                    // built as more than the Python window's: there the fonts folder is read again for the list
                    // beside the button; here it opens the fonts window (the folder by family, tidied, added to)
                    button->setText(tr("Manage Fonts…"));
                    button->setObjectName(QStringLiteral("manage-fonts"));
                    button->setToolTip(tr("Open the fonts window: the fonts folder by family, tidied after files "
                                          "were dropped into it, fonts added from elsewhere."));
                    connect(button, &QPushButton::clicked, this, [this] { Q_EMIT fontsRequested(); });
                } else {
                    button->setEnabled(false);
                    button->setToolTip(
                        tr("Not built yet.") +
                        (python.tooltip[0] ? QLatin1String("\n\n") + QString::fromUtf8(python.tooltip) : QString()));
                }
                form->addRow(button);
                buttons_.append({title, box, QString::fromUtf8(python.text), button});
            }
        };

        int missing = 0, python = 0;
        for (Row &row : rows_) {
            if (row.tab != title) continue;
            if (row.python.isEmpty()) addButtons();
            if (row.python.isEmpty()) {
                // a setting of ours alone: into the box of its group, or a new box at the tab's end
                if (formOf.contains(row.group)) {
                    form = formOf.value(row.group);
                } else {
                    startBox(row.group);
                }
            } else {
                ++python;
                if (first || row.group != group) startBox(row.group);
                if (row.heading != heading) {
                    heading = row.heading;
                    if (!heading.isEmpty()) {
                        form->addRow(new QLabel(QStringLiteral("<b>%1</b>").arg(heading.toHtmlEscaped())));
                        if (const QString note = noteUnderHeading(heading); !note.isEmpty()) {
                            form->addRow(new QLabel(QStringLiteral("<i>%1</i>").arg(note.toHtmlEscaped())));
                            notes_.append(note);
                        }
                    }
                }
                if (const QString note = noteBefore(row.python); !note.isEmpty()) {
                    form->addRow(new QLabel(QStringLiteral("<i>%1</i>").arg(note.toHtmlEscaped())));
                    notes_.append(note);
                }
            }
            row.form = form;

            const bool asked =
                row.label.endsWith(QLatin1Char(':')); // a label beside the control, not the control's own text
            if (!row.built) {
                ++missing;
                QWidget *shown = nullptr;
                if (row.kind == QLatin1String("bool") && !asked) {
                    shown = new QCheckBox(row.label);
                    form->addRow(shown);
                } else {
                    auto *label = new QLabel(row.label);
                    label->setEnabled(false);
                    if (row.kind == QLatin1String("bool")) {
                        shown = new QCheckBox;
                    } else {
                        auto *edit = new QLineEdit;
                        edit->setPlaceholderText(tr("not built yet"));
                        shown = edit;
                    }
                    form->addRow(label, shown);
                }
                shown->setEnabled(false);
                row.editor = row.field = shown;
                continue;
            }

            const vsg::EventSetting setting = byName.value(row.native);
            row.kind = text(setting.kind);
            row.original = text(setting.value);
            // What the row is for, as the Python window says it, then what this app does with it in its own words
            // (they differ in places: another tool, another folder); the app's words alone where the Python tip
            // would mislead here, and where the Python window has none.
            QString tip = row.pythonTip.isEmpty() || tipIsNativeOnly(row.python)
                              ? text(setting.help)
                              : row.pythonTip + QLatin1String("\n\n") + tr("In this app: %1").arg(text(setting.help));
            tip += QLatin1String("\n\n") +
                   tr("Default: %1").arg(setting.default_value.empty() ? tr("(empty)") : text(setting.default_value));
            if (!setting.least.empty())
                tip += QLatin1Char('\n') + tr("From %1 to %2").arg(text(setting.least), text(setting.most));
            tip += QLatin1Char('\n') + tr("Setting: %1").arg(row.native);

            QWidget *field = nullptr; // what goes into the form
            if (row.native == QLatin1String("analysis.source_separation_model")) {
                // a list of the separation models the app knows, as the Python window has one; filled when the
                // engine has listed the models (setModels). Until then: the model that is set.
                auto *box = new QComboBox;
                box->setProperty("byData", true);
                box->addItem(row.original, row.original);
                modelCombo_ = box;
                row.editor = field = box;
            } else if (const QStringList list = numberList(row.python); !list.isEmpty()) {
                auto *box = new QComboBox;
                box->addItems(list);
                if (box->findText(row.original) < 0) box->addItem(row.original); // a value of the file's own
                box->setCurrentText(row.original);
                row.editor = field = box;
            } else if (row.native == QLatin1String("ocr.font_name")) {
                // a list of the fonts folder's fonts, each drawn in itself, as the Python window has it; filled
                // when the engine has listed the folder (setFonts). Until then: none, and the font that is set.
                auto *box = new QComboBox;
                box->setProperty("byData", true); // its value is the entry's font name, not the entry's text
                box->setItemDelegate(new QStyledItemDelegate(box));
                box->addItem(tr("(none)"), QString());
                if (!row.original.isEmpty()) box->addItem(row.original, row.original);
                box->setCurrentIndex(box->count() - 1);
                fontCombo_ = box;
                row.editor = field = box;
            } else if (row.kind == QLatin1String("bool")) {
                auto *box = new QCheckBox(asked ? QString() : row.label);
                box->setChecked(row.original == QLatin1String("true"));
                row.editor = field = box;
            } else if (row.kind == QLatin1String("choice")) {
                auto *box = new QComboBox;
                for (const std::string &choice : setting.choices) box->addItem(text(choice));
                box->setCurrentText(row.original);
                row.editor = field = box;
            } else if (row.kind == QLatin1String("int")) {
                auto *box = new QSpinBox;
                const bool ranged = !setting.least.empty();
                box->setRange(ranged ? text(setting.least).toInt() : std::numeric_limits<int>::min(),
                              ranged ? text(setting.most).toInt() : std::numeric_limits<int>::max());
                if (row.step >= 1) box->setSingleStep(static_cast<int>(row.step));
                box->setSuffix(row.suffix);
                box->setValue(row.original.toInt());
                row.editor = field = box;
            } else if (row.kind == QLatin1String("number")) {
                // A number box with arrows, as the Python window has. It shows
                // as many decimals as the Python box, and never fewer than
                // the value, its default or its range are written with: the
                // box must not round a value just by showing it.
                auto *box = new QDoubleSpinBox;
                for (const std::string &written : {setting.value, setting.default_value, setting.least, setting.most})
                    row.decimals = std::max(row.decimals, decimalsOf(text(written)));
                row.decimals = std::max(row.decimals, 1);
                box->setDecimals(row.decimals);
                const bool ranged = !setting.least.empty();
                box->setRange(ranged ? text(setting.least).toDouble() : -1e12,
                              ranged ? text(setting.most).toDouble() : 1e12);
                box->setSingleStep(row.step > 0 ? row.step : std::pow(10.0, -row.decimals));
                box->setSuffix(row.suffix);
                box->setValue(row.original.toDouble());
                row.editor = field = box;
            } else {
                auto *edit = new QLineEdit(row.original);
                // an empty text setting has a meaning of its own (a default place, the program on PATH): the help says
                // which
                if (setting.default_value.empty()) edit->setPlaceholderText(tr("(empty: see the tip)"));
                row.editor = field = edit;
                if (const Pick pick = row.kind == QLatin1String("text") ? pickOf(row.native) : Pick::None;
                    pick != Pick::None) {
                    auto *holder = new QWidget;
                    auto *line = new QHBoxLayout(holder);
                    line->setContentsMargins(0, 0, 0, 0);
                    auto *browse = new QPushButton(tr("Browse…"));
                    browse->setAutoDefault(false);
                    line->addWidget(edit, 1);
                    line->addWidget(browse);
                    connect(browse, &QPushButton::clicked, this, [this, edit, pick] {
                        const QString path =
                            pick == Pick::Folder
                                ? QFileDialog::getExistingDirectory(this, tr("Select Folder"), edit->text())
                                : QFileDialog::getOpenFileName(this, tr("Select Program"), edit->text());
                        if (!path.isEmpty()) edit->setText(path);
                    });
                    field = holder;
                }
            }
            row.field = field;
            field->setToolTip(tip);
            row.editor->setToolTip(tip); // the field may be a holder with the control and its Browse button
            if (row.kind == QLatin1String("bool") && !asked) {
                form->addRow(field);
            } else {
                auto *label = new QLabel(row.label);
                label->setToolTip(tip);
                form->addRow(label, field);
            }
            if (auto *ratio = qobject_cast<QDoubleSpinBox *>(row.editor);
                ratio && row.native == QLatin1String("ocr.font_size_ratio")) {
                // what the ratio makes of three picture heights, as it is changed (the engine's rule)
                sizeLine_ = new QLabel;
                sizeLine_->setStyleSheet(QStringLiteral("color: gray; font-size: 11px;"));
                const auto show = [this](double percent) {
                    sizeLine_->setText(tr("480p: %1  |  720p: %2  |  1080p: %3")
                                           .arg(vsg::Engine::ocr_font_size(480, percent))
                                           .arg(vsg::Engine::ocr_font_size(720, percent))
                                           .arg(vsg::Engine::ocr_font_size(1080, percent)));
                };
                connect(ratio, &QDoubleSpinBox::valueChanged, this, show);
                show(ratio->value());
                form->addRow(QString(), sizeLine_);
            }
        }
        addButtons();
        column->addStretch();

        const QString said =
            python == 0    ? tr("These settings are the native app's own; the Python window has no such tab.")
            : missing == 0 ? tr("All %1 settings of this tab are here.").arg(python)
            : missing == python
                ? tr("None of the %1 settings of this tab is built yet.").arg(python)
                : tr("%1 of the %2 settings of this tab are not built yet (greyed out).").arg(missing).arg(python);
        summary->setText(said);
        summaries_.append(said);
        missingInAll += missing;
        pythonInAll += python;

        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setWidget(page);
        tabs_->addTab(scroll, QString(title).replace(QLatin1Char('&'),
                                                     QLatin1String("&&"))); // an & alone would mark a shortcut letter
        titles_.append(title);
    }

    // the Python window's tooltip on what is not built, so a greyed row still says what it will be
    for (const LayoutRow &python : pythonLayout()) {
        for (Row &row : rows_) {
            if (row.built || row.python != QString::fromUtf8(python.python) || !row.editor) continue;
            const QString tip =
                tr("Not built yet.") +
                (python.tooltip[0] ? QLatin1String("\n\n") + QString::fromUtf8(python.tooltip) : QString());
            row.editor->setToolTip(tip);
        }
    }

    footer_ = new QLabel(
        tr("%1 of the Python app's %2 settings are here; %3 are not built yet; %4 have no use in this app and are "
           "left out. Hover over a row to see what it is.")
            .arg(pythonInAll - missingInAll)
            .arg(pythonInAll + leftOutCount())
            .arg(missingInAll)
            .arg(leftOutCount()));
    footer_->setWordWrap(true);
    layout->addWidget(footer_);

    problem_ = new QLabel;
    problem_->setWordWrap(true);
    problem_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    problem_->setStyleSheet(QStringLiteral("color: #d03030;"));
    problem_->hide();
    layout->addWidget(problem_);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    save_ = buttons->button(QDialogButtonBox::Save);
    connect(save_, &QPushButton::clicked, this, &SettingsDialog::save);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    // rows that depend on what another row is set to follow it
    for (const Row &row : rows_) {
        if (!row.built) continue;
        if (const auto *box = qobject_cast<const QComboBox *>(row.editor))
            connect(box, &QComboBox::currentIndexChanged, this, [this] { applyLinks(); });
        else if (const auto *tick = qobject_cast<const QCheckBox *>(row.editor))
            connect(tick, &QCheckBox::toggled, this, [this] { applyLinks(); });
    }
    applyLinks();
}

QString SettingsDialog::valueOf(const Row &row) const {
    if (!row.built || !row.editor) return {};
    if (const auto *box = qobject_cast<const QCheckBox *>(row.editor))
        return box->isChecked() ? QStringLiteral("true") : QStringLiteral("false");
    if (const auto *box = qobject_cast<const QComboBox *>(row.editor))
        return box->property("byData").toBool() ? box->currentData().toString() : box->currentText();
    if (const auto *box = qobject_cast<const QSpinBox *>(row.editor)) return QString::number(box->value());
    if (const auto *box = qobject_cast<const QDoubleSpinBox *>(row.editor)) {
        // untouched, it is the value as the engine wrote it; changed, the box's number
        const double before = QString::number(row.original.toDouble(), 'f', row.decimals).toDouble();
        return box->value() == before ? row.original : numberText(box->value(), row.decimals);
    }
    if (const auto *edit = qobject_cast<const QLineEdit *>(row.editor)) return edit->text();
    return {};
}

SettingsDialog::Changes SettingsDialog::changes() const {
    Changes out;
    for (const Row &row : rows_)
        if (row.built && valueOf(row) != row.original) out.append({row.native, valueOf(row)});
    return out;
}

void SettingsDialog::stored(const QString &name, const QString &value) {
    for (Row &row : rows_) {
        if (row.native != name) continue;
        row.original = value;
        // (the font list: a font set from the fonts window is shown here at once)
        if (auto *box = qobject_cast<QComboBox *>(row.editor); box && box->property("byData").toBool()) {
            if (box->findData(value) < 0) box->addItem(value, value);
            box->setCurrentIndex(box->findData(value));
        }
    }
}

void SettingsDialog::setModels(const vsg::EventModels &models) {
    if (!modelCombo_) return;
    const QString picked = modelCombo_->currentData().toString();
    const QSignalBlocker quiet(modelCombo_);
    modelCombo_->clear();
    for (const vsg::EventModels::Row &row : models.rows) {
        if (row.id != "separation") continue;
        // a separation model is named by its .yaml file
        for (const vsg::EventModels::File &file : row.files) {
            const QString name = QString::fromStdString(file.name);
            if (!name.endsWith(QLatin1String(".yaml"))) continue;
            modelCombo_->addItem(row.state == "installed" ? name : tr("%1  (not downloaded)").arg(name), name);
        }
    }
    if (!picked.isEmpty() && modelCombo_->findData(picked) < 0)
        modelCombo_->addItem(tr("%1  (not in the app's list)").arg(picked), picked);
    modelCombo_->setCurrentIndex(std::max(0, modelCombo_->findData(picked)));
}

// What the Python window shows, hides and greys by what other rows are set to (its _update_* functions).
void SettingsDialog::applyLinks() {
    const auto row = [this](const char *python) -> Row * {
        for (Row &one : rows_)
            if (one.python == QLatin1String(python)) return &one;
        return nullptr;
    };
    const auto value = [&](const char *python) {
        const Row *found = row(python);
        return found ? valueOf(*found) : QString();
    };
    const auto show = [&](const char *python, bool shown) {
        if (Row *found = row(python); found && found->form && found->field)
            found->form->setRowVisible(found->field, shown);
    };
    const auto enable = [&](const char *python, bool on) {
        Row *found = row(python);
        if (!found || !found->built || !found->field) return;
        found->field->setEnabled(on);
        if (QWidget *label = found->form ? found->form->labelForField(found->field) : nullptr) label->setEnabled(on);
    };
    show("audio_bandlimit_hz", value("filtering_method") == QLatin1String("Low-Pass Filter"));
    const QString mode = value("delay_selection_mode");
    show("first_stable_early_pct", mode == QLatin1String("First Stable"));
    show("early_cluster_early_pct", mode == QLatin1String("Mode (Early Cluster)"));
    show("early_cluster_min_presence_pct", mode == QLatin1String("Mode (Early Cluster)"));
    const bool several = value("multi_correlation_enabled") == QLatin1String("true");
    for (const char *method : {"multi_corr_scc", "multi_corr_gcc_phat", "multi_corr_onset", "multi_corr_gcc_scot",
                               "multi_corr_gcc_whiten", "multi_corr_spectrogram"})
        show(method, several);
    const QString sync = value("subtitle_sync_mode");
    const bool pictures = sync == QLatin1String("video-verified");
    enable("time_based_use_raw_values", sync == QLatin1String("time-based"));
    for (const char *name :
         {"video_verified_backend", "video_verified_cross_check_backend", "video_verified_window_seconds",
          "video_verified_slide_range_seconds", "video_verified_num_positions", "video_verified_batch_size",
          "video_verified_debug_report", "video_verified_frame_audit"})
        enable(name, pictures);
    const QString backend = value("video_verified_backend"), cross = value("video_verified_cross_check_backend");
    enable("video_verified_cross_check_tolerance_frames", pictures && cross != QLatin1String("none"));
    enable("video_verified_hash_size",
           pictures && (backend == QLatin1String("phash") || cross == QLatin1String("phash")));
}

void SettingsDialog::setFonts(const vsg::EventFonts &fonts) {
    if (!fontCombo_) return;
    const QString picked = fontCombo_->currentData().toString();
    const QSignalBlocker quiet(fontCombo_);
    fontCombo_->clear();
    fontCombo_->addItem(tr("(none)"), QString());
    for (const vsg::subtitles::FontChoice &choice : fonts.choices) {
        // each font by the name a style names it by, once: of a font there in several versions the first, which
        // is the newest and the one that is used
        const QString name = QString::fromStdString(choice.libass_name);
        if (choice.path.empty() || name.isEmpty() || fontCombo_->findData(name) >= 0) continue;
        fontCombo_->addItem(name, name);
        const int entry = fontCombo_->count() - 1;
        fontCombo_->setItemData(entry, fontFace(QString::fromStdString(choice.path), 12, fontCombo_->font()),
                                Qt::FontRole);
        fontCombo_->setItemData(entry, QSize(220, 28), Qt::SizeHintRole);
        fontCombo_->setItemData(entry, QString::fromStdString(choice.path), Qt::ToolTipRole);
    }
    if (!picked.isEmpty() && fontCombo_->findData(picked) < 0)
        fontCombo_->addItem(tr("%1  (not in the fonts folder)").arg(picked), picked);
    fontCombo_->setCurrentIndex(std::max(0, fontCombo_->findData(picked)));
}

void SettingsDialog::setBusy(bool busy) {
    busy_ = busy;
    save_->setEnabled(!busy);
    tabs_->setEnabled(!busy);
}

void SettingsDialog::showProblem(const QString &problem) {
    problem_->setText(problem);
    problem_->setVisible(!problem.isEmpty());
}

void SettingsDialog::save() {
    if (busy_) return;
    showProblem(QString());
    const Changes changed = changes();
    if (changed.isEmpty()) {
        accept();
        return;
    }
    Q_EMIT saveRequested(changed);
}

bool SettingsDialog::setValue(const QString &name, const QString &value) {
    for (Row &row : rows_) {
        if (!row.built || row.native != name) continue;
        if (auto *box = qobject_cast<QCheckBox *>(row.editor)) {
            box->setChecked(value == QLatin1String("true"));
        } else if (auto *choice = qobject_cast<QComboBox *>(row.editor)) {
            const bool byData = choice->property("byData").toBool();
            const int entry = byData ? choice->findData(value) : choice->findText(value);
            if (entry < 0) return false; // a user cannot pick what is not in the list
            choice->setCurrentIndex(entry);
        } else if (auto *number = qobject_cast<QSpinBox *>(row.editor)) {
            number->setValue(value.toInt()); // held to the range, as for a user
        } else if (auto *decimal = qobject_cast<QDoubleSpinBox *>(row.editor)) {
            bool isNumber = false;
            const double typed = value.toDouble(&isNumber);
            if (!isNumber) return false; // a number box takes no letters
            decimal->setValue(typed);    // held to the range and to its decimals, as for a user
        } else if (auto *edit = qobject_cast<QLineEdit *>(row.editor)) {
            edit->setText(value);
        } else {
            return false;
        }
        return true;
    }
    return false;
}

bool SettingsDialog::showTab(const QString &title) {
    const qsizetype at = titles_.indexOf(title);
    if (at < 0) return false;
    tabs_->setCurrentIndex(static_cast<int>(at));
    return true;
}

QJsonObject SettingsDialog::state() const {
    QJsonArray tabs;
    for (int i = 0; i < tabs_->count(); ++i) {
        QJsonArray rows;
        for (const Row &row : rows_) {
            if (row.tab != titles_.value(i)) continue;
            rows.append(QJsonObject{
                {QStringLiteral("python"), row.python},
                {QStringLiteral("native"), row.native},
                {QStringLiteral("group"), row.group},
                {QStringLiteral("heading"), row.heading},
                {QStringLiteral("label"), row.label},
                {QStringLiteral("kind"), row.kind},
                {QStringLiteral("built"), row.built},
                {QStringLiteral("enabled"), row.editor && row.editor->isEnabledTo(tabs_)},
                {QStringLiteral("hidden"), row.field && row.field->isHidden()},
                // what the user has in hand: a list to pick from, a number box, a tick box, a box to type into
                {QStringLiteral("control"), qobject_cast<const QComboBox *>(row.editor) ? QStringLiteral("list")
                                            : qobject_cast<const QAbstractSpinBox *>(row.editor)
                                                ? QStringLiteral("number")
                                            : qobject_cast<const QCheckBox *>(row.editor) ? QStringLiteral("tick")
                                                                                          : QStringLiteral("text")},
                {QStringLiteral("value"), valueOf(row)},
                {QStringLiteral("box"), qobject_cast<const QAbstractSpinBox *>(row.editor)
                                            ? QJsonValue(QJsonObject{{QStringLiteral("step"), boxStep(row.editor)},
                                                                     {QStringLiteral("decimals"), row.decimals},
                                                                     {QStringLiteral("suffix"), boxSuffix(row.editor)},
                                                                     {QStringLiteral("shown"), boxText(row.editor)}})
                                            : QJsonValue(QJsonValue::Null)},
                {QStringLiteral("tooltip"), row.editor ? row.editor->toolTip() : QString()}});
            // the font list: what it offers, and which entries are drawn in a font of their own
            if (const auto *box = qobject_cast<const QComboBox *>(row.editor);
                box && box->property("byData").toBool()) {
                QJsonArray offered, drawn;
                for (int e = 0; e < box->count(); ++e) {
                    offered.append(box->itemText(e));
                    if (box->itemData(e, Qt::FontRole).isValid())
                        drawn.append(box->itemData(e, Qt::FontRole).value<QFont>().family());
                }
                QJsonObject last = rows.last().toObject();
                last.insert(QStringLiteral("offered"), offered);
                last.insert(QStringLiteral("drawn_in"), drawn);
                last.insert(QStringLiteral("shown"), box->currentText());
                rows[rows.size() - 1] = last;
            }
            if (sizeLine_ && row.native == QLatin1String("ocr.font_size_ratio")) {
                QJsonObject last = rows.last().toObject();
                last.insert(QStringLiteral("line_below"), sizeLine_->text());
                rows[rows.size() - 1] = last;
            }
        }
        QJsonArray buttons;
        for (const Button &button : buttons_)
            if (button.tab == titles_.value(i))
                buttons.append(QJsonObject{{QStringLiteral("text"), button.text},
                                           {QStringLiteral("group"), button.group},
                                           {QStringLiteral("enabled"), button.button->isEnabledTo(tabs_)},
                                           {QStringLiteral("tooltip"), button.button->toolTip()}});
        tabs.append(QJsonObject{{QStringLiteral("title"), titles_.value(i)},
                                {QStringLiteral("summary"), summaries_.value(i)},
                                {QStringLiteral("rows"), rows},
                                {QStringLiteral("buttons"), buttons}});
    }
    return {{QStringLiteral("tabs"), tabs},
            {QStringLiteral("current_tab"), titles_.value(tabs_->currentIndex())},
            {QStringLiteral("footer"), footer_->text()},
            {QStringLiteral("notes"), QJsonArray::fromStringList(notes_)},
            {QStringLiteral("problem"), problem_->isHidden() ? QString() : problem_->text()},
            {QStringLiteral("busy"), busy_}};
}
