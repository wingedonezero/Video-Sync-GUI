#include "ModelsDialog.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

QPointer<ModelsDialog> ModelsDialog::current_;
bool ModelsDialog::quiet_ = false;

namespace {

QString text(const std::string &s) {
    return QString::fromStdString(s);
}

} // namespace

ModelsDialog::ModelsDialog(ModelsLink *link, QWidget *parent) : QDialog(parent), link_(link) {
    current_ = this;
    setWindowTitle(tr("Models"));
    setMinimumSize(820, 380);
    resize(1000, 420);

    auto *layout = new QVBoxLayout(this);
    auto *description =
        new QLabel(tr("The models the app uses are not part of it: they are fetched once and kept in the app's model "
                      "folders. A fetched file is checked against its published size and checksum, and a large "
                      "download that stops goes on from where it was the next time."),
                   this);
    description->setWordWrap(true);
    layout->addWidget(description);

    table_ = new QTableWidget(this);
    table_->setColumnCount(5);
    table_->setHorizontalHeaderLabels({tr("Model"), tr("Status"), tr("Size"), tr("Used for"), tr("Folder")});
    // the folder, a long path, takes what room is left and is cut in its middle: the status is always in view
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    table_->setTextElideMode(Qt::ElideMiddle);
    table_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    table_->verticalHeader()->setVisible(false);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setWordWrap(false);
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] { setWorking(!action_.isEmpty()); });
    layout->addWidget(table_);

    doing_ = new QLabel(this);
    layout->addWidget(doing_);
    bar_ = new QProgressBar(this);
    bar_->setRange(0, 100);
    bar_->setVisible(false);
    layout->addWidget(bar_);

    auto *buttons = new QHBoxLayout;
    fetchPicked_ = new QPushButton(tr("Download Selected"), this);
    fetchAll_ = new QPushButton(tr("Download All Missing"), this);
    verify_ = new QPushButton(tr("Verify Files"), this);
    stop_ = new QPushButton(tr("Stop"), this);
    refresh_ = new QPushButton(tr("Refresh"), this);
    verify_->setToolTip(tr("Reads every model file and checks it against its published checksum"));
    stop_->setToolTip(tr("Stops the download; what arrived is kept and the download goes on from there next time"));
    connect(fetchPicked_, &QPushButton::clicked, this, [this] { ask(QStringLiteral("fetch"), pickedIds()); });
    connect(fetchAll_, &QPushButton::clicked, this, [this] { ask(QStringLiteral("fetch")); });
    connect(verify_, &QPushButton::clicked, this, [this] { ask(QStringLiteral("verify")); });
    connect(stop_, &QPushButton::clicked, this, [this] { Q_EMIT link_->stopAsked(); });
    connect(refresh_, &QPushButton::clicked, this, [this] { ask(QStringLiteral("list")); });
    buttons->addWidget(fetchPicked_);
    buttons->addWidget(fetchAll_);
    buttons->addWidget(verify_);
    buttons->addWidget(stop_);
    buttons->addStretch(1);
    buttons->addWidget(refresh_);
    layout->addLayout(buttons);

    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::accept);
    layout->addWidget(close);

    connect(link_, &ModelsLink::arrived, this, &ModelsDialog::arrived);
    connect(link_, &ModelsLink::ended, this, &ModelsDialog::ended);
    connect(link_, &ModelsLink::progress, this, [this](const QString &doing, double done) {
        if (action_.isEmpty()) return;
        doing_->setText(doing);
        bar_->setValue(static_cast<int>(done * 100));
        // (a test's: stop a fetch part of the way)
        if (stopAt_ >= 0 && done >= stopAt_ && done < 1) {
            stopAt_ = -1;
            Q_EMIT link_->stopAsked();
        }
    });
    setWorking(false);
    ask(QStringLiteral("list"));
}

QStringList ModelsDialog::pickedIds() const {
    QStringList ids;
    for (int r = 0; r < table_->rowCount() && r < static_cast<int>(models_.rows.size()); ++r)
        if (table_->item(r, 0) && table_->item(r, 0)->isSelected())
            ids.append(text(models_.rows[static_cast<size_t>(r)].id));
    return ids;
}

void ModelsDialog::setWorking(bool working) {
    const bool fetching = working && action_ != QLatin1String("list");
    fetchPicked_->setEnabled(!working && !pickedIds().isEmpty());
    fetchAll_->setEnabled(!working);
    verify_->setEnabled(!working);
    refresh_->setEnabled(!working);
    stop_->setEnabled(fetching);
    bar_->setVisible(fetching);
}

void ModelsDialog::ask(const QString &action, const QStringList &ids) {
    if (!action_.isEmpty()) return;
    if (action == QLatin1String("fetch") && sender() == fetchPicked_ && ids.isEmpty()) return;
    action_ = action;
    if (action != QLatin1String("list")) {
        doing_->setText(action == QLatin1String("verify") ? tr("Checking the files...") : tr("Starting..."));
        bar_->setValue(0);
    }
    setWorking(true);
    Q_EMIT link_->asked(action, ids);
}

void ModelsDialog::arrived(const vsg::EventModels &models) {
    const QStringList picked = pickedIds();
    models_ = models;
    table_->setRowCount(static_cast<int>(models.rows.size()));
    for (int r = 0; r < table_->rowCount(); ++r) {
        const vsg::EventModels::Row &row = models.rows[static_cast<size_t>(r)];
        const QString cells[] = {text(row.title), text(row.said), text(row.size), text(row.use), text(row.folder)};
        // what a row is made of, for whoever points at it
        QString tip = tr("From %1").arg(text(row.source));
        for (const vsg::EventModels::File &file : row.files)
            tip += QStringLiteral("\n%1: %2 (%3 bytes)").arg(text(file.name), text(file.state)).arg(file.bytes);
        for (int c = 0; c < 5; ++c) {
            auto *item = new QTableWidgetItem(cells[c]);
            item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            item->setToolTip(tip);
            if (c == 1)
                item->setForeground(row.state == "installed" ? QColor(0x20, 0x90, 0x40)
                                    : row.state == "missing" ? QColor(Qt::gray)
                                                             : QColor(0xc0, 0x60, 0x00));
            table_->setItem(r, c, item);
            if (picked.contains(text(row.id))) item->setSelected(true);
        }
    }
    table_->resizeRowsToContents();
}

void ModelsDialog::say(bool warning, const QString &title, const QString &message) {
    messages_.append(QJsonArray{warning ? QStringLiteral("warning") : QStringLiteral("information"), title, message});
    if (quiet_) return;
    auto *box = new QMessageBox(warning ? QMessageBox::Warning : QMessageBox::Information, title, message,
                                QMessageBox::Ok, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

void ModelsDialog::ended(const QString &status, const QStringList &errors) {
    const QString action = std::exchange(action_, QString());
    setWorking(false);
    if (action.isEmpty() || action == QLatin1String("list")) {
        if (status != QLatin1String("ok"))
            doing_->setText(errors.isEmpty() ? tr("The models could not be listed.") : errors.last());
        return;
    }
    const bool fetch = action == QLatin1String("fetch");
    if (status == QLatin1String("ok")) {
        doing_->setText(fetch ? tr("Everything asked for is installed.") : tr("Every file is the one its list names."));
        say(false, fetch ? tr("Download Complete") : tr("Files Verified"), doing_->text());
    } else if (status == QLatin1String("cancelled")) {
        doing_->setText(tr("Stopped. What arrived is kept; the download goes on from there next time."));
    } else {
        doing_->setText(fetch ? tr("Not everything could be fetched.")
                              : tr("Not every file is the one its list names."));
        say(true, fetch ? tr("Download Failed") : tr("Files Damaged"),
            errors.isEmpty() ? doing_->text() : errors.join(QStringLiteral("\n\n")));
    }
}

bool ModelsDialog::testStep(const QJsonObject &step) {
    const QString what = step.value(QStringLiteral("do")).toString();
    if (what == QLatin1String("models-select")) {
        table_->clearSelection();
        const QJsonArray ids = step.value(QStringLiteral("ids")).toArray();
        for (const QJsonValue &id : ids) {
            int found = -1;
            for (size_t r = 0; r < models_.rows.size(); ++r)
                if (text(models_.rows[r].id) == id.toString()) found = static_cast<int>(r);
            if (found < 0) return false;
            for (int c = 0; c < table_->columnCount(); ++c) table_->item(found, c)->setSelected(true);
        }
        return true;
    }
    if (what == QLatin1String("models-stop-at")) {
        stopAt_ = step.value(QStringLiteral("done")).toDouble(-1);
        return true;
    }
    if (what == QLatin1String("models-close")) {
        accept();
        return true;
    }
    // the buttons, pressed as a user presses them (one that is off does nothing)
    QPushButton *button = what == QLatin1String("models-download-selected") ? fetchPicked_
                          : what == QLatin1String("models-download-all")    ? fetchAll_
                          : what == QLatin1String("models-verify")          ? verify_
                          : what == QLatin1String("models-stop")            ? stop_
                          : what == QLatin1String("models-refresh")         ? refresh_
                                                                            : nullptr;
    if (!button) return false;
    button->click();
    return true;
}

QJsonObject ModelsDialog::state() const {
    QJsonArray rows;
    for (int r = 0; r < table_->rowCount() && r < static_cast<int>(models_.rows.size()); ++r) {
        QJsonArray cells;
        for (int c = 0; c < 5; ++c) cells.append(table_->item(r, c)->text());
        rows.append(QJsonObject{{QStringLiteral("id"), text(models_.rows[static_cast<size_t>(r)].id)},
                                {QStringLiteral("cells"), cells},
                                {QStringLiteral("tip"), table_->item(r, 0)->toolTip()},
                                {QStringLiteral("selected"), table_->item(r, 0)->isSelected()}});
    }
    return {{QStringLiteral("title"), windowTitle()},
            {QStringLiteral("rows"), rows},
            {QStringLiteral("working"), !action_.isEmpty()},
            {QStringLiteral("doing"), doing_->text()},
            {QStringLiteral("progress"), bar_->value()},
            {QStringLiteral("progress_shown"), !bar_->isHidden()},
            {QStringLiteral("buttons"), QJsonObject{{QStringLiteral("download_selected"), fetchPicked_->isEnabled()},
                                                    {QStringLiteral("download_all"), fetchAll_->isEnabled()},
                                                    {QStringLiteral("verify"), verify_->isEnabled()},
                                                    {QStringLiteral("stop"), stop_->isEnabled()},
                                                    {QStringLiteral("refresh"), refresh_->isEnabled()}}},
            {QStringLiteral("messages"), messages_}};
}
