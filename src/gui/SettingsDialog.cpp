#include "SettingsDialog.h"

#include <limits>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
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

#include "SettingsLayout.h"

namespace {

QString text(const std::string &s) { return QString::fromStdString(s); }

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
        Row made{QString::fromUtf8(row.tab), QString::fromUtf8(row.group), QString::fromUtf8(row.heading), QString::fromUtf8(row.python), {},
                 QString::fromUtf8(row.label), QString::fromUtf8(row.kind), false, nullptr, {}};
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
        extra.append({QString::fromUtf8(place.tab), QString::fromUtf8(place.group), {}, {}, native, QString::fromUtf8(place.label), {}, true, nullptr, {}});
    }
    // a setting nobody gave a place: never out of reach
    for (const QString &native : std::as_const(names))
        if (!placed.contains(native)) extra.append({tr("Other"), {}, {}, {}, native, native + QLatin1Char(':'), {}, true, nullptr, {}});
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

        int missing = 0, python = 0;
        for (Row &row : rows_) {
            if (row.tab != title) continue;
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
                    if (!heading.isEmpty()) form->addRow(new QLabel(QStringLiteral("<b>%1</b>").arg(heading.toHtmlEscaped())));
                }
            }

            const bool asked = row.label.endsWith(QLatin1Char(':')); // a label beside the control, not the control's own text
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
                row.editor = shown;
                continue;
            }

            const vsg::EventSetting setting = byName.value(row.native);
            row.kind = text(setting.kind);
            row.original = text(setting.value);
            QString tip = text(setting.help) + QLatin1String("\n\n") + tr("Default: %1").arg(setting.default_value.empty() ? tr("(empty)") : text(setting.default_value));
            if (!setting.least.empty()) tip += QLatin1Char('\n') + tr("From %1 to %2").arg(text(setting.least), text(setting.most));
            tip += QLatin1Char('\n') + tr("Setting: %1").arg(row.native);

            QWidget *field = nullptr; // what goes into the form
            if (row.kind == QLatin1String("bool")) {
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
                box->setValue(row.original.toInt());
                row.editor = field = box;
            } else {
                auto *edit = new QLineEdit(row.original);
                // an empty text setting has a meaning of its own (a default place, the program on PATH): the help says which
                if (setting.default_value.empty()) edit->setPlaceholderText(tr("(empty: see the tip)"));
                row.editor = field = edit;
                if (const Pick pick = row.kind == QLatin1String("text") ? pickOf(row.native) : Pick::None; pick != Pick::None) {
                    auto *holder = new QWidget;
                    auto *line = new QHBoxLayout(holder);
                    line->setContentsMargins(0, 0, 0, 0);
                    auto *browse = new QPushButton(tr("Browse…"));
                    browse->setAutoDefault(false);
                    line->addWidget(edit, 1);
                    line->addWidget(browse);
                    connect(browse, &QPushButton::clicked, this, [this, edit, pick] {
                        const QString path = pick == Pick::Folder ? QFileDialog::getExistingDirectory(this, tr("Select Folder"), edit->text())
                                                                  : QFileDialog::getOpenFileName(this, tr("Select Program"), edit->text());
                        if (!path.isEmpty()) edit->setText(path);
                    });
                    field = holder;
                }
            }
            field->setToolTip(tip);
            row.editor->setToolTip(tip); // the field may be a holder with the control and its Browse button
            if (row.kind == QLatin1String("bool") && !asked) {
                form->addRow(field);
            } else {
                auto *label = new QLabel(row.label);
                label->setToolTip(tip);
                form->addRow(label, field);
            }
        }
        column->addStretch();

        const QString said = python == 0      ? tr("These settings are the native app's own; the Python window has no such tab.")
                             : missing == 0   ? tr("All %1 settings of this tab are here.").arg(python)
                             : missing == python ? tr("None of the %1 settings of this tab is built yet.").arg(python)
                                              : tr("%1 of the %2 settings of this tab are not built yet (greyed out).").arg(missing).arg(python);
        summary->setText(said);
        summaries_.append(said);
        missingInAll += missing;
        pythonInAll += python;

        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setWidget(page);
        tabs_->addTab(scroll, QString(title).replace(QLatin1Char('&'), QLatin1String("&&"))); // an & alone would mark a shortcut letter
        titles_.append(title);
    }

    // the Python window's tooltip on what is not built, so a greyed row still says what it will be
    for (const LayoutRow &python : pythonLayout()) {
        for (Row &row : rows_) {
            if (row.built || row.python != QString::fromUtf8(python.python) || !row.editor) continue;
            const QString tip = tr("Not built yet.") + (python.tooltip[0] ? QLatin1String("\n\n") + QString::fromUtf8(python.tooltip) : QString());
            row.editor->setToolTip(tip);
        }
    }

    footer_ = new QLabel(tr("%1 of the Python app's %2 settings are here; %3 are not built yet. Hover over a row to see what it is.")
                             .arg(pythonInAll - missingInAll)
                             .arg(pythonInAll)
                             .arg(missingInAll));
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
}

QString SettingsDialog::valueOf(const Row &row) const {
    if (!row.built || !row.editor) return {};
    if (const auto *box = qobject_cast<const QCheckBox *>(row.editor)) return box->isChecked() ? QStringLiteral("true") : QStringLiteral("false");
    if (const auto *box = qobject_cast<const QComboBox *>(row.editor)) return box->currentText();
    if (const auto *box = qobject_cast<const QSpinBox *>(row.editor)) return QString::number(box->value());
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
    for (Row &row : rows_)
        if (row.native == name) row.original = value;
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
            if (choice->findText(value) < 0) return false; // a user cannot pick what is not in the list
            choice->setCurrentText(value);
        } else if (auto *number = qobject_cast<QSpinBox *>(row.editor)) {
            number->setValue(value.toInt()); // held to the range, as for a user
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
            rows.append(QJsonObject{{QStringLiteral("python"), row.python},
                                    {QStringLiteral("native"), row.native},
                                    {QStringLiteral("group"), row.group},
                                    {QStringLiteral("heading"), row.heading},
                                    {QStringLiteral("label"), row.label},
                                    {QStringLiteral("kind"), row.kind},
                                    {QStringLiteral("built"), row.built},
                                    {QStringLiteral("enabled"), row.editor && row.editor->isEnabledTo(tabs_)},
                                    {QStringLiteral("value"), valueOf(row)},
                                    {QStringLiteral("tooltip"), row.editor ? row.editor->toolTip() : QString()}});
        }
        tabs.append(QJsonObject{{QStringLiteral("title"), titles_.value(i)}, {QStringLiteral("summary"), summaries_.value(i)}, {QStringLiteral("rows"), rows}});
    }
    return {{QStringLiteral("tabs"), tabs},
            {QStringLiteral("current_tab"), titles_.value(tabs_->currentIndex())},
            {QStringLiteral("footer"), footer_->text()},
            {QStringLiteral("problem"), problem_->isHidden() ? QString() : problem_->text()},
            {QStringLiteral("busy"), busy_}};
}
