#include "OcrDictionaryDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>

#include "engine/dictionaries.h"

QPointer<OcrDictionaryDialog> OcrDictionaryDialog::current_;
bool OcrDictionaryDialog::quiet_ = false;

namespace {

QString text(const std::string &s) {
    return QString::fromStdString(s);
}

QJsonObject step(const char *what) {
    return {{QStringLiteral("do"), QString::fromLatin1(what)}};
}

// A cell that is shown, not typed into; grey for what cannot be changed.
QTableWidgetItem *cell(const QString &shown, bool grey = false) {
    auto *item = new QTableWidgetItem(shown);
    item->setFlags(item->flags() & ~Qt::ItemIsEditable);
    if (grey) item->setForeground(Qt::gray);
    return item;
}

} // namespace

OcrDictionaryDialog::OcrDictionaryDialog(DictLink *link, QWidget *parent) : QDialog(parent), link_(link) {
    current_ = this;
    setWindowTitle(tr("OCR Dictionary Editor"));
    setMinimumSize(700, 500);
    resize(800, 600);

    auto *layout = new QVBoxLayout(this);
    auto *description =
        new QLabel(tr("Edit the dictionaries used for OCR text correction. Changes are saved automatically."), this);
    description->setWordWrap(true);
    layout->addWidget(description);

    user_.which = vsg::ocr::PlainList::User;
    user_.key = QStringLiteral("user");
    names_.which = vsg::ocr::PlainList::Names;
    names_.key = QStringLiteral("names");
    tabs_ = new QTabWidget(this);
    tabs_->addTab(buildRules(), tr("Replacements"));
    tabs_->addTab(buildWords(user_), tr("User Dictionary"));
    tabs_->addTab(buildWords(names_), tr("Names"));
    tabs_->addTab(buildSubtitleEdit(), tr("Subtitle Edit"));
    tabs_->addTab(buildRomaji(), tr("Romaji"));
    tabs_->addTab(buildLists(), tr("Word Lists"));
    layout->addWidget(tabs_);

    help_ = new QLabel(this);
    help_->setWordWrap(true);
    help_->setStyleSheet(QStringLiteral("color: gray; font-size: 11px;"));
    connect(tabs_, &QTabWidget::currentChanged, this, &OcrDictionaryDialog::updateHelp);
    updateHelp(0);
    layout->addWidget(help_);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    layout->addWidget(buttons);

    connect(link_, &DictLink::arrived, this, &OcrDictionaryDialog::arrived);
    connect(link_, &DictLink::romajiArrived, this, &OcrDictionaryDialog::romajiArrived);
    connect(link_, &DictLink::romajiProgress, this, [this](const QString &doing, double done) {
        if (!building_) return;
        romajiDoing_->setText(doing);
        if (done < 0) return;
        romajiBar_->setRange(0, 100);
        romajiBar_->setValue(static_cast<int>(done * 100));
    });
    send({}); // the folder as it is
}

void OcrDictionaryDialog::updateHelp(int tab) {
    static const char *const kHelp[] = {
        "Replacements: Pattern-based corrections for OCR errors. 'Literal' matches exact text, 'Word' matches whole "
        "words only. Import format: pattern|replacement|type|confidence_gated",
        "User Dictionary: Words that won't be flagged as unknown. Add custom words, technical terms, or foreign "
        "words here.",
        "Names: Proper names (characters, places) that won't be flagged. Useful for anime/movie character names, "
        "romaji, etc.",
        "Subtitle Edit: Use dictionary files from Subtitle Edit. Download from GitHub and place in the subtitleedit "
        "folder. Includes OCR fixes, names, word splitting, and more.",
        "Romaji: Japanese words in romanized form from JMdict. Click 'Build Dictionary' to download and generate "
        "~200k words. Prevents words like 'arigatou', 'sugoi' from being flagged.",
        "Word Lists: Configure behavior for all word lists. Set which lists validate words, protect from fixes, or "
        "accept as fix results. Use the buttons to reorder priority.",
    };
    help_->setText(tab >= 0 && tab < 6 ? tr(kHelp[tab]) : QString());
}

// ---------------------------------------------------------------- the tabs

QWidget *OcrDictionaryDialog::buildRules() {
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);

    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Show:"), page));
    rulesFilter_ = new QComboBox(page);
    rulesFilter_->addItem(tr("User Rules"), QStringLiteral("user"));
    rulesFilter_->addItem(tr("SE Rules (read-only)"), QStringLiteral("se"));
    rulesFilter_->addItem(tr("All Rules"), QStringLiteral("all"));
    connect(rulesFilter_, &QComboBox::currentIndexChanged, this, [this] { send({}); });
    top->addWidget(rulesFilter_);
    top->addStretch(1);
    rulesCount_ = new QLabel(page);
    top->addWidget(rulesCount_);
    layout->addLayout(top);

    rules_ = new QTableWidget(page);
    rules_->setColumnCount(6);
    rules_->setHorizontalHeaderLabels(
        {tr("Source"), tr("Pattern"), tr("Replacement"), tr("Type"), tr("Conf. Gated"), tr("Description")});
    for (int c = 0; c < 5; ++c) rules_->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    rules_->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
    rules_->setSelectionBehavior(QAbstractItemView::SelectRows);
    rules_->setSelectionMode(QAbstractItemView::SingleSelection);
    connect(rules_, &QTableWidget::itemSelectionChanged, this, &OcrDictionaryDialog::rulePicked);
    layout->addWidget(rules_);

    auto *edit = new QGroupBox(tr("Add/Edit Rule"), page);
    auto *editLayout = new QVBoxLayout(edit);
    auto *form = new QFormLayout;
    pattern_ = new QLineEdit(edit);
    pattern_->setPlaceholderText(tr("e.g., l'm"));
    form->addRow(tr("Pattern:"), pattern_);
    replacement_ = new QLineEdit(edit);
    replacement_->setPlaceholderText(tr("e.g., I'm"));
    form->addRow(tr("Replacement:"), replacement_);
    type_ = new QComboBox(edit);
    type_->addItem(tr("Literal (exact match)"), QStringLiteral("literal"));
    type_->addItem(tr("Word (whole word only)"), QStringLiteral("word"));
    type_->addItem(tr("Word Start"), QStringLiteral("word_start"));
    type_->addItem(tr("Word End"), QStringLiteral("word_end"));
    type_->addItem(tr("Word Middle"), QStringLiteral("word_middle"));
    type_->addItem(tr("Regex"), QStringLiteral("regex"));
    form->addRow(tr("Type:"), type_);
    gated_ = new QCheckBox(tr("Only apply when OCR confidence is low"), edit);
    form->addRow(QString(), gated_);
    description_ = new QLineEdit(edit);
    description_->setPlaceholderText(tr("Optional description"));
    form->addRow(tr("Description:"), description_);
    editLayout->addLayout(form);

    auto *editButtons = new QHBoxLayout;
    auto *add = new QPushButton(tr("Add New"), edit);
    updateRule_ = new QPushButton(tr("Update Selected"), edit);
    deleteRule_ = new QPushButton(tr("Delete Selected"), edit);
    auto *clear = new QPushButton(tr("Clear Form"), edit);
    updateRule_->setEnabled(false);
    deleteRule_->setEnabled(false);
    connect(add, &QPushButton::clicked, this, &OcrDictionaryDialog::addRule);
    connect(updateRule_, &QPushButton::clicked, this, &OcrDictionaryDialog::updateRule);
    connect(deleteRule_, &QPushButton::clicked, this, [this] {
        const int row = rules_->currentRow();
        if (row < 0 || row >= static_cast<int>(shown_.view.rules.rows.size())) return;
        const vsg::ocr::RuleRow &rule = shown_.view.rules.rows[static_cast<size_t>(row)];
        // (one of Subtitle Edit's is answered by the engine: it cannot be deleted)
        if (!rule.user || confirmed(tr("Confirm Delete"),
                                    tr("Delete rule '%1' -> '%2'?").arg(text(rule.pattern), text(rule.replacement))))
            deleteRule();
    });
    connect(clear, &QPushButton::clicked, this, &OcrDictionaryDialog::clearForm);
    editButtons->addWidget(add);
    editButtons->addWidget(updateRule_);
    editButtons->addWidget(deleteRule_);
    editButtons->addWidget(clear);
    editButtons->addStretch(1);
    editLayout->addLayout(editButtons);
    layout->addWidget(edit);

    auto *files = new QHBoxLayout;
    auto *importButton = new QPushButton(tr("Import from File..."), page);
    auto *exportButton = new QPushButton(tr("Export to File..."), page);
    auto *reset = new QPushButton(tr("Reset to Defaults"), page);
    connect(importButton, &QPushButton::clicked, this, [this] {
        const QString file = QFileDialog::getOpenFileName(this, tr("Import Replacement Rules"), QString(),
                                                          tr("Text Files (*.txt);;All Files (*)"));
        if (!file.isEmpty()) importRules(file);
    });
    connect(exportButton, &QPushButton::clicked, this, [this] {
        const QString file =
            QFileDialog::getSaveFileName(this, tr("Export Replacement Rules"), QStringLiteral("replacements.txt"),
                                         tr("Text Files (*.txt);;All Files (*)"));
        if (!file.isEmpty()) exportRules(file);
    });
    connect(reset, &QPushButton::clicked, this, [this] {
        if (confirmed(tr("Reset to Defaults"), tr("This will replace all current rules with the defaults. Continue?")))
            resetRules();
    });
    files->addWidget(importButton);
    files->addWidget(exportButton);
    files->addStretch(1);
    files->addWidget(reset);
    layout->addLayout(files);
    return page;
}

QWidget *OcrDictionaryDialog::buildWords(WordsTab &tab) {
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    WordsTab *self = &tab;

    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Filter:"), page));
    tab.filter = new QLineEdit(page);
    tab.filter->setPlaceholderText(tr("Type to filter..."));
    connect(tab.filter, &QLineEdit::textChanged, this, [this, self] { filterWords(*self); });
    top->addWidget(tab.filter);
    layout->addLayout(top);

    tab.list = new QListWidget(page);
    tab.list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout->addWidget(tab.list);

    auto *adding = new QHBoxLayout;
    tab.add = new QLineEdit(page);
    tab.add->setPlaceholderText(tr("Enter word to add..."));
    auto *add = new QPushButton(tr("Add"), page);
    connect(tab.add, &QLineEdit::returnPressed, this, [this, self] { addWord(*self); });
    connect(add, &QPushButton::clicked, this, [this, self] { addWord(*self); });
    adding->addWidget(tab.add);
    adding->addWidget(add);
    layout->addLayout(adding);

    auto *buttons = new QHBoxLayout;
    auto *remove = new QPushButton(tr("Delete Selected"), page);
    auto *importButton = new QPushButton(tr("Import from File..."), page);
    auto *exportButton = new QPushButton(tr("Export to File..."), page);
    auto *clear = new QPushButton(tr("Clear All"), page);
    connect(remove, &QPushButton::clicked, this, [this, self] {
        // the words picked, in the order the list shows them
        QStringList words;
        for (int i = 0; i < self->list->count(); ++i)
            if (self->list->item(i)->isSelected()) words.append(self->list->item(i)->text());
        if (words.isEmpty()) return;
        if (confirmed(tr("Confirm Delete"), tr("Delete %1 selected word(s)?").arg(words.size())))
            deleteWords(*self, words);
    });
    connect(importButton, &QPushButton::clicked, this, [this, self] {
        const QString file =
            QFileDialog::getOpenFileName(this, tr("Import Words"), QString(), tr("Text Files (*.txt);;All Files (*)"));
        if (!file.isEmpty()) importWords(*self, file);
    });
    connect(exportButton, &QPushButton::clicked, this, [this, self] {
        const QString name =
            self->key == QLatin1String("names") ? QStringLiteral("names.txt") : QStringLiteral("user_dictionary.txt");
        const QString file =
            QFileDialog::getSaveFileName(this, tr("Export Words"), name, tr("Text Files (*.txt);;All Files (*)"));
        if (!file.isEmpty()) exportWords(*self, file);
    });
    connect(clear, &QPushButton::clicked, this, [this, self] {
        if (confirmed(tr("Clear All"), tr("This will delete all words from this dictionary. Continue?")))
            clearWords(*self);
    });
    buttons->addWidget(remove);
    buttons->addWidget(importButton);
    buttons->addWidget(exportButton);
    buttons->addStretch(1);
    buttons->addWidget(clear);
    layout->addLayout(buttons);

    tab.stats = new QLabel(page);
    layout->addWidget(tab.stats);
    return page;
}

QWidget *OcrDictionaryDialog::buildSubtitleEdit() {
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);

    auto *info = new QGroupBox(tr("Subtitle Edit Dictionaries"), page);
    auto *infoLayout = new QVBoxLayout(info);
    auto *infoText =
        new QLabel(tr("Place Subtitle Edit dictionary files in the folder below. Files are loaded automatically "
                      "when OCR processing starts.\n\nDownload files from: "
                      "github.com/SubtitleEdit/subtitleedit/tree/main/Dictionaries"),
                   info);
    infoText->setWordWrap(true);
    infoLayout->addWidget(infoText);
    auto *folder = new QHBoxLayout;
    folder->addWidget(new QLabel(tr("Folder:"), info));
    seFolder_ = new QLineEdit(info);
    seFolder_->setReadOnly(true);
    folder->addWidget(seFolder_);
    auto *open = new QPushButton(tr("Open Folder"), info);
    connect(open, &QPushButton::clicked, this, [this] {
        if (!seFolder_->text().isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(seFolder_->text()));
    });
    folder->addWidget(open);
    infoLayout->addLayout(folder);
    layout->addWidget(info);

    auto *types = new QGroupBox(tr("Dictionary Types"), page);
    auto *typesLayout = new QFormLayout(types);
    const QList<QPair<QString, QString>> kinds = {
        {QStringLiteral("ocr_fix"), tr("OCR Fix Replace List (*_OCRFixReplaceList.xml):")},
        {QStringLiteral("names"), tr("Names (*_names.xml):")},
        {QStringLiteral("no_break"), tr("No Break After List (*_NoBreakAfterList.xml):")},
        {QStringLiteral("spell_words"), tr("Spell Check Words (*_se.xml):")},
        {QStringLiteral("interjections"), tr("Interjections (*_interjections_se.xml):")},
        {QStringLiteral("word_split"), tr("Word Split List (*_WordSplitList.txt):")}};
    for (const auto &[kind, label] : kinds) {
        auto *box = new QCheckBox(types);
        connect(box, &QCheckBox::toggled, this, [this, kind = kind](bool on) {
            QJsonObject change = step("se_type");
            change.insert(QStringLiteral("kind"), kind);
            change.insert(QStringLiteral("on"), on);
            send({change});
        });
        typesLayout->addRow(label, box);
        seTypes_.append({kind, box});
    }
    layout->addWidget(types);

    auto *files = new QGroupBox(tr("Available Files"), page);
    auto *filesLayout = new QVBoxLayout(files);
    seFiles_ = new QTableWidget(files);
    seFiles_->setColumnCount(3);
    seFiles_->setHorizontalHeaderLabels({tr("File"), tr("Type"), tr("Status")});
    seFiles_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    seFiles_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    seFiles_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    seFiles_->setSelectionBehavior(QAbstractItemView::SelectRows);
    filesLayout->addWidget(seFiles_);
    auto *refreshRow = new QHBoxLayout;
    auto *refresh = new QPushButton(tr("Refresh Available Files"), files);
    connect(refresh, &QPushButton::clicked, this, [this] { send({}); });
    refreshRow->addWidget(refresh);
    refreshRow->addStretch(1);
    filesLayout->addLayout(refreshRow);
    layout->addWidget(files);

    seStats_ = new QLabel(page);
    layout->addWidget(seStats_);
    return page;
}

QWidget *OcrDictionaryDialog::buildRomaji() {
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);

    auto *info = new QGroupBox(tr("Romaji Dictionary"), page);
    auto *infoLayout = new QVBoxLayout(info);
    auto *infoText = new QLabel(
        tr("The romaji dictionary contains Japanese words in romanized form (e.g., 'arigatou', 'sugoi', 'kawaii'). "
           "This prevents valid Japanese words from being flagged as unknown by the OCR spell checker.\n\n"
           "Click 'Build Dictionary' to download JMdict (Japanese-English dictionary) and extract all word readings "
           "converted to romaji. This is a one-time setup that downloads ~10MB and generates ~200,000 words.\n\n"
           "Note: By default, romaji words validate as 'known' but are NOT accepted as OCR fix results. This "
           "prevents the spell checker from incorrectly 'fixing' words to romaji. Configure this in the Word Lists "
           "tab."),
        info);
    infoText->setWordWrap(true);
    infoLayout->addWidget(infoText);
    layout->addWidget(info);

    auto *status = new QGroupBox(tr("Dictionary Status"), page);
    auto *statusLayout = new QFormLayout(status);
    romajiStatus_ = new QLabel(tr("Not loaded"), status);
    statusLayout->addRow(tr("Status:"), romajiStatus_);
    romajiWords_ = new QLabel(QStringLiteral("0"), status);
    statusLayout->addRow(tr("Word Count:"), romajiWords_);
    // (a label that wraps gets too little height in a form's row and is cut off: the path is one line in a
    // box that scrolls, the rule line below it is short enough for one line)
    romajiPath_ = new QLineEdit(QStringLiteral("-"), status);
    romajiPath_->setReadOnly(true);
    romajiPath_->setFrame(false);
    romajiPath_->setStyleSheet(QStringLiteral("background: transparent;"));
    statusLayout->addRow(tr("Dictionary File:"), romajiPath_);
    romajiCache_ = new QLabel(QStringLiteral("-"), status);
    statusLayout->addRow(tr("JMdict Cache:"), romajiCache_);
    romajiConfig_ = new QLabel(QStringLiteral("-"), status);
    statusLayout->addRow(tr("Validation Config:"), romajiConfig_);
    layout->addWidget(status);

    romajiProgressBox_ = new QGroupBox(tr("Build Progress"), page);
    auto *progressLayout = new QVBoxLayout(romajiProgressBox_);
    romajiDoing_ = new QLabel(tr("Ready"), romajiProgressBox_);
    progressLayout->addWidget(romajiDoing_);
    romajiBar_ = new QProgressBar(romajiProgressBox_);
    romajiBar_->setRange(0, 0);
    progressLayout->addWidget(romajiBar_);
    romajiProgressBox_->setVisible(false);
    layout->addWidget(romajiProgressBox_);

    auto *buttons = new QHBoxLayout;
    romajiBuild_ = new QPushButton(tr("Build Dictionary (Download JMdict)"), page);
    connect(romajiBuild_, &QPushButton::clicked, this, [this] { buildRomajiList(QStringLiteral("build")); });
    buttons->addWidget(romajiBuild_);
    romajiRebuild_ = new QPushButton(tr("Rebuild"), page);
    romajiRebuild_->setToolTip(tr("Download the JMdict file again and rebuild from scratch"));
    connect(romajiRebuild_, &QPushButton::clicked, this, [this] {
        if (confirmed(tr("Rebuild Dictionary"),
                      tr("This will download the JMdict file again (~10MB) and rebuild the dictionary from scratch. "
                         "The current dictionary stays until the new one is made.\n\nContinue?")))
            buildRomajiList(QStringLiteral("rebuild"));
    });
    buttons->addWidget(romajiRebuild_);
    buttons->addStretch(1);
    auto *refresh = new QPushButton(tr("Refresh Status"), page);
    connect(refresh, &QPushButton::clicked, this, [this] { send({}); });
    buttons->addWidget(refresh);
    layout->addLayout(buttons);
    layout->addStretch(1);

    auto *source = new QLabel(tr("Data source: JMdict/EDICT (Electronic Dictionary Research and Development Group)\n"
                                 "https://www.edrdg.org/jmdict/j_jmdict.html"),
                              page);
    source->setStyleSheet(QStringLiteral("color: gray; font-size: 10px;"));
    layout->addWidget(source);
    return page;
}

QWidget *OcrDictionaryDialog::buildLists() {
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);

    auto *info = new QGroupBox(tr("Word List Configuration"), page);
    auto *infoLayout = new QVBoxLayout(info);
    auto *infoText =
        new QLabel(tr("Configure how each word list is used during OCR processing. Lists are checked in order from "
                      "top to bottom.\n\nFlags:\n"
                      "  - Validates: Words won't be flagged as 'unknown'\n"
                      "  - Protects: Words won't be auto-corrected by fix rules\n"
                      "  - Accept Fix: Words are valid targets for OCR corrections"),
                   info);
    infoText->setWordWrap(true);
    infoLayout->addWidget(infoText);
    layout->addWidget(info);

    auto *box = new QGroupBox(tr("Word Lists (Priority Order)"), page);
    auto *boxLayout = new QVBoxLayout(box);
    lists_ = new QTableWidget(box);
    lists_->setColumnCount(7);
    lists_->setHorizontalHeaderLabels(
        {tr("Order"), tr("Name"), tr("Source"), tr("Words"), tr("Validates"), tr("Protects"), tr("Accept Fix")});
    lists_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    lists_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    lists_->setSelectionBehavior(QAbstractItemView::SelectRows);
    lists_->setSelectionMode(QAbstractItemView::SingleSelection);
    boxLayout->addWidget(lists_);

    auto *buttons = new QHBoxLayout;
    auto *up = new QPushButton(tr("Move Up"), box);
    auto *down = new QPushButton(tr("Move Down"), box);
    auto *reset = new QPushButton(tr("Reset to Defaults"), box);
    auto *refresh = new QPushButton(tr("Refresh"), box);
    connect(up, &QPushButton::clicked, this, [this] { moveList(true); });
    connect(down, &QPushButton::clicked, this, [this] { moveList(false); });
    connect(reset, &QPushButton::clicked, this, [this] {
        if (confirmed(tr("Reset Defaults"), tr("Reset all word list configurations to defaults?\nThis will reset "
                                               "order and all flag settings.")))
            resetLists();
    });
    connect(refresh, &QPushButton::clicked, this, [this] { send({}); });
    buttons->addWidget(up);
    buttons->addWidget(down);
    buttons->addStretch(1);
    buttons->addWidget(reset);
    buttons->addWidget(refresh);
    boxLayout->addLayout(buttons);
    layout->addWidget(box);

    listsStatus_ = new QLabel(page);
    layout->addWidget(listsStatus_);
    return page;
}

// ---------------------------------------------------------------- the engine's answers

void OcrDictionaryDialog::send(const QJsonArray &steps, After after, int row) {
    QJsonObject request{
        {QStringLiteral("show"), QJsonObject{{QStringLiteral("rules"), rulesFilter_->currentData().toString()},
                                             {QStringLiteral("user_filter"), user_.filter->text()},
                                             {QStringLiteral("names_filter"), names_.filter->text()}}}};
    if (!steps.isEmpty()) request.insert(QStringLiteral("steps"), steps);
    waiting_.emplace_back(after, row);
    Q_EMIT link_->asked(QString::fromUtf8(QJsonDocument(request).toJson(QJsonDocument::Compact)));
}

bool OcrDictionaryDialog::confirmed(const QString &title, const QString &question) {
    return QMessageBox::question(this, title, question, QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes;
}

void OcrDictionaryDialog::say(const vsg::ocr::DictMessage &message) {
    messages_.append(QJsonArray{text(message.kind), text(message.title), text(message.text)});
    if (quiet_) return;
    auto *box = new QMessageBox(message.kind == "warning" ? QMessageBox::Warning : QMessageBox::Information,
                                text(message.title), text(message.text), QMessageBox::Ok, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

void OcrDictionaryDialog::arrived(const vsg::EventOcrDictionaries &shown) {
    std::pair<After, int> after{After::Nothing, -1};
    if (!waiting_.empty()) {
        after = waiting_.front();
        waiting_.pop_front();
    }
    shown_ = shown;
    have_ = true;
    bool warned = false;
    for (const auto &answer : shown.answers) {
        for (const vsg::ocr::DictMessage &message : answer) {
            warned = warned || message.kind == "warning";
            say(message);
        }
    }
    fillRules();
    fillWords(user_, shown.view.user);
    fillWords(names_, shown.view.names);
    fillSubtitleEdit();
    fillRomaji(shown.view.romaji);
    fillLists();
    switch (after.first) {
    case After::ClearFormWhenDone:
        if (!warned) clearForm();
        break;
    case After::ClearForm: clearForm(); break;
    case After::ClearAddUser:
        if (!warned) user_.add->clear();
        break;
    case After::ClearAddNames:
        if (!warned) names_.add->clear();
        break;
    case After::SelectList:
        if (after.second >= 0 && after.second < lists_->rowCount()) lists_->selectRow(after.second);
        break;
    case After::Nothing: break;
    }
}

void OcrDictionaryDialog::fillRules() {
    const vsg::ocr::RulesView &view = shown_.view.rules;
    rules_->clearSelection();
    rules_->setRowCount(static_cast<int>(view.rows.size()));
    for (int r = 0; r < rules_->rowCount(); ++r) {
        const vsg::ocr::RuleRow &row = view.rows[static_cast<size_t>(r)];
        const std::string *cells[] = {&row.source, &row.pattern, &row.replacement,
                                      &row.type,   &row.gated,   &row.description};
        for (int c = 0; c < 6; ++c) rules_->setItem(r, c, cell(text(*cells[c]), !row.user));
    }
    rulesCount_->setText(text(view.count));
    updateRule_->setEnabled(false);
    deleteRule_->setEnabled(false);
}

void OcrDictionaryDialog::fillWords(WordsTab &tab, const vsg::ocr::WordsView &words) {
    QStringList picked;
    for (const QListWidgetItem *item : tab.list->selectedItems()) picked.append(item->text());
    tab.list->clear();
    for (size_t i = 0; i < words.words.size(); ++i) {
        if (!words.shown[i]) continue;
        auto *item = new QListWidgetItem(text(words.words[i]), tab.list);
        if (picked.contains(item->text())) item->setSelected(true);
    }
    tab.stats->setText(text(words.stats));
}

void OcrDictionaryDialog::fillSubtitleEdit() {
    const vsg::ocr::SeView &view = shown_.view.se;
    seFolder_->setText(text(view.folder));
    const bool on[] = {view.types.ocr_fix_enabled,     view.types.names_enabled,         view.types.no_break_enabled,
                       view.types.spell_words_enabled, view.types.interjections_enabled, view.types.word_split_enabled};
    for (int i = 0; i < seTypes_.size(); ++i) {
        // (shown, not clicked: nothing is sent)
        const QSignalBlocker blocked(seTypes_[i].second);
        seTypes_[i].second->setChecked(on[i]);
    }
    seFiles_->setRowCount(static_cast<int>(view.files.size()));
    for (int r = 0; r < seFiles_->rowCount(); ++r) {
        const vsg::ocr::SeFileRow &file = view.files[static_cast<size_t>(r)];
        seFiles_->setItem(r, 0, cell(text(file.file)));
        seFiles_->setItem(r, 1, cell(text(file.type)));
        seFiles_->setItem(r, 2, cell(text(file.status), file.status != "Enabled"));
    }
    seStats_->setText(text(view.stats));
}

void OcrDictionaryDialog::fillRomaji(const vsg::ocr::RomajiStatus &status) {
    romajiStatus_->setText(text(status.status));
    romajiStatus_->setStyleSheet(status.state == "ready"   ? QStringLiteral("color: green; font-weight: bold;")
                                 : status.state == "empty" ? QStringLiteral("color: orange;")
                                                           : QStringLiteral("color: gray;"));
    romajiBuild_->setText(text(status.button));
    romajiWords_->setText(text(status.word_count));
    romajiPath_->setText(text(status.list_path));
    romajiPath_->setCursorPosition(0);
    romajiPath_->setToolTip(text(status.list_path));
    romajiCache_->setText(text(status.cache));
    romajiConfig_->setText(text(status.validation));
}

void OcrDictionaryDialog::fillLists() {
    const vsg::ocr::ListsView &view = shown_.view.lists;
    lists_->setRowCount(static_cast<int>(view.rows.size()));
    for (int r = 0; r < lists_->rowCount(); ++r) {
        const vsg::ocr::ListRow &row = view.rows[static_cast<size_t>(r)];
        const std::string *cells[] = {&row.order, &row.name, &row.source, &row.words};
        for (int c = 0; c < 4; ++c) lists_->setItem(r, c, cell(text(*cells[c])));
        const std::pair<const char *, bool> ticks[] = {
            {"validates", row.validates}, {"protects", row.protects}, {"accept", row.accept}};
        for (int c = 0; c < 3; ++c) {
            auto *holder = new QWidget(lists_);
            auto *holderLayout = new QHBoxLayout(holder);
            holderLayout->setAlignment(Qt::AlignCenter);
            holderLayout->setContentsMargins(0, 0, 0, 0);
            auto *box = new QCheckBox(holder);
            box->setChecked(ticks[c].second);
            connect(box, &QCheckBox::toggled, this, [this, r, flag = QString::fromLatin1(ticks[c].first)](bool on) {
                QJsonObject change = step("list_flag");
                change.insert(QStringLiteral("row"), r);
                change.insert(QStringLiteral("flag"), flag);
                change.insert(QStringLiteral("on"), on);
                send({change});
            });
            holderLayout->addWidget(box);
            lists_->setCellWidget(r, 4 + c, holder);
        }
    }
    listsStatus_->setText(text(view.status));
}

// ---------------------------------------------------------------- the Replacements tab

void OcrDictionaryDialog::rulePicked() {
    const int row = rules_->selectionModel()->hasSelection() ? rules_->currentRow() : -1;
    if (row < 0 || row >= static_cast<int>(shown_.view.rules.rows.size())) {
        updateRule_->setEnabled(false);
        deleteRule_->setEnabled(false);
        return;
    }
    // what a picked row puts into the form is the engine's (a rule of Subtitle Edit's as the nearest of our types)
    const vsg::ocr::RuleRow &rule = shown_.view.rules.rows[static_cast<size_t>(row)];
    updateRule_->setEnabled(rule.user);
    deleteRule_->setEnabled(rule.user);
    pattern_->setText(text(rule.form.pattern));
    replacement_->setText(text(rule.form.replacement));
    if (rule.form.type) {
        if (const int at = type_->findData(text(*rule.form.type)); at >= 0) type_->setCurrentIndex(at);
    }
    gated_->setChecked(rule.form.gated);
    description_->setText(text(rule.form.description));
}

void OcrDictionaryDialog::clearForm() {
    pattern_->clear();
    replacement_->clear();
    type_->setCurrentIndex(0);
    gated_->setChecked(false);
    description_->clear();
}

QJsonObject OcrDictionaryDialog::formStep(const QString &what) const {
    return {{QStringLiteral("do"), what},
            {QStringLiteral("pattern"), pattern_->text()},
            {QStringLiteral("replacement"), replacement_->text()},
            {QStringLiteral("type"), type_->currentData().toString()},
            {QStringLiteral("gated"), gated_->isChecked()},
            {QStringLiteral("description"), description_->text()}};
}

void OcrDictionaryDialog::addRule() {
    send({formStep(QStringLiteral("add_rule"))}, After::ClearFormWhenDone);
}

void OcrDictionaryDialog::updateRule() {
    if (!rules_->selectionModel()->hasSelection()) return;
    QJsonObject change = formStep(QStringLiteral("update_rule"));
    change.insert(QStringLiteral("filter"), text(shown_.view.rules.filter));
    change.insert(QStringLiteral("row"), rules_->currentRow());
    send({change});
}

void OcrDictionaryDialog::deleteRule() {
    if (!rules_->selectionModel()->hasSelection()) return;
    QJsonObject change = step("delete_rule");
    change.insert(QStringLiteral("filter"), text(shown_.view.rules.filter));
    change.insert(QStringLiteral("row"), rules_->currentRow());
    send({change}, After::ClearFormWhenDone);
}

void OcrDictionaryDialog::importRules(const QString &file) {
    QJsonObject change = step("import_rules");
    change.insert(QStringLiteral("file"), file);
    send({change});
}

void OcrDictionaryDialog::exportRules(const QString &file) {
    QJsonObject change = step("export_rules");
    change.insert(QStringLiteral("file"), file);
    send({change});
}

void OcrDictionaryDialog::resetRules() {
    send({step("reset_rules")});
}

// ---------------------------------------------------------------- a word list's tab

OcrDictionaryDialog::WordsTab *OcrDictionaryDialog::wordsTab(const QString &key) {
    return key == QLatin1String("names") ? &names_ : key == QLatin1String("user") ? &user_ : nullptr;
}

void OcrDictionaryDialog::filterWords(WordsTab &tab) {
    if (!have_) return;
    // which words a typed text leaves is the engine's rule; the list is small, so it is asked on the spot
    fillWords(tab, vsg::dicts::words_view(shown_.folder, tab.which, tab.filter->text().toStdString()));
}

void OcrDictionaryDialog::addWord(WordsTab &tab) {
    QJsonObject change = step("add_word");
    change.insert(QStringLiteral("list"), tab.key);
    change.insert(QStringLiteral("word"), tab.add->text());
    send({change}, tab.which == vsg::ocr::PlainList::Names ? After::ClearAddNames : After::ClearAddUser);
}

void OcrDictionaryDialog::deleteWords(WordsTab &tab, const QStringList &words) {
    QJsonObject change = step("delete_words");
    change.insert(QStringLiteral("list"), tab.key);
    change.insert(QStringLiteral("words"), QJsonArray::fromStringList(words));
    send({change});
}

void OcrDictionaryDialog::importWords(WordsTab &tab, const QString &file) {
    QJsonObject change = step("import_words");
    change.insert(QStringLiteral("list"), tab.key);
    change.insert(QStringLiteral("file"), file);
    send({change});
}

void OcrDictionaryDialog::exportWords(WordsTab &tab, const QString &file) {
    QJsonObject change = step("export_words");
    change.insert(QStringLiteral("list"), tab.key);
    change.insert(QStringLiteral("file"), file);
    send({change});
}

void OcrDictionaryDialog::clearWords(WordsTab &tab) {
    QJsonObject change = step("clear_words");
    change.insert(QStringLiteral("list"), tab.key);
    send({change});
}

// ---------------------------------------------------------------- the Romaji tab

void OcrDictionaryDialog::buildRomajiList(const QString &action, const QStringList &addresses) {
    if (building_) return;
    building_ = true;
    romajiProgressBox_->setVisible(true);
    romajiDoing_->setText(tr("Starting..."));
    romajiBar_->setRange(0, 0); // (no number yet)
    romajiBuild_->setEnabled(false);
    romajiRebuild_->setEnabled(false);
    Q_EMIT link_->romajiAsked(action, addresses);
}

void OcrDictionaryDialog::romajiArrived(const vsg::EventRomaji &result) {
    if (!building_) return;
    building_ = false;
    romajiProgressBox_->setVisible(false);
    romajiBuild_->setEnabled(true);
    romajiRebuild_->setEnabled(true);
    fillRomaji(result.status);
    say({result.ok ? "information" : "warning", result.ok ? "Build Complete" : "Build Failed", result.message});
    send({}); // the Word Lists tab counts the new list's words
}

// ---------------------------------------------------------------- the Word Lists tab

void OcrDictionaryDialog::moveList(bool up) {
    const int row = lists_->currentRow();
    if (row < 0 || (up ? row == 0 : row + 1 >= lists_->rowCount())) return;
    QJsonObject change = step("move_list");
    change.insert(QStringLiteral("row"), row);
    change.insert(QStringLiteral("up"), up);
    send({change}, After::SelectList, up ? row - 1 : row + 1);
}

void OcrDictionaryDialog::resetLists() {
    send({step("reset_lists")});
}

// ---------------------------------------------------------------- for the tests

bool OcrDictionaryDialog::testStep(const QJsonObject &step) {
    const QString what = step.value(QStringLiteral("do")).toString();
    const QString file = step.value(QStringLiteral("file")).toString();
    WordsTab *words = wordsTab(step.value(QStringLiteral("list")).toString());
    if (what == QLatin1String("dict-tab")) {
        for (int i = 0; i < tabs_->count(); ++i) {
            if (tabs_->tabText(i) != step.value(QStringLiteral("title")).toString()) continue;
            tabs_->setCurrentIndex(i);
            return true;
        }
        return false;
    }
    if (what == QLatin1String("dict-close")) {
        accept();
        return true;
    }
    // --- Replacements ---
    if (what == QLatin1String("dict-rules-filter")) {
        const int at = rulesFilter_->findData(step.value(QStringLiteral("value")).toString());
        if (at < 0) return false;
        if (at == rulesFilter_->currentIndex()) return true;
        rulesFilter_->setCurrentIndex(at);
        return true;
    }
    if (what == QLatin1String("dict-rule-select")) {
        const int row = step.value(QStringLiteral("row")).toInt(-1);
        if (row < 0 || row >= rules_->rowCount()) return false;
        rules_->selectRow(row);
        return true;
    }
    if (what == QLatin1String("dict-rule-form")) {
        // what is typed into the form, each field that is given
        if (step.contains(QStringLiteral("pattern")))
            pattern_->setText(step.value(QStringLiteral("pattern")).toString());
        if (step.contains(QStringLiteral("replacement")))
            replacement_->setText(step.value(QStringLiteral("replacement")).toString());
        if (step.contains(QStringLiteral("type"))) {
            const int at = type_->findData(step.value(QStringLiteral("type")).toString());
            if (at < 0) return false;
            type_->setCurrentIndex(at);
        }
        if (step.contains(QStringLiteral("gated"))) gated_->setChecked(step.value(QStringLiteral("gated")).toBool());
        if (step.contains(QStringLiteral("description")))
            description_->setText(step.value(QStringLiteral("description")).toString());
        return true;
    }
    if (what == QLatin1String("dict-rule-clear")) {
        clearForm();
        return true;
    }
    if (what == QLatin1String("dict-rule-add")) {
        addRule();
        return true;
    }
    // (the two as the buttons do them once the question is answered Yes; a row of Subtitle Edit's, whose buttons
    // are off, is sent all the same: the engine answers that it cannot be changed)
    if (what == QLatin1String("dict-rule-update")) {
        if (!rules_->selectionModel()->hasSelection()) return false;
        updateRule();
        return true;
    }
    if (what == QLatin1String("dict-rule-delete")) {
        if (!rules_->selectionModel()->hasSelection()) return false;
        deleteRule();
        return true;
    }
    if (what == QLatin1String("dict-rules-import")) {
        importRules(file);
        return true;
    }
    if (what == QLatin1String("dict-rules-export")) {
        exportRules(file);
        return true;
    }
    if (what == QLatin1String("dict-rules-reset")) {
        resetRules();
        return true;
    }
    // --- the word lists ---
    if (what.startsWith(QLatin1String("dict-word"))) {
        if (!words) return false;
        if (what == QLatin1String("dict-word-filter")) {
            words->filter->setText(step.value(QStringLiteral("text")).toString());
            return true;
        }
        if (what == QLatin1String("dict-word-add")) {
            words->add->setText(step.value(QStringLiteral("text")).toString());
            addWord(*words);
            return true;
        }
        if (what == QLatin1String("dict-word-select")) {
            words->list->clearSelection();
            const QJsonArray wanted = step.value(QStringLiteral("words")).toArray();
            for (const QJsonValue &word : wanted) {
                const QList<QListWidgetItem *> found = words->list->findItems(word.toString(), Qt::MatchExactly);
                if (found.isEmpty()) return false;
                found.first()->setSelected(true);
            }
            return true;
        }
        if (what == QLatin1String("dict-word-delete")) {
            // the words given, in that order; none given: the ones picked, in the list's order
            QStringList gone;
            if (step.contains(QStringLiteral("words"))) {
                const QJsonArray given = step.value(QStringLiteral("words")).toArray();
                for (const QJsonValue &word : given) gone.append(word.toString());
            } else {
                for (int i = 0; i < words->list->count(); ++i)
                    if (words->list->item(i)->isSelected()) gone.append(words->list->item(i)->text());
            }
            if (gone.isEmpty()) return true; // (the button does nothing)
            deleteWords(*words, gone);
            return true;
        }
        if (what == QLatin1String("dict-words-import")) {
            importWords(*words, file);
            return true;
        }
        if (what == QLatin1String("dict-words-export")) {
            exportWords(*words, file);
            return true;
        }
        if (what == QLatin1String("dict-words-clear")) {
            clearWords(*words);
            return true;
        }
        return false;
    }
    // --- Subtitle Edit ---
    if (what == QLatin1String("dict-se-type")) {
        for (const auto &[kind, box] : seTypes_) {
            if (kind != step.value(QStringLiteral("kind")).toString()) continue;
            box->setChecked(step.value(QStringLiteral("on")).toBool()); // as a click: sent when it changes
            return true;
        }
        return false;
    }
    if (what == QLatin1String("dict-refresh")) {
        send({});
        return true;
    }
    // --- Romaji ---
    if (what == QLatin1String("dict-romaji-build") || what == QLatin1String("dict-romaji-rebuild")) {
        QStringList addresses;
        const QJsonArray given = step.value(QStringLiteral("addresses")).toArray();
        for (const QJsonValue &address : given) addresses.append(address.toString());
        buildRomajiList(what == QLatin1String("dict-romaji-build") ? QStringLiteral("build")
                                                                   : QStringLiteral("rebuild"),
                        addresses);
        return true;
    }
    // --- Word Lists ---
    if (what == QLatin1String("dict-list-flag")) {
        const int row = step.value(QStringLiteral("row")).toInt(-1);
        const QString flag = step.value(QStringLiteral("flag")).toString();
        const int column = flag == QLatin1String("validates")  ? 4
                           : flag == QLatin1String("protects") ? 5
                           : flag == QLatin1String("accept")   ? 6
                                                               : -1;
        if (row < 0 || row >= lists_->rowCount() || column < 0) return false;
        lists_->cellWidget(row, column)
            ->findChild<QCheckBox *>()
            ->setChecked(step.value(QStringLiteral("on")).toBool());
        return true;
    }
    if (what == QLatin1String("dict-list-select")) {
        const int row = step.value(QStringLiteral("row")).toInt(-1);
        if (row < 0 || row >= lists_->rowCount()) return false;
        lists_->selectRow(row);
        return true;
    }
    if (what == QLatin1String("dict-list-up") || what == QLatin1String("dict-list-down")) {
        moveList(what == QLatin1String("dict-list-up"));
        return true;
    }
    if (what == QLatin1String("dict-lists-reset")) {
        resetLists();
        return true;
    }
    return false;
}

QJsonObject OcrDictionaryDialog::state() const {
    QJsonArray rules;
    for (int r = 0; r < rules_->rowCount(); ++r) {
        QJsonArray cells;
        for (int c = 0; c < 6; ++c) cells.append(rules_->item(r, c)->text());
        rules.append(
            QJsonObject{{QStringLiteral("cells"), cells},
                        {QStringLiteral("grey"), rules_->item(r, 0)->foreground().color() == QColor(Qt::gray)}});
    }
    const auto words = [](const WordsTab &tab) {
        QStringList shown, picked;
        for (int i = 0; i < tab.list->count(); ++i) {
            shown.append(tab.list->item(i)->text());
            if (tab.list->item(i)->isSelected()) picked.append(tab.list->item(i)->text());
        }
        return QJsonObject{{QStringLiteral("filter"), tab.filter->text()},
                           {QStringLiteral("words"), QJsonArray::fromStringList(shown)},
                           {QStringLiteral("selected"), QJsonArray::fromStringList(picked)},
                           {QStringLiteral("add"), tab.add->text()},
                           {QStringLiteral("stats"), tab.stats->text()}};
    };
    QJsonObject types;
    for (const auto &[kind, box] : seTypes_) types.insert(kind, box->isChecked());
    QJsonArray files, lists;
    for (int r = 0; r < seFiles_->rowCount(); ++r)
        files.append(
            QJsonArray{seFiles_->item(r, 0)->text(), seFiles_->item(r, 1)->text(), seFiles_->item(r, 2)->text()});
    for (int r = 0; r < lists_->rowCount(); ++r) {
        QJsonArray cells;
        for (int c = 0; c < 4; ++c) cells.append(lists_->item(r, c)->text());
        const auto ticked = [&](int column) {
            return lists_->cellWidget(r, column)->findChild<QCheckBox *>()->isChecked();
        };
        lists.append(QJsonObject{{QStringLiteral("cells"), cells},
                                 {QStringLiteral("validates"), ticked(4)},
                                 {QStringLiteral("protects"), ticked(5)},
                                 {QStringLiteral("accept"), ticked(6)}});
    }
    return {
        {QStringLiteral("title"), windowTitle()},
        {QStringLiteral("tab"), tabs_->tabText(tabs_->currentIndex())},
        {QStringLiteral("tabs"),
         [this] {
             QJsonArray titles;
             for (int i = 0; i < tabs_->count(); ++i) titles.append(tabs_->tabText(i));
             return titles;
         }()},
        {QStringLiteral("help"), help_->text()},
        {QStringLiteral("folder"), text(shown_.folder)},
        {QStringLiteral("rules"),
         QJsonObject{{QStringLiteral("filter"), rulesFilter_->currentData().toString()},
                     {QStringLiteral("count"), rulesCount_->text()},
                     {QStringLiteral("rows"), rules},
                     {QStringLiteral("selected"), rules_->selectionModel()->hasSelection() ? rules_->currentRow() : -1},
                     {QStringLiteral("can_update"), updateRule_->isEnabled()},
                     {QStringLiteral("can_delete"), deleteRule_->isEnabled()},
                     {QStringLiteral("form"), QJsonObject{{QStringLiteral("pattern"), pattern_->text()},
                                                          {QStringLiteral("replacement"), replacement_->text()},
                                                          {QStringLiteral("type"), type_->currentData().toString()},
                                                          {QStringLiteral("gated"), gated_->isChecked()},
                                                          {QStringLiteral("description"), description_->text()}}}}},
        {QStringLiteral("user"), words(user_)},
        {QStringLiteral("names"), words(names_)},
        {QStringLiteral("subtitle_edit"), QJsonObject{{QStringLiteral("folder"), seFolder_->text()},
                                                      {QStringLiteral("types"), types},
                                                      {QStringLiteral("files"), files},
                                                      {QStringLiteral("stats"), seStats_->text()}}},
        {QStringLiteral("romaji"), QJsonObject{{QStringLiteral("status"), romajiStatus_->text()},
                                               {QStringLiteral("style"), romajiStatus_->styleSheet()},
                                               {QStringLiteral("words"), romajiWords_->text()},
                                               {QStringLiteral("path"), romajiPath_->text()},
                                               {QStringLiteral("cache"), romajiCache_->text()},
                                               {QStringLiteral("config"), romajiConfig_->text()},
                                               {QStringLiteral("button"), romajiBuild_->text()},
                                               {QStringLiteral("can_build"), romajiBuild_->isEnabled()},
                                               {QStringLiteral("building"), building_},
                                               {QStringLiteral("doing"), romajiDoing_->text()}}},
        {QStringLiteral("lists"),
         QJsonObject{{QStringLiteral("rows"), lists},
                     {QStringLiteral("selected"), lists_->selectionModel()->hasSelection() ? lists_->currentRow() : -1},
                     {QStringLiteral("status"), listsStatus_->text()}}},
        {QStringLiteral("messages"), messages_}};
}
