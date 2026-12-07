#include "TrackNamesDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

#include "EngineHost.h"

QPointer<TrackNamesDialog> TrackNamesDialog::current_;

TrackNamesDialog::TrackNamesDialog(TrackNamesLink *link, bool selectMode, bool audio, const QString &initialText,
                                   QWidget *parent)
    : QDialog(parent), link_(link), selectMode_(selectMode), audio_(audio), initialText_(initialText.trimmed()) {
    current_ = this;
    setWindowTitle(selectMode ? (audio ? tr("Select Custom Audio Name") : tr("Select Custom Name"))
                              : tr("Manage Custom Track Names"));
    setMinimumSize(420, 380);

    auto *layout = new QVBoxLayout(this);
    if (!selectMode) {
        // the two lists are looked after in one window
        kind_ = new QComboBox(this);
        kind_->addItem(tr("Names for subtitle tracks"));
        kind_->addItem(tr("Names for audio tracks"));
        kind_->setCurrentIndex(audio ? 1 : 0);
        kind_->setToolTip(tr("Subtitle tracks and audio tracks each have a list of their own."));
        connect(kind_, &QComboBox::currentIndexChanged, this, [this](int index) {
            audio_ = index == 1;
            all_.clear();
            refresh();
            ask(QStringLiteral("list"));
        });
        layout->addWidget(kind_);
    }
    search_ = new QLineEdit(this);
    search_->setPlaceholderText(tr("Search…"));
    search_->setClearButtonEnabled(true);
    connect(search_, &QLineEdit::textChanged, this, [this] { refresh(); });
    layout->addWidget(search_);

    list_ = new QListWidget(this);
    connect(list_, &QListWidget::itemDoubleClicked, this, [this] {
        if (selectMode_) useSelected();
    });
    layout->addWidget(list_);

    auto *edit = new QHBoxLayout;
    auto *addButton = new QPushButton(tr("Add…"), this);
    auto *renameButton = new QPushButton(tr("Rename…"), this);
    auto *removeButton = new QPushButton(tr("Remove"), this);
    connect(addButton, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const QString name =
            QInputDialog::getText(this, tr("Add Custom Name"), tr("Track name:"), QLineEdit::Normal, initialText_, &ok);
        if (ok) add(name);
    });
    connect(renameButton, &QPushButton::clicked, this, [this] {
        const QString old = currentName();
        if (old.isEmpty()) return;
        bool ok = false;
        const QString name =
            QInputDialog::getText(this, tr("Rename Custom Name"), tr("Track name:"), QLineEdit::Normal, old, &ok);
        if (ok) rename(name);
    });
    connect(removeButton, &QPushButton::clicked, this, [this] { remove(); });
    edit->addWidget(addButton);
    edit->addWidget(renameButton);
    edit->addWidget(removeButton);
    edit->addStretch(1);
    layout->addLayout(edit);

    auto *buttons = new QDialogButtonBox(this);
    if (selectMode) {
        QPushButton *use = buttons->addButton(tr("Use Selected"), QDialogButtonBox::AcceptRole);
        use->setDefault(true);
        buttons->addButton(QDialogButtonBox::Cancel);
        connect(buttons, &QDialogButtonBox::accepted, this, [this] { useSelected(); });
    } else {
        buttons->addButton(QDialogButtonBox::Close);
    }
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    // the list is the engine's: asked for now, and shown again whenever it comes
    connect(link_, &TrackNamesLink::arrived, this, [this](const QStringList &names, bool, bool audioList) {
        if (audioList != audio_) return; // the other list's
        all_ = names;
        refresh();
    });
    ask(QStringLiteral("list"));
    search_->setFocus();
}

void TrackNamesDialog::ask(const QString &action, const QString &first, const QString &second) {
    Q_EMIT link_->asked(action, first, second, audio_);
}

QString TrackNamesDialog::currentName() const {
    return list_->currentItem() ? list_->currentItem()->text() : QString();
}

void TrackNamesDialog::refresh() {
    const QString stay = selectNext_.isEmpty() ? currentName() : std::exchange(selectNext_, QString());
    std::vector<std::string> all;
    for (const QString &name : std::as_const(all_)) all.push_back(name.toStdString());
    list_->clear();
    // which names hold what was typed is the engine's rule (without regard to case, as Python compares)
    for (const std::string &name : vsg::setup::find_track_names(all, search_->text().toStdString())) {
        auto *item = new QListWidgetItem(QString::fromStdString(name), list_);
        if (item->text() == stay) list_->setCurrentItem(item);
    }
    if (list_->currentRow() < 0 && list_->count() > 0) list_->setCurrentRow(0);
}

void TrackNamesDialog::add(const QString &name) {
    if (name.trimmed().isEmpty()) return;
    selectNext_ = name.trimmed();
    ask(QStringLiteral("add"), name);
}

void TrackNamesDialog::rename(const QString &name) {
    const QString old = currentName();
    if (old.isEmpty() || name.trimmed().isEmpty()) return;
    selectNext_ = name.trimmed();
    ask(QStringLiteral("rename"), old, name);
}

void TrackNamesDialog::remove() {
    const QString name = currentName();
    if (!name.isEmpty()) ask(QStringLiteral("remove"), name);
}

void TrackNamesDialog::useSelected() {
    const QString name = currentName();
    if (name.isEmpty()) return;
    selected_ = name;
    accept();
}

bool TrackNamesDialog::testStep(const QJsonObject &step) {
    const QString what = step.value(QStringLiteral("do")).toString();
    const QString text = step.value(QStringLiteral("text")).toString();
    if (what == QLatin1String("names-search")) {
        search_->setText(text);
        return true;
    }
    if (what == QLatin1String("names-select")) {
        const QList<QListWidgetItem *> found = list_->findItems(text, Qt::MatchExactly);
        if (found.isEmpty()) return false;
        list_->setCurrentItem(found.first());
        return true;
    }
    // Add and Rename with what would be typed into their prompt
    if (what == QLatin1String("names-add")) {
        add(text);
        return true;
    }
    if (what == QLatin1String("names-rename")) {
        rename(text);
        return true;
    }
    if (what == QLatin1String("names-remove")) {
        remove();
        return true;
    }
    if (what == QLatin1String("names-use")) {
        if (!selectMode_) return false;
        useSelected();
        return true;
    }
    if (what == QLatin1String("names-double-click")) {
        if (!list_->currentItem()) return false;
        Q_EMIT list_->itemDoubleClicked(list_->currentItem());
        return true;
    }
    // which list is looked after: "audio" or "subtitles"
    if (what == QLatin1String("names-kind")) {
        if (!kind_) return false;
        kind_->setCurrentIndex(text == QLatin1String("audio") ? 1 : 0);
        return true;
    }
    if (what == QLatin1String("names-close")) {
        reject();
        return true;
    }
    return false;
}

QJsonObject TrackNamesDialog::state() const {
    QStringList shown;
    for (int i = 0; i < list_->count(); ++i) shown.append(list_->item(i)->text());
    return {{QStringLiteral("title"), windowTitle()},
            {QStringLiteral("search"), search_->text()},
            {QStringLiteral("names"), QJsonArray::fromStringList(shown)},
            {QStringLiteral("current"), currentName()},
            {QStringLiteral("select_mode"), selectMode_},
            {QStringLiteral("audio"), audio_}};
}
