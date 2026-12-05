#include "FontsDialog.h"

#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "FontFaces.h"

QPointer<FontsDialog> FontsDialog::current_;
bool FontsDialog::quiet_ = false;

namespace {

QString text(const std::string &s) {
    return QString::fromStdString(s);
}

int toMove(const vsg::subtitles::LibraryPlan &plan) {
    int n = 0;
    for (const vsg::subtitles::LibraryEntry &font : plan.fonts) n += font.in_place ? 0 : 1;
    return n;
}

} // namespace

FontsDialog::FontsDialog(FontsLink *link, QWidget *parent) : QDialog(parent), link_(link) {
    current_ = this;
    setWindowTitle(tr("Fonts"));
    setMinimumSize(820, 420);
    resize(1040, 620);

    auto *layout = new QVBoxLayout(this);
    auto *description =
        new QLabel(tr("The fonts folder, kept in order: a folder for each family, each file named after its font, "
                      "and a font that is there in several versions with the version in its name, the newest "
                      "first. Drop font files anywhere into the folder and press Tidy Up, or add them here. A "
                      "job keeps the fonts it finds in its sources by itself (a setting)."),
                   this);
    description->setWordWrap(true);
    layout->addWidget(description);
    folder_ = new QLabel(this);
    folder_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(folder_);
    summary_ = new QLabel(this);
    layout->addWidget(summary_);

    tree_ = new QTreeWidget(this);
    tree_->setColumnCount(6);
    tree_->setHeaderLabels({tr("Font"), tr("Style"), tr("Version"), tr("Date"), tr("Glyphs"), tr("Now at")});
    tree_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(5, QHeaderView::Stretch);
    tree_->setTextElideMode(Qt::ElideMiddle);
    tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree_->setUniformRowHeights(true);
    layout->addWidget(tree_, 1);

    // the picked font, drawn: a line of one's own, in the font itself (Qt's drawing: what the font looks like)
    auto *sampleRow = new QHBoxLayout;
    sampleText_ = new QLineEdit(tr("The quick brown fox jumps over the lazy dog. 0123456789 ?!…"), this);
    sampleText_->setToolTip(tr("The text the picked font is shown with"));
    useForOcr_ = new QPushButton(tr("Use as OCR Font"), this);
    useForOcr_->setToolTip(tr("Makes the picked font the one the OCR's subtitle tracks name (the setting \"Default "
                              "Font\" of the OCR tab)"));
    ocrFont_ = new QLabel(this);
    sampleRow->addWidget(new QLabel(tr("Sample:"), this));
    sampleRow->addWidget(sampleText_, 1);
    sampleRow->addWidget(ocrFont_);
    sampleRow->addWidget(useForOcr_);
    layout->addLayout(sampleRow);
    sample_ = new QLabel(this);
    sample_->setMinimumHeight(64);
    sample_->setFrameShape(QFrame::StyledPanel);
    sample_->setMargin(8);
    layout->addWidget(sample_);
    connect(sampleText_, &QLineEdit::textChanged, this, [this] { showSample(); });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this] {
        showSample();
        setWorking(!action_.isEmpty());
    });
    connect(useForOcr_, &QPushButton::clicked, this, [this] {
        const QTreeWidgetItem *item = tree_->currentItem();
        const QString name = item ? item->data(0, Qt::UserRole + 1).toString() : QString();
        if (name.isEmpty() || !action_.isEmpty()) return;
        action_ = QStringLiteral("use");
        said_ = tr("The OCR font is now %1.").arg(name);
        setWorking(true);
        Q_EMIT link_->ocrFontAsked(name);
    });

    doing_ = new QLabel(this);
    doing_->setWordWrap(true);
    layout->addWidget(doing_);

    auto *buttons = new QHBoxLayout;
    tidy_ = new QPushButton(tr("Tidy Up"), this);
    remove_ = new QPushButton(tr("Remove Duplicates…"), this);
    addFiles_ = new QPushButton(tr("Add Fonts…"), this);
    addFolder_ = new QPushButton(tr("Add Folder…"), this);
    rescan_ = new QPushButton(tr("Rescan"), this);
    tidy_->setToolTip(tr("Moves every font to its family's folder under its own name. No file is removed or "
                         "written over."));
    remove_->setToolTip(tr("Removes the files that are byte for byte a font the folder already has (asks first)"));
    addFiles_->setToolTip(tr("Copies font files into the folder: one it has not, or another version of one it has"));
    addFolder_->setToolTip(tr("Copies every font of a folder (and its subfolders) into the fonts folder"));
    rescan_->setToolTip(tr("Reads the fonts folder again"));
    connect(tidy_, &QPushButton::clicked, this, [this] { ask(QStringLiteral("tidy")); });
    connect(remove_, &QPushButton::clicked, this, [this] { removeTwice(false); });
    connect(addFiles_, &QPushButton::clicked, this, [this] {
        const QStringList files = QFileDialog::getOpenFileNames(
            this, tr("Add Fonts"), QString(), tr("Font files (*.ttf *.otf *.ttc *.TTF *.OTF *.TTC);;All files (*)"));
        if (!files.isEmpty()) ask(QStringLiteral("add"), files);
    });
    connect(addFolder_, &QPushButton::clicked, this, [this] {
        const QString folder = QFileDialog::getExistingDirectory(this, tr("Add the Fonts of a Folder"));
        if (!folder.isEmpty()) ask(QStringLiteral("add"), {folder});
    });
    connect(rescan_, &QPushButton::clicked, this, [this] { ask(QStringLiteral("look")); });
    buttons->addWidget(tidy_);
    buttons->addWidget(remove_);
    buttons->addWidget(addFiles_);
    buttons->addWidget(addFolder_);
    buttons->addStretch(1);
    buttons->addWidget(rescan_);
    layout->addLayout(buttons);

    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::accept);
    layout->addWidget(close);

    connect(link_, &FontsLink::arrived, this, &FontsDialog::arrived);
    connect(link_, &FontsLink::ended, this, &FontsDialog::ended);
    connect(link_, &FontsLink::added, this, [this](const vsg::EventFontsAdded &added) {
        int fresh = 0, versions = 0, there = 0, same = 0, unread = 0;
        for (const vsg::subtitles::LibraryAdded &file : added.addition.files) {
            using enum vsg::subtitles::AddOutcome;
            (file.outcome == Added          ? fresh
             : file.outcome == NewVersion   ? versions
             : file.outcome == AlreadyThere ? there
             : file.outcome == SameVersion  ? same
                                            : unread)++;
        }
        said_ = tr("Added %1 font(s), %2 of them another version of one that was there. Left out: %3 already "
                   "there, %4 in a version that was there, %5 not a font that can be read.")
                    .arg(fresh + versions)
                    .arg(versions)
                    .arg(there)
                    .arg(same)
                    .arg(unread);
    });
    setWorking(false);
    ask(QStringLiteral("look"));
}

void FontsDialog::setWorking(bool working) {
    const bool there = library_.there;
    tidy_->setEnabled(!working && there && toMove(library_.plan) > 0);
    remove_->setEnabled(!working && there && !library_.plan.duplicates.empty());
    addFiles_->setEnabled(!working);
    addFolder_->setEnabled(!working);
    rescan_->setEnabled(!working);
    const QTreeWidgetItem *item = tree_->currentItem();
    useForOcr_->setEnabled(!working && item && !item->data(0, Qt::UserRole + 1).toString().isEmpty());
}

void FontsDialog::showSample() {
    const QTreeWidgetItem *item = tree_->currentItem();
    const QString path = item ? item->data(0, Qt::UserRole).toString() : QString();
    if (path.isEmpty()) {
        sample_->setFont(font());
        sample_->setText(tr("Pick a font to see it."));
        sample_->setEnabled(false);
        return;
    }
    bool found = false;
    sample_->setFont(fontFace(path, 22, font(), &found));
    sample_->setText(found ? sampleText_->text() : tr("This font cannot be shown here."));
    sample_->setEnabled(found);
}

void FontsDialog::ask(const QString &action, const QStringList &from) {
    if (!action_.isEmpty()) return;
    action_ = action;
    if (action != QLatin1String("look")) said_.clear();
    setWorking(true);
    Q_EMIT link_->asked(action, from);
}

void FontsDialog::removeTwice(bool sure) {
    const auto &twice = library_.plan.duplicates;
    if (twice.empty() || !action_.isEmpty()) return;
    QString list;
    for (size_t i = 0; i < twice.size() && i < 12; ++i)
        list += QStringLiteral("\n%1\n      the same as %2").arg(text(twice[i].path), text(twice[i].same_as));
    if (twice.size() > 12) list += tr("\n… and %1 more").arg(twice.size() - 12);
    const QString question =
        tr("%1 file(s) are byte for byte a font the folder already has. Remove them? The font each is the same "
           "as stays.\n%2")
            .arg(twice.size())
            .arg(list);
    messages_.append(QJsonArray{QStringLiteral("question"), tr("Remove Duplicates"), question});
    if (!quiet_)
        sure = QMessageBox::question(this, tr("Remove Duplicates"), question, QMessageBox::Yes | QMessageBox::No,
                                     QMessageBox::No) == QMessageBox::Yes;
    if (sure) ask(QStringLiteral("remove"));
}

void FontsDialog::arrived(const vsg::EventFontLibrary &library) {
    library_ = library;
    const vsg::subtitles::LibraryPlan &plan = library.plan;
    folder_->setText(library.there ? text(library.folder) : tr("%1 (not there)").arg(text(library.folder)));
    summary_->setText(tr("%1 font(s); %2 not at their place; %3 file(s) there twice; %4 not read")
                          .arg(plan.fonts.size())
                          .arg(toMove(plan))
                          .arg(plan.duplicates.size())
                          .arg(plan.unread.size()));
    const QString picked = tree_->currentItem() ? tree_->currentItem()->data(0, Qt::UserRole).toString() : QString();
    ocrFont_->setText(library.ocr_font.empty() ? tr("OCR font: (none)")
                                               : tr("OCR font: %1").arg(text(library.ocr_font)));
    tree_->clear();
    QTreeWidgetItem *family = nullptr;
    const auto below = [&](const std::string &path) {
        const QString full = text(path), root = text(library.folder) + QLatin1Char('/');
        return full.startsWith(root) ? full.mid(root.size()) : full;
    };
    for (const vsg::subtitles::LibraryEntry &font : plan.fonts) {
        if (!family || family->text(0) != text(font.folder)) {
            family = new QTreeWidgetItem(tree_, {text(font.folder)});
            family->setFirstColumnSpanned(false);
        }
        const vsg::subtitles::FontDetails &d = font.font.details;
        auto *row =
            new QTreeWidgetItem(family, {text(font.name), text(font.style), text(d.version_text), text(d.date),
                                         QString::number(d.glyphs), font.in_place ? QString() : below(font.font.path)});
        row->setToolTip(0, text(font.font.path));
        row->setData(0, Qt::UserRole, text(font.font.path));
        row->setData(0, Qt::UserRole + 1, text(font.font.libass_name));
        row->setFont(0, fontFace(text(font.font.path), 11, tree_->font())); // its name in the font itself
        row->setTextAlignment(4, Qt::AlignRight | Qt::AlignVCenter);
    }
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = tree_->topLevelItem(i);
        item->setText(1, tr("%1 font(s)").arg(item->childCount()));
    }
    if (!plan.duplicates.empty() || !plan.unread.empty()) {
        auto *other = new QTreeWidgetItem(tree_, {tr("Not part of the library")});
        for (const vsg::subtitles::LibraryDuplicate &twice : plan.duplicates)
            new QTreeWidgetItem(
                other,
                {below(twice.path), tr("there twice"), {}, {}, {}, tr("the same as %1").arg(below(twice.same_as))});
        for (const std::string &path : plan.unread)
            new QTreeWidgetItem(other, {below(path), tr("not read"), {}, {}, {}, {}});
    }
    tree_->expandAll();
    // the font that was picked stays picked, where it still is
    for (QTreeWidgetItemIterator it(tree_); *it && !picked.isEmpty(); ++it)
        if ((*it)->data(0, Qt::UserRole).toString() == picked) tree_->setCurrentItem(*it);
    showSample();
}

void FontsDialog::ended(const QString &status, const QStringList &errors) {
    const QString action = std::exchange(action_, QString());
    setWorking(false);
    if (action.isEmpty()) return;
    if (status != QLatin1String("ok")) {
        const QString why =
            errors.isEmpty() ? tr("The fonts folder could not be read.") : errors.join(QStringLiteral("\n\n"));
        doing_->setText(why);
        said_.clear();
        if (action != QLatin1String("look")) {
            messages_.append(QJsonArray{QStringLiteral("warning"), tr("Fonts"), why});
            if (!quiet_) {
                auto *box = new QMessageBox(QMessageBox::Warning, tr("Fonts"), why, QMessageBox::Ok, this);
                box->setAttribute(Qt::WA_DeleteOnClose);
                box->open();
            }
            ask(QStringLiteral("look")); // whatever was done before it failed is shown
        }
        return;
    }
    if (action == QLatin1String("look")) {
        doing_->setText(said_);
        return;
    }
    if (action == QLatin1String("use")) {
        ask(QStringLiteral("look")); // (said_ was set when it was asked)
        return;
    }
    if (action == QLatin1String("tidy") || action == QLatin1String("remove"))
        said_ = action == QLatin1String("remove") ? tr("Tidied: %1 font(s) moved to their places, %2 file(s) removed.")
                                                        .arg(library_.moved)
                                                        .arg(library_.removed)
                                                  : tr("Tidied: %1 font(s) moved to their places.").arg(library_.moved);
    ask(QStringLiteral("look")); // the folder as it is now
}

bool FontsDialog::testStep(const QJsonObject &step) {
    const QString what = step.value(QStringLiteral("do")).toString();
    if (what == QLatin1String("fonts-close")) {
        accept();
        return true;
    }
    if (what == QLatin1String("fonts-select")) { // a font's row, by its place in the folder ("Arial/Arial-BoldMT.ttf")
        const QString place = step.value(QStringLiteral("place")).toString();
        for (QTreeWidgetItemIterator it(tree_); *it; ++it) {
            if (!(*it)->parent() || (*it)->parent()->text(0) + QLatin1Char('/') + (*it)->text(0) != place) continue;
            tree_->setCurrentItem(*it);
            return true;
        }
        return false;
    }
    if (what == QLatin1String("fonts-sample")) {
        sampleText_->setText(step.value(QStringLiteral("text")).toString());
        return true;
    }
    if (what == QLatin1String("fonts-use-for-ocr")) {
        if (!useForOcr_->isEnabled()) return false;
        useForOcr_->click();
        return true;
    }
    if (what == QLatin1String("fonts-add")) { // (the files and folders a user would pick in the file window)
        QStringList from;
        const QJsonArray given = step.value(QStringLiteral("from")).toArray();
        for (const QJsonValue &one : given) from.append(one.toString());
        if (from.isEmpty() || !addFiles_->isEnabled()) return false;
        ask(QStringLiteral("add"), from);
        return true;
    }
    if (what == QLatin1String("fonts-remove-duplicates")) { // (with the answer a user would give the question)
        if (!remove_->isEnabled()) return false;
        removeTwice(step.value(QStringLiteral("sure")).toBool(false));
        return true;
    }
    QPushButton *button = what == QLatin1String("fonts-tidy")     ? tidy_
                          : what == QLatin1String("fonts-rescan") ? rescan_
                                                                  : nullptr;
    if (!button) return false;
    button->click();
    return true;
}

QJsonObject FontsDialog::state() const {
    QJsonArray families;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        const QTreeWidgetItem *family = tree_->topLevelItem(i);
        QJsonArray rows;
        for (int r = 0; r < family->childCount(); ++r) {
            QJsonArray cells;
            for (int c = 0; c < tree_->columnCount(); ++c) cells.append(family->child(r)->text(c));
            rows.append(cells);
        }
        families.append(QJsonObject{{QStringLiteral("family"), family->text(0)}, {QStringLiteral("rows"), rows}});
    }
    return {{QStringLiteral("title"), windowTitle()},
            {QStringLiteral("folder"), folder_->text()},
            {QStringLiteral("summary"), summary_->text()},
            {QStringLiteral("doing"), doing_->text()},
            {QStringLiteral("families"), families},
            {QStringLiteral("working"), !action_.isEmpty()},
            {QStringLiteral("ocr_font"), ocrFont_->text()},
            {QStringLiteral("picked"),
             tree_->currentItem() && tree_->currentItem()->parent()
                 ? tree_->currentItem()->parent()->text(0) + QLatin1Char('/') + tree_->currentItem()->text(0)
                 : QString()},
            {QStringLiteral("sample"), QJsonObject{{QStringLiteral("text"), sample_->text()},
                                                   {QStringLiteral("family"), sample_->font().family()},
                                                   {QStringLiteral("shown"), sample_->isEnabled()}}},
            {QStringLiteral("buttons"), QJsonObject{{QStringLiteral("tidy"), tidy_->isEnabled()},
                                                    {QStringLiteral("remove_duplicates"), remove_->isEnabled()},
                                                    {QStringLiteral("add"), addFiles_->isEnabled()},
                                                    {QStringLiteral("use_for_ocr"), useForOcr_->isEnabled()},
                                                    {QStringLiteral("rescan"), rescan_->isEnabled()}}},
            {QStringLiteral("messages"), messages_}};
}
