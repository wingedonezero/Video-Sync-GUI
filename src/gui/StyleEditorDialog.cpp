#include "StyleEditorDialog.h"

#include "FavoriteColorsDialog.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QRawFont>
#include <QScrollArea>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace {

QString text(const std::string &s) {
    return QString::fromStdString(s);
}

enum Column { C_NUMBER, C_LAYER, C_START, C_END, C_CPS, C_STYLE, C_ACTOR, C_TEXT, C_COUNT };

// the four colours of a style: the control's name in an editor step, and its label
const QList<QPair<QString, const char *>> kColours = {{QStringLiteral("primarycolor"), "Primary:"},
                                                      {QStringLiteral("secondarycolor"), "Secondary:"},
                                                      {QStringLiteral("outlinecolor"), "Outline:"},
                                                      {QStringLiteral("backcolor"), "Shadow:"}};
const QList<QPair<QString, const char *>> kSwitches = {{QStringLiteral("bold"), "Bold:"},
                                                       {QStringLiteral("italic"), "Italic:"},
                                                       {QStringLiteral("underline"), "Underline:"},
                                                       {QStringLiteral("strikeout"), "Strikeout:"}};
const QList<QPair<QString, const char *>> kMargins = {{QStringLiteral("marginl"), "Left:"},
                                                      {QStringLiteral("marginr"), "Right:"},
                                                      {QStringLiteral("marginv"), "Vertical:"}};

// The name a colour's star offers to start with: the colour's own ("Primary", ..., "Back").
QString offeredName(QString key) {
    key.remove(QStringLiteral("color"));
    if (!key.isEmpty()) key[0] = key[0].toUpper();
    return key;
}

} // namespace

QPointer<StyleEditorDialog> StyleEditorDialog::current_;

void PictureView::setPicture(QImage picture) {
    picture_ = std::move(picture);
    update();
}

void PictureView::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);
    if (picture_.isNull()) return;
    const QSize fitted = picture_.size().scaled(size(), Qt::KeepAspectRatio);
    const QRect place((width() - fitted.width()) / 2, (height() - fitted.height()) / 2, fitted.width(),
                      fitted.height());
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(place, picture_);
}

StyleEditorDialog::StyleEditorDialog(const vsg::EventEditTrack &track, PreviewLink *link, QWidget *parent)
    : QDialog(parent), doc_(track.doc), view_(track.view), link_(link), video_(text(track.video)),
      fonts_(text(track.fonts_folder)) {
    current_ = this;
    setWindowTitle(tr("Subtitle Editor"));
    resize(1200, 800);

    auto *layout = new QVBoxLayout(this);
    auto *whole = new QSplitter(Qt::Vertical, this);
    auto *top = new QSplitter(Qt::Horizontal, whole);
    auto *video = new QWidget(top);
    buildVideo(video);
    auto *side = new QWidget(top);
    buildStyles(side);
    top->setSizes({500, 500});

    table_ = new QTableWidget(whole);
    table_->setColumnCount(C_COUNT);
    table_->setHorizontalHeaderLabels(
        {tr("#"), tr("L"), tr("Start"), tr("End"), tr("CPS"), tr("Style"), tr("Actor"), tr("Text")});
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection); // several lines for "Strip Tags"
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->verticalHeader()->setVisible(false);
    for (int column = 0; column < C_TEXT; ++column)
        table_->horizontalHeader()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(C_TEXT, QHeaderView::Stretch);
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] {
        if (const int row = pickedLine(); row >= 0) lineSelected(row);
    });
    whole->setSizes({600, 400});
    layout->addWidget(whole, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    fillTable();
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table_, &QTableWidget::customContextMenuRequested, this, [this](const QPoint &at) { lineMenu(at); });
    for (const vsg::editor::EditorStyle &style : view_.styles) style_->addItem(text(style.style.name));
    if (style_->count() > 0) pickStyle(style_->itemText(0));
    fillForm();
    fillFilter();
    fillFonts();
    fillScript();

    connect(link_, &PreviewLink::fontsArrived, this, &StyleEditorDialog::fontsArrived);
    connect(link_, &PreviewLink::favoritesArrived, this, &StyleEditorDialog::favoritesArrived);
    connect(link_, &PreviewLink::opened, this, &StyleEditorDialog::previewOpened);
    connect(link_, &PreviewLink::shown, this, &StyleEditorDialog::pictureArrived);
    connect(link_, &PreviewLink::failed, this, &StyleEditorDialog::previewFailed);
    showPlace();
    // the video is opened once the window is up (its frames are indexed first when they never were)
    QTimer::singleShot(0, this, [this] {
        Q_EMIT link_->openAsked(video_, fonts_);
        askFonts();
        Q_EMIT link_->favoritesAsked(QStringLiteral("list"), QString(), QString(), QString());
    });
}

StyleEditorDialog::~StyleEditorDialog() {
    for (const int id : faceIds_) QFontDatabase::removeApplicationFont(id);
}

void StyleEditorDialog::buildVideo(QWidget *into) {
    auto *layout = new QVBoxLayout(into);
    layout->setContentsMargins(0, 0, 0, 0);
    picture_ = new PictureView(into);
    picture_->setMinimumSize(320, 180);
    layout->addWidget(picture_, 1);

    auto *controls = new QHBoxLayout;
    play_ = new QPushButton(tr("Play"), into);
    play_->setObjectName(QStringLiteral("editor-play"));
    play_->setFixedWidth(60);
    back_ = new QPushButton(tr("◀"), into);
    back_->setObjectName(QStringLiteral("editor-back"));
    back_->setToolTip(tr("One frame back (Ctrl+Left)"));
    back_->setFixedWidth(32);
    on_ = new QPushButton(tr("▶"), into);
    on_->setObjectName(QStringLiteral("editor-on"));
    on_->setToolTip(tr("One frame on (Ctrl+Right)"));
    on_->setFixedWidth(32);
    slider_ = new QSlider(Qt::Horizontal, into);
    slider_->setRange(0, 0);
    time_ = new QLabel(into);
    time_->setStyleSheet(QStringLiteral("font-family: monospace;"));
    controls->addWidget(play_);
    controls->addWidget(back_);
    controls->addWidget(on_);
    controls->addWidget(slider_, 1);
    controls->addWidget(time_);
    layout->addLayout(controls);
    note_ = new QLabel(tr("Reading the video… (its frames are indexed the first time, which takes a while)"), into);
    note_->setWordWrap(true);
    layout->addWidget(note_);

    connect(play_, &QPushButton::clicked, this, [this] { togglePlay(); });
    connect(back_, &QPushButton::clicked, this, [this] { step(-1); });
    connect(on_, &QPushButton::clicked, this, [this] { step(1); });
    connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Left), this), &QShortcut::activated, this,
            [this] { step(-1); });
    connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Right), this), &QShortcut::activated, this,
            [this] { step(1); });
    // the slider moved by hand (not by the video playing): that frame
    connect(slider_, &QSlider::valueChanged, this, [this](int value) {
        if (filling_) return;
        stopPlaying();
        show(value, false);
    });
}

void StyleEditorDialog::buildStyles(QWidget *into) {
    auto *layout = new QVBoxLayout(into);
    layout->setContentsMargins(0, 0, 0, 0);

    // the panel: Styles, Filtering, Fonts
    auto *panelRow = new QHBoxLayout;
    panelRow->addWidget(new QLabel(tr("Panel:"), into));
    panel_ = new QComboBox(into);
    panel_->addItems({tr("Styles"), tr("Filtering"), tr("Fonts")});
    panelRow->addWidget(panel_, 1);
    layout->addLayout(panelRow);

    auto *scroll = new QScrollArea(into);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *page = new QWidget(scroll);
    auto *column = new QVBoxLayout(page);

    auto *pick = new QHBoxLayout;
    pick->addWidget(new QLabel(tr("Style:"), page));
    style_ = new QComboBox(page);
    pick->addWidget(style_, 1);
    reset_ = new QPushButton(tr("Reset"), page);
    reset_->setToolTip(tr("Reset style to original values"));
    pick->addWidget(reset_);
    column->addLayout(pick);

    auto *actions = new QHBoxLayout;
    resample_ = new QPushButton(tr("Resample..."), page);
    resample_->setToolTip(tr("Rescale subtitle to different resolution"));
    strip_ = new QPushButton(tr("Strip Tags"), page);
    strip_->setToolTip(tr("Remove inline style tags from selected lines"));
    scriptSize_ = new QLabel(page);
    scriptSize_->setStyleSheet(QStringLiteral("color: gray;"));
    actions->addWidget(resample_);
    actions->addWidget(strip_);
    actions->addWidget(scriptSize_);
    actions->addStretch();
    connect(resample_, &QPushButton::clicked, this, &StyleEditorDialog::openResample);
    connect(strip_, &QPushButton::clicked, this, &StyleEditorDialog::stripTags);
    column->addLayout(actions);

    warning_ = new QLabel(page);
    warning_->setStyleSheet(QStringLiteral("color: #E0A800; font-weight: bold;"));
    warning_->setWordWrap(true);
    warning_->setVisible(false);
    column->addWidget(warning_);

    form_ = new QWidget(page);
    auto *groups = new QVBoxLayout(form_);
    groups->setContentsMargins(0, 0, 0, 0);

    auto *font = new QGroupBox(tr("Font"), form_);
    auto *fontRows = new QFormLayout(font);
    fontName_ = new QLineEdit(font);
    fontSize_ = new QDoubleSpinBox(font);
    fontSize_->setRange(1, 500);
    fontRows->addRow(tr("Name:"), fontName_);
    fontRows->addRow(tr("Size:"), fontSize_);
    groups->addWidget(font);

    auto *colours = new QGroupBox(tr("Colors"), form_);
    auto *colourRows = new QFormLayout(colours);
    for (const auto &[key, label] : kColours) {
        auto *row = new QWidget(colours);
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        auto *button = new QPushButton(tr("Pick..."), row);
        auto *save = new QPushButton(QStringLiteral("☆"), row);
        auto *load = new QPushButton(QStringLiteral("▼"), row);
        save->setFixedSize(28, 28);
        load->setFixedSize(28, 28);
        save->setToolTip(tr("Save to favorites"));
        load->setToolTip(tr("Load from favorites"));
        stars_.insert(key, save);
        loads_.insert(key, load);
        connect(save, &QPushButton::clicked, this, [this, name = key] {
            bool ok = false;
            const QString typed =
                QInputDialog::getText(this, tr("Save to Favorites"), tr("Enter a name for this color:"),
                                      QLineEdit::Normal, offeredName(name), &ok);
            if (ok) starColour(name, typed);
        });
        connect(load, &QPushButton::clicked, this, [this, name = key, load] {
            QMenu *menu = favoritesMenuOf(name);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->popup(load->mapToGlobal(load->rect().bottomLeft()));
        });
        rowLayout->addWidget(button, 1);
        rowLayout->addWidget(save);
        rowLayout->addWidget(load);
        colourRows->addRow(tr(label), row);
        colours_.insert(key, button);
        connect(button, &QPushButton::clicked, this, [this, name = key] { pickColour(name); });
    }
    groups->addWidget(colours);

    auto *switches = new QGroupBox(tr("Text Style"), form_);
    auto *switchRows = new QFormLayout(switches);
    for (const auto &[key, label] : kSwitches) {
        auto *box = new QCheckBox(switches);
        switchRows->addRow(tr(label), box);
        switches_.insert(key, box);
        connect(box, &QCheckBox::toggled, this, [this, name = key](bool on) { setControl(name, on); });
    }
    groups->addWidget(switches);

    auto *border = new QGroupBox(tr("Border"), form_);
    auto *borderRows = new QFormLayout(border);
    outline_ = new QDoubleSpinBox(border);
    outline_->setRange(0, 20);
    shadow_ = new QDoubleSpinBox(border);
    shadow_->setRange(0, 20);
    borderRows->addRow(tr("Outline:"), outline_);
    borderRows->addRow(tr("Shadow:"), shadow_);
    groups->addWidget(border);

    auto *margins = new QGroupBox(tr("Margins"), form_);
    auto *marginRows = new QFormLayout(margins);
    for (const auto &[key, label] : kMargins) {
        auto *spin = new QSpinBox(margins);
        spin->setRange(0, 9999);
        marginRows->addRow(tr(label), spin);
        margins_.insert(key, spin);
        connect(spin, &QSpinBox::valueChanged, this, [this, name = key](int value) { setControl(name, value); });
    }
    groups->addWidget(margins);

    column->addWidget(form_);
    column->addStretch();
    scroll->setWidget(page);
    pages_ = new QStackedWidget(into);
    pages_->addWidget(scroll);
    pages_->addWidget(buildFiltering());
    pages_->addWidget(buildFonts());
    layout->addWidget(pages_, 1);
    connect(panel_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index >= 0 && index < pages_->count()) pages_->setCurrentIndex(index);
    });

    connect(style_, &QComboBox::currentTextChanged, this, [this](const QString &name) {
        if (!filling_) pickStyle(name);
    });
    connect(reset_, &QPushButton::clicked, this, [this] {
        if (style_->currentIndex() >= 0) doStep({{QStringLiteral("reset"), style_->currentText()}});
    });
    // a name typed and confirmed (Enter, or the field left)
    connect(fontName_, &QLineEdit::editingFinished, this,
            [this] { setControl(QStringLiteral("fontname"), fontName_->text()); });
    connect(fontSize_, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { setControl(QStringLiteral("fontsize"), value); });
    connect(outline_, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { setControl(QStringLiteral("outline"), value); });
    connect(shadow_, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { setControl(QStringLiteral("shadow"), value); });
}

void StyleEditorDialog::fillTable() {
    filling_ = true;
    table_->setRowCount(static_cast<int>(view_.lines.size()));
    for (int row = 0; row < table_->rowCount(); ++row) {
        const vsg::editor::EditorLine &line = view_.lines[static_cast<size_t>(row)];
        const QStringList cells = {QString::number(line.number),
                                   QString::number(line.layer),
                                   text(line.start),
                                   text(line.end),
                                   text(line.cps.text),
                                   text(line.style),
                                   text(line.actor),
                                   text(line.text)};
        for (int column = 0; column < C_COUNT; ++column) {
            auto *item = new QTableWidgetItem(cells[column]);
            if (column < C_STYLE) item->setTextAlignment(Qt::AlignCenter);
            if (line.comment) item->setForeground(QColor(128, 128, 128));
            table_->setItem(row, column, item);
        }
        table_->item(row, C_CPS)->setBackground(QColor(line.cps.red, line.cps.green, line.cps.blue));
        table_->item(row, C_CPS)->setForeground(QColor(Qt::black));
        table_->item(row, C_CPS)->setToolTip(text(line.cps.tip));
    }
    filling_ = false;
}

void StyleEditorDialog::pickStyle(const QString &name) {
    filling_ = true;
    style_->setCurrentText(name);
    filling_ = false;
    fillForm();
}

void StyleEditorDialog::fillForm() {
    const std::string name = style_->currentText().toStdString();
    const vsg::subtitles::Style *style = nullptr;
    for (const vsg::subtitles::Style &one : doc_.data.styles)
        if (one.name == name) style = &one;
    const auto form = style ? vsg::editor::style_form(*style) : std::nullopt;
    form_->setEnabled(form.has_value());
    reset_->setEnabled(form.has_value());
    if (style && !form)
        say(tr("The style %1 has a colour that is no number: it cannot be edited here.").arg(text(name)));
    if (!form) return;
    filling_ = true;
    fontName_->setText(text(form->fontname));
    fontSize_->setValue(form->fontsize);
    outline_->setValue(form->outline);
    shadow_->setValue(form->shadow);
    switches_[QStringLiteral("bold")]->setChecked(form->bold);
    switches_[QStringLiteral("italic")]->setChecked(form->italic);
    switches_[QStringLiteral("underline")]->setChecked(form->underline);
    switches_[QStringLiteral("strikeout")]->setChecked(form->strikeout);
    margins_[QStringLiteral("marginl")]->setValue(static_cast<int>(form->margin_l));
    margins_[QStringLiteral("marginr")]->setValue(static_cast<int>(form->margin_r));
    margins_[QStringLiteral("marginv")]->setValue(static_cast<int>(form->margin_v));
    const QHash<QString, QString> held = {{QStringLiteral("primarycolor"), text(form->primary)},
                                          {QStringLiteral("secondarycolor"), text(form->secondary)},
                                          {QStringLiteral("outlinecolor"), text(form->outline_color)},
                                          {QStringLiteral("backcolor"), text(form->back)}};
    for (auto it = held.begin(); it != held.end(); ++it) {
        colourValues_[it.key()] = it.value();
        // the button in the colour, without how see-through it is (as the Python tab shows it)
        // (its words in black or white, whichever is read on it)
        const QColor colour(it.value());
        colours_[it.key()]->setStyleSheet(QStringLiteral("background-color: %1; color: %2;")
                                              .arg(colour.name(QColor::HexRgb), colour.lightness() < 128
                                                                                    ? QStringLiteral("white")
                                                                                    : QStringLiteral("black")));
    }
    filling_ = false;
}

void StyleEditorDialog::setControl(const QString &key, const QJsonValue &value) {
    if (filling_ || style_->currentIndex() < 0) return;
    doStep({{QStringLiteral("style"), QJsonArray{style_->currentText(), QJsonObject{{key, value}}}}});
}

void StyleEditorDialog::doStep(const QJsonObject &step) {
    const auto done =
        vsg::editor::apply_editor_step(doc_, QJsonDocument(step).toJson(QJsonDocument::Compact).toStdString());
    if (!done) say(text(done.error().text));
    // what the controls hold is the document's again (a size above what its box takes is what the box made of it)
    fillForm();
    scriptChanged_ = true;
    show(frame_, false);
}

void StyleEditorDialog::pickColour(const QString &key) {
    const QColor picked = QColorDialog::getColor(QColor(colourValues_.value(key, QStringLiteral("#FFFFFFFF"))), this,
                                                 tr("Select Color"), QColorDialog::ShowAlphaChannel);
    if (picked.isValid()) setControl(key, picked.name(QColor::HexArgb));
}

void StyleEditorDialog::starColour(const QString &key, const QString &typed) {
    starAwaited_ = key;
    Q_EMIT link_->favoritesAsked(QStringLiteral("add"), typed, colourValues_.value(key, QStringLiteral("#FFFFFFFF")),
                                 QString());
}

void StyleEditorDialog::favoritesArrived(const vsg::EventFavoriteColors &colors) {
    favorites_ = colors;
    if (!starAwaited_.isEmpty()) {
        // the star is filled once its colour is a favourite (a name of nothing saves none)
        if (colors.changed && stars_.contains(starAwaited_)) stars_[starAwaited_]->setText(QStringLiteral("★"));
        starAwaited_.clear();
    }
}

QMenu *StyleEditorDialog::favoritesMenuOf(const QString &key) {
    auto *menu = new QMenu(this);
    if (favorites_.colors.empty()) {
        menu->addAction(tr("No favorites saved"))->setEnabled(false);
    } else {
        for (const vsg::EventFavoriteColors::One &color : favorites_.colors) {
            QAction *action = menu->addAction(text(color.menu));
            action->setData(text(color.hex));
            connect(action, &QAction::triggered, this,
                    [this, key, hex = text(color.hex)] { setControl(key, hex); }); // as a colour picked
        }
    }
    menu->addSeparator();
    connect(menu->addAction(tr("Manage Favorites...")), &QAction::triggered, this, [this] {
        auto *window = new FavoriteColorsDialog(link_, favorites_, this);
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->open();
    });
    return menu;
}

void StyleEditorDialog::warnFor(int row) {
    const bool tags = row >= 0 && row < static_cast<int>(doc_.data.events.size()) &&
                      vsg::editor::has_override_block(doc_.data.events[static_cast<size_t>(row)].text);
    warning_->setVisible(tags);
    if (!tags) return;
    warning_->setStyleSheet(QStringLiteral("color: #E0A800; font-weight: bold;"));
    warning_->setText(tr("⚠️ This line contains inline style tags. Style edits may not be visible. "
                         "Click 'Strip Tags' to remove them."));
}

QList<int> StyleEditorDialog::selectedLines() const {
    QList<int> rows;
    const QModelIndexList picked = table_->selectionModel()->selectedRows();
    for (const QModelIndex &index : picked) rows.append(index.row());
    std::sort(rows.begin(), rows.end());
    return rows;
}

int StyleEditorDialog::pickedLine() const {
    const QList<int> rows = selectedLines();
    if (rows.isEmpty()) return -1;
    return rows.contains(table_->currentRow()) ? table_->currentRow() : rows.first();
}

void StyleEditorDialog::selectLines(const QList<int> &rows) {
    table_->clearSelection();
    if (rows.isEmpty()) return;
    QItemSelection all;
    for (const int row : rows) all.select(table_->model()->index(row, 0), table_->model()->index(row, C_COUNT - 1));
    table_->setCurrentCell(rows.first(), 0, QItemSelectionModel::NoUpdate);
    table_->selectionModel()->select(all, QItemSelectionModel::ClearAndSelect);
}

void StyleEditorDialog::doEditStep(const QJsonObject &step) {
    const auto done =
        vsg::editor::apply_editor_step(doc_, QJsonDocument(step).toJson(QJsonDocument::Compact).toStdString());
    if (!done) say(text(done.error().text));
    refreshView();
    scriptChanged_ = true;
    show(frame_, false);
}

void StyleEditorDialog::refreshView() {
    // the lines, the styles' line counts and the controls are the document's again; what is selected stays
    const QList<int> rows = selectedLines();
    const int current = table_->currentRow();
    view_ = vsg::editor::editor_view(doc_.data);
    filling_ = true;
    fillTable();
    filling_ = true;
    table_->clearSelection();
    if (!rows.isEmpty()) {
        QItemSelection all;
        for (const int row : rows) all.select(table_->model()->index(row, 0), table_->model()->index(row, C_COUNT - 1));
        table_->setCurrentCell(rows.contains(current) ? current : rows.first(), 0, QItemSelectionModel::NoUpdate);
        table_->selectionModel()->select(all, QItemSelectionModel::ClearAndSelect);
    }
    filling_ = false;
    for (const vsg::editor::EditorStyle &style : view_.styles)
        if (QCheckBox *box = ticks_.value(text(style.style.name)))
            box->setText(tr("%1 (%2 lines)").arg(text(style.style.name)).arg(style.lines));
    fillForm();
    fillFilter();
    fillScript();
    const int row = pickedLine();
    warnFor(row);
    // the picked line's style, in the panel and in bold in the filter's list
    if (row >= 0) {
        const QString style = text(view_.lines[static_cast<size_t>(row)].style);
        if (style_->findText(style) >= 0 && style_->currentText() != style) pickStyle(style);
        for (auto it = ticks_.begin(); it != ticks_.end(); ++it)
            it.value()->setStyleSheet(it.key() == style ? QStringLiteral("font-weight: bold;") : QString());
    }
}

void StyleEditorDialog::fillScript() {
    const auto [width, height] = vsg::editor::script_size(doc_.data);
    const auto [was_width, was_height] = vsg::editor::script_size(doc_.file);
    QString words = width > 0 && height > 0 ? tr("Script: %1x%2").arg(width).arg(height) : tr("Script: no resolution");
    if (doc_.edits.resample)
        words += was_width > 0 && was_height > 0 ? tr(" (resampled from %1x%2)").arg(was_width).arg(was_height)
                                                 : tr(" (resampled)");
    scriptSize_->setText(words);
}

void StyleEditorDialog::stripTags() {
    const QList<int> rows = selectedLines();
    const size_t before = doc_.edits.stripped.size();
    if (!rows.isEmpty()) {
        QJsonArray lines;
        for (const int row : rows) lines.append(row);
        doEditStep({{QStringLiteral("strip-tags"), lines}});
    }
    // what it did, where the note for a line with tags stands
    const auto said =
        vsg::editor::strip_tags_said(static_cast<size_t>(rows.size()), doc_.edits.stripped.size() - before);
    warning_->setText(text(said.text));
    warning_->setStyleSheet(said.done ? QStringLiteral("color: #00AA00; font-weight: bold;")
                                      : QStringLiteral("color: #E0A800; font-weight: bold;"));
    warning_->setVisible(true);
}

void StyleEditorDialog::changeLineStyle(int row, const QString &style) {
    doEditStep({{QStringLiteral("line-style"), QJsonArray{row, style}}});
}

void StyleEditorDialog::openResample() {
    if (resampleWindow_) return;
    const auto [width, height] = vsg::editor::script_size(doc_.data);
    auto *window = new QDialog(this);
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->setWindowTitle(tr("Resample Resolution"));
    auto *layout = new QVBoxLayout(window);

    auto *source = new QGroupBox(tr("Source Resolution (from Script)"), window);
    auto *sourceRows = new QFormLayout(source);
    sourceRows->addRow(tr("Width (X):"), new QLabel(QString::number(width), source));
    sourceRows->addRow(tr("Height (Y):"), new QLabel(QString::number(height), source));
    layout->addWidget(source);

    auto *target = new QGroupBox(tr("Destination Resolution"), window);
    auto *targetRows = new QFormLayout(target);
    resampleX_ = new QSpinBox(target);
    resampleX_->setRange(1, 9999);
    resampleX_->setValue(static_cast<int>(std::clamp<int64_t>(width, 1, 9999)));
    resampleY_ = new QSpinBox(target);
    resampleY_->setRange(1, 9999);
    resampleY_->setValue(static_cast<int>(std::clamp<int64_t>(height, 1, 9999)));
    targetRows->addRow(tr("Width (X):"), resampleX_);
    targetRows->addRow(tr("Height (Y):"), resampleY_);
    // the size of the video's picture, once the preview has it
    fromVideo_ = new QPushButton(tr("From Video"), target);
    fromVideo_->setEnabled(videoWidth_ > 0 && videoHeight_ > 0);
    connect(fromVideo_, &QPushButton::clicked, window, [this] {
        resampleX_->setValue(videoWidth_);
        resampleY_->setValue(videoHeight_);
    });
    targetRows->addRow(fromVideo_);
    layout->addWidget(target);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, window);
    connect(buttons, &QDialogButtonBox::accepted, window, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, window, &QDialog::reject);
    layout->addWidget(buttons);
    connect(window, &QDialog::accepted, this, [this] {
        doEditStep({{QStringLiteral("resample"), QJsonArray{resampleX_->value(), resampleY_->value()}}});
    });
    resampleWindow_ = window;
    window->open();
}

void StyleEditorDialog::lineSelected(int row) {
    if (filling_ || row < 0 || row >= static_cast<int>(view_.lines.size())) return;
    const vsg::editor::EditorLine &line = view_.lines[static_cast<size_t>(row)];
    // the first frame the line is on
    if (!opening_ && !times_.empty()) {
        stopPlaying();
        show(vsg::editor::first_frame_from(times_, static_cast<int64_t>(line.start_ms)), false);
    }
    // its style in the panel
    if (style_->findText(text(line.style)) >= 0 && style_->currentText() != text(line.style))
        pickStyle(text(line.style));
    warnFor(row);
    // ... and in the filter's list, in bold
    for (auto it = ticks_.begin(); it != ticks_.end(); ++it)
        it.value()->setStyleSheet(it.key() == text(line.style) ? QStringLiteral("font-weight: bold;") : QString());
    // the lines that are on screen with it
    highlighted_.clear();
    for (const int64_t other : vsg::editor::overlapping_lines(doc_.data, row))
        highlighted_.append(static_cast<int>(other));
    paintRows();
}

void StyleEditorDialog::paintRows() {
    const bool dark = palette().color(QPalette::Base).lightness() < 128;
    // what the filter drops, and which of those look like signs or songs: shown when their boxes are ticked
    dimmed_.clear();
    flagged_.clear();
    if (previewFilter_->isChecked()) {
        const std::vector<int64_t> kept = vsg::editor::kept_lines(doc_);
        for (int row = 0; row < table_->rowCount(); ++row)
            if (!std::binary_search(kept.begin(), kept.end(), static_cast<int64_t>(row))) dimmed_.append(row);
    }
    if (flagEffects_->isChecked())
        for (const int64_t line : vsg::editor::flagged_lines(doc_)) flagged_.append(static_cast<int>(line));
    for (int row = 0; row < table_->rowCount(); ++row) {
        // a line on screen with the one picked is marked first; else one the filter drops is greyed
        const QBrush colour = highlighted_.contains(row) ? QBrush(dark ? QColor(80, 80, 50) : QColor(255, 243, 176))
                              : dimmed_.contains(row)    ? QBrush(dark ? QColor(60, 60, 60) : QColor(214, 214, 214))
                                                         : QBrush();
        for (int column = 0; column < C_COUNT; ++column)
            if (column != C_CPS) table_->item(row, column)->setBackground(colour);
        const bool flag = flagged_.contains(row);
        table_->item(row, C_NUMBER)->setText(flag ? QStringLiteral("⚠️ %1").arg(row + 1) : QString::number(row + 1));
        table_->item(row, C_NUMBER)
            ->setToolTip(flag ? tr("This excluded line has positioning/effect tags.\nIt may be a sign or karaoke "
                                   "incorrectly styled.\nRight-click to force include if needed.")
                              : QString());
    }
    const qsizetype found = vsg::editor::flagged_lines(doc_).size();
    found_->setText(flagEffects_->isChecked() && found > 0 ? tr("(%1 found)").arg(found) : QString());
    nextFlagged_->setEnabled(flagEffects_->isChecked() && found > 0);
}

// ---------------------------------------------------------------- the Filtering panel

QWidget *StyleEditorDialog::buildFiltering() {
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *page = new QWidget(scroll);
    auto *column = new QVBoxLayout(page);

    auto *about = new QLabel(tr("Configure which styles to include or exclude when generating filtered tracks.\n"
                                "Use 'Include' mode for tracks like 'signs only' or 'songs only'.\n"
                                "Use 'Exclude' mode to remove specific styles."),
                             page);
    about->setWordWrap(true);
    column->addWidget(about);

    auto *mode = new QGroupBox(tr("Filter Mode"), page);
    auto *modeRows = new QVBoxLayout(mode);
    include_ = new QRadioButton(tr("Include selected styles (keep only these)"), mode);
    exclude_ = new QRadioButton(tr("Exclude selected styles (remove these)"), mode);
    modeRows->addWidget(include_);
    modeRows->addWidget(exclude_);
    column->addWidget(mode);

    auto *styles = new QGroupBox(tr("Styles"), page);
    auto *styleRows = new QVBoxLayout(styles);
    auto *all = new QPushButton(tr("Select All"), styles);
    all->setObjectName(QStringLiteral("filter-all"));
    auto *none = new QPushButton(tr("Select None"), styles);
    none->setObjectName(QStringLiteral("filter-none"));
    auto *both = new QHBoxLayout;
    both->addWidget(all);
    both->addWidget(none);
    both->addStretch();
    styleRows->addLayout(both);
    styleBoxes_ = new QVBoxLayout;
    styleBoxes_->setSpacing(4);
    styleRows->addLayout(styleBoxes_);
    for (const vsg::editor::EditorStyle &style : view_.styles) {
        const QString name = text(style.style.name);
        auto *box = new QCheckBox(tr("%1 (%2 lines)").arg(name).arg(style.lines), styles);
        styleBoxes_->addWidget(box);
        ticks_.insert(name, box);
        tickOrder_.append(name);
        connect(box, &QCheckBox::toggled, this, [this] { tickedChanged(); });
    }
    column->addWidget(styles);

    auto *shown = new QFrame(page);
    shown->setFrameShape(QFrame::StyledPanel);
    auto *shownRows = new QVBoxLayout(shown);
    previewFilter_ = new QCheckBox(tr("Preview filter in events table"), shown);
    previewFilter_->setToolTip(tr("Dim events that would be filtered out"));
    shownRows->addWidget(previewFilter_);
    auto *flagRow = new QHBoxLayout;
    flagEffects_ = new QCheckBox(tr("Flag excluded lines with effects"), shown);
    flagEffects_->setToolTip(tr("Show ⚠️ on excluded lines that have positioning, karaoke, or other effect tags.\n"
                                "These may be signs/songs incorrectly styled as dialogue."));
    found_ = new QLabel(shown);
    found_->setStyleSheet(QStringLiteral("color: #ff9900; font-weight: bold;"));
    nextFlagged_ = new QPushButton(tr("Next ▶"), shown);
    nextFlagged_->setToolTip(tr("Jump to next flagged line"));
    nextFlagged_->setEnabled(false);
    flagRow->addWidget(flagEffects_);
    flagRow->addWidget(found_);
    flagRow->addWidget(nextFlagged_);
    flagRow->addStretch();
    shownRows->addLayout(flagRow);
    column->addWidget(shown);

    said_ = new QLabel(page);
    said_->setStyleSheet(QStringLiteral("color: gray;"));
    column->addWidget(said_);
    column->addStretch();
    scroll->setWidget(page);

    connect(include_, &QRadioButton::toggled, this, [this](bool on) {
        if (!filling_)
            doFilterStep({{QStringLiteral("filter-mode"), on ? QStringLiteral("include") : QStringLiteral("exclude")}});
    });
    connect(all, &QPushButton::clicked, this,
            [this] { doFilterStep({{QStringLiteral("filter-styles"), QJsonArray::fromStringList(tickOrder_)}}); });
    connect(none, &QPushButton::clicked, this,
            [this] { doFilterStep({{QStringLiteral("filter-styles"), QJsonArray()}}); });
    connect(previewFilter_, &QCheckBox::toggled, this, [this] { paintRows(); });
    connect(flagEffects_, &QCheckBox::toggled, this, [this] { paintRows(); });
    connect(nextFlagged_, &QPushButton::clicked, this, [this] { nextFlagged(); });
    return scroll;
}

void StyleEditorDialog::tickedChanged() {
    if (filling_) return;
    QJsonArray ticked;
    for (const QString &name : std::as_const(tickOrder_))
        if (ticks_[name]->isChecked()) ticked.append(name);
    doFilterStep({{QStringLiteral("filter-styles"), ticked}});
}

void StyleEditorDialog::doFilterStep(const QJsonObject &step) {
    const auto done =
        vsg::editor::apply_editor_step(doc_, QJsonDocument(step).toJson(QJsonDocument::Compact).toStdString());
    if (!done) say(text(done.error().text));
    fillFilter();
}

void StyleEditorDialog::fillFilter() {
    filling_ = true;
    (doc_.filter.mode == "include" ? include_ : exclude_)->setChecked(true);
    for (auto it = ticks_.begin(); it != ticks_.end(); ++it)
        it.value()->setChecked(std::find(doc_.filter.styles.begin(), doc_.filter.styles.end(),
                                         it.key().toStdString()) != doc_.filter.styles.end());
    filling_ = false;
    said_->setText(text(vsg::editor::filter_said(doc_)));
    paintRows();
}

QMenu *StyleEditorDialog::lineMenuOf(int row) {
    auto *menu = new QMenu(this);
    connect(menu->addAction(tr("Force include (keep)")), &QAction::triggered, this,
            [this, row] { doFilterStep({{QStringLiteral("force-include"), row}}); });
    connect(menu->addAction(tr("Force exclude (remove)")), &QAction::triggered, this,
            [this, row] { doFilterStep({{QStringLiteral("force-exclude"), row}}); });
    connect(menu->addAction(tr("Clear filter override")), &QAction::triggered, this,
            [this, row] { doFilterStep({{QStringLiteral("clear-forced"), row}}); });
    menu->addSeparator();
    connect(menu->addAction(tr("Change style...")), &QAction::triggered, this, [this, row] {
        // the track's styles to pick from, the line's own first
        QStringList names;
        for (int i = 0; i < style_->count(); ++i) names.append(style_->itemText(i));
        if (names.isEmpty()) return;
        const int has = static_cast<int>(names.indexOf(text(view_.lines[static_cast<size_t>(row)].style)));
        bool ok = false;
        const QString style = QInputDialog::getItem(this, tr("Change Style"), tr("Select a new style:"), names,
                                                    std::max(has, 0), false, &ok);
        if (ok && !style.isEmpty()) changeLineStyle(row, style);
    });
    // a line whose tags were stripped can have them back
    QAction *restore = menu->addAction(tr("Restore stripped tags"));
    restore->setEnabled(std::find(doc_.edits.stripped.begin(), doc_.edits.stripped.end(), row) !=
                        doc_.edits.stripped.end());
    connect(restore, &QAction::triggered, this,
            [this, row] { doEditStep({{QStringLiteral("restore-tags"), QJsonArray{row}}}); });
    return menu;
}

void StyleEditorDialog::lineMenu(const QPoint &at) {
    const int row = table_->indexAt(at).row();
    if (row < 0) return;
    table_->selectRow(row);
    QMenu *menu = lineMenuOf(row);
    menu->exec(table_->viewport()->mapToGlobal(at));
    menu->deleteLater();
}

void StyleEditorDialog::nextFlagged() {
    std::vector<int64_t> flagged;
    for (const int row : std::as_const(flagged_)) flagged.push_back(row);
    const int64_t next = vsg::editor::next_flagged(flagged, pickedLine());
    if (next < 0) return;
    table_->selectRow(static_cast<int>(next));
    table_->scrollToItem(table_->item(static_cast<int>(next), C_NUMBER));
}

// ---------------------------------------------------------------- the Fonts panel

QWidget *StyleEditorDialog::buildFonts() {
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *page = new QWidget(scroll);
    auto *column = new QVBoxLayout(page);

    auto *about = new QLabel(tr("Replace fonts used in subtitle styles. Select a replacement font from the dropdown - "
                                "fonts are shown with a preview of their appearance."),
                             page);
    about->setWordWrap(true);
    column->addWidget(about);
    fontFolder_ = new QLabel(tr("Fonts folder: (not set)"), page);
    fontFolder_->setStyleSheet(QStringLiteral("color: #888;"));
    fontFolder_->setWordWrap(true);
    column->addWidget(fontFolder_);

    auto *group = new QGroupBox(tr("Font Replacements"), page);
    auto *rows = new QVBoxLayout(group);
    fontTable_ = new QTableWidget(group);
    fontTable_->setColumnCount(4);
    fontTable_->setHorizontalHeaderLabels({tr("#"), tr("Style"), tr("Original Font"), tr("Replacement")});
    fontTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    fontTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    fontTable_->verticalHeader()->setVisible(false);
    fontTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    fontTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Interactive);
    fontTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Interactive);
    fontTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    fontTable_->setColumnWidth(1, 120);
    fontTable_->setColumnWidth(2, 150);
    rows->addWidget(fontTable_);

    auto *buttons = new QHBoxLayout;
    auto *apply = new QPushButton(tr("Apply Replacements"), group);
    apply->setObjectName(QStringLiteral("fonts-apply"));
    apply->setToolTip(tr("Apply selected font replacements"));
    auto *refresh = new QPushButton(tr("Refresh Fonts"), group);
    refresh->setObjectName(QStringLiteral("fonts-refresh"));
    refresh->setToolTip(tr("Rescan fonts directory"));
    auto *clear = new QPushButton(tr("Clear All"), group);
    clear->setObjectName(QStringLiteral("fonts-clear"));
    clear->setToolTip(tr("Reset all fonts to original"));
    buttons->addWidget(apply);
    buttons->addWidget(refresh);
    buttons->addWidget(clear);
    buttons->addStretch();
    rows->addLayout(buttons);
    column->addWidget(group, 1);
    connect(apply, &QPushButton::clicked, this, &StyleEditorDialog::applyFonts);
    connect(refresh, &QPushButton::clicked, this, &StyleEditorDialog::askFonts);
    connect(clear, &QPushButton::clicked, this, [this] {
        doStep({{QStringLiteral("fonts"), QJsonArray()}});
        fillFonts();
    });

    auto *tip = new QLabel(tr("<i>Tip: Select fonts from the dropdowns, then click 'Apply Replacements' to apply "
                              "them. Select '(none)' to keep the original font.</i>"),
                           page);
    tip->setWordWrap(true);
    tip->setStyleSheet(QStringLiteral("color: gray;"));
    column->addWidget(tip);
    scroll->setWidget(page);
    return scroll;
}

void StyleEditorDialog::askFonts() {
    if (fontsAwaited_) return;
    fontsAwaited_ = true;
    Q_EMIT link_->fontsAsked();
}

void StyleEditorDialog::fontsArrived(const vsg::EventFonts &fonts) {
    fontsAwaited_ = false;
    userFonts_ = fonts.fonts;
    fontFolder_->setText(fonts.there ? tr("Fonts folder: %1").arg(text(fonts.folder)) : tr("Fonts folder: (not set)"));
    // each font given to Qt, so that the lists can show it in its own typeface (Qt's own fonts only: the
    // preview's are libass's)
    for (const vsg::editor::FontFile &font : userFonts_) {
        const QString path = text(font.path);
        if (faces_.contains(path)) continue;
        const int id = QFontDatabase::addApplicationFont(path);
        if (id < 0) continue;
        faceIds_.append(id);
        const QStringList families = QFontDatabase::applicationFontFamilies(id);
        if (families.isEmpty()) continue;
        // the file's own member of its family (its Bold, its Medium): the family alone would draw every member
        // of it alike
        const QRawFont own(path, 11);
        faces_.insert(path, own.isValid() && !own.styleName().isEmpty()
                                ? QFontDatabase::font(families.first(), own.styleName(), 11)
                                : QFont(families.first()));
    }
    fillFonts(); // (a pick that was not applied is gone, as in the Python tab)
}

void StyleEditorDialog::fillFonts() {
    fontRows_ = vsg::editor::font_rows(doc_, userFonts_);
    fontCombos_.clear();
    fontTable_->setRowCount(0);
    fontTable_->setRowCount(static_cast<int>(fontRows_.size()));
    for (size_t at = 0; at < fontRows_.size(); ++at) {
        const vsg::editor::FontRow &row = fontRows_[at];
        const int line = static_cast<int>(at);
        auto *number = new QTableWidgetItem(QString::number(line + 1));
        number->setTextAlignment(Qt::AlignCenter);
        fontTable_->setItem(line, 0, number);
        fontTable_->setItem(line, 1, new QTableWidgetItem(text(row.style)));
        auto *original = new QTableWidgetItem(text(row.original_font));
        original->setForeground(Qt::gray);
        fontTable_->setItem(line, 2, original);

        auto *combo = new QComboBox(fontTable_);
        // a delegate that draws an entry with the entry's own font
        combo->setItemDelegate(new QStyledItemDelegate(combo));
        combo->setMinimumWidth(200);
        combo->view()->setMinimumWidth(300);
        for (const vsg::editor::FontChoice &choice : row.choices) {
            const QString shown = text(choice.shown);
            combo->addItem(shown);
            const int entry = combo->count() - 1;
            QFont face = combo->font();
            if (const auto loaded = faces_.constFind(text(choice.path)); loaded != faces_.constEnd())
                face = *loaded;
            else if (entry > 0)
                face = QFont(shown); // a name in no file of the folder: the machine's font of that name, if any
            face.setPointSize(11);
            combo->setItemData(entry, face, Qt::FontRole);
            combo->setItemData(entry, QSize(200, 28), Qt::SizeHintRole);
        }
        combo->setCurrentIndex(static_cast<int>(row.current));
        connect(combo, &QComboBox::currentIndexChanged, this, [this, at](int index) {
            if (index >= 0 && at < fontRows_.size()) fontRows_[at].current = static_cast<size_t>(index);
        });
        fontTable_->setCellWidget(line, 3, combo);
        fontCombos_.append(combo);
    }
    fontTable_->resizeRowsToContents();
}

void StyleEditorDialog::applyFonts() {
    QJsonArray list;
    for (const auto &one : vsg::editor::picked_fonts(fontRows_)) {
        QJsonObject replacement{{QStringLiteral("style"), text(one.style)},
                                {QStringLiteral("original_font"), text(one.original_font)},
                                {QStringLiteral("new_font_name"), text(one.new_font_name)}};
        if (one.font_file_path) replacement.insert(QStringLiteral("font_file_path"), text(*one.font_file_path));
        list.append(replacement);
    }
    doStep({{QStringLiteral("fonts"), list}});
    fillFonts();
}

void StyleEditorDialog::showPanel(const QString &name) {
    const int index = panel_->findText(name);
    if (index >= 0 && index < pages_->count()) panel_->setCurrentIndex(index);
}

void StyleEditorDialog::say(const QString &words) {
    note_->setText(words);
    note_->setVisible(!words.isEmpty());
}

// ---------------------------------------------------------------- the preview

void StyleEditorDialog::previewOpened(const vsg::EventPreview &preview) {
    opening_ = false;
    times_ = preview.times_ms;
    say(QString());
    filling_ = true;
    slider_->setRange(0, static_cast<int>(std::max<int64_t>(preview.frames - 1, 0)));
    filling_ = false;
    frame_ = 0;
    videoWidth_ = preview.width;
    videoHeight_ = preview.height;
    scriptChanged_ = true;
    show(0, false);
}

void StyleEditorDialog::previewFailed(const QString &why) {
    opening_ = false;
    awaiting_ = false;
    wanted_ = false;
    stopPlaying();
    say(tr("No picture: %1").arg(why));
    showPlace();
}

void StyleEditorDialog::show(qlonglong frame, bool played) {
    if (opening_ || times_.empty()) return;
    wanted_ = true;
    wantedFrame_ = std::clamp<qlonglong>(frame, 0, static_cast<qlonglong>(times_.size()) - 1);
    wantedPlayed_ = played;
    if (!awaiting_) send();
}

void StyleEditorDialog::send() {
    wanted_ = false;
    std::string script;
    const bool withScript = scriptChanged_;
    if (withScript) {
        const auto made = vsg::editor::script_of(doc_);
        if (!made) {
            say(text(made.error().text));
            return;
        }
        script = *made;
        scriptChanged_ = false;
    }
    // the fonts put in styles' places, when they are others than the preview draws with
    const std::vector<std::string> files = vsg::editor::replacement_font_files(doc_);
    const bool withFonts = files != sentFontFiles_;
    QStringList fontFiles;
    for (const std::string &file : files) fontFiles.append(text(file));
    sentFontFiles_ = files;
    awaiting_ = true;
    Q_EMIT link_->showAsked(QString::fromStdString(script), withScript, fontFiles, withFonts, wantedFrame_,
                            wantedPlayed_ && !withScript && !withFonts);
}

void StyleEditorDialog::pictureArrived(const vsg::EventPreviewFrame &frame) {
    awaiting_ = false;
    ++pictures_;
    frame_ = frame.frame;
    picture_->setPicture(QImage(frame.rgb.data(), frame.width, frame.height, frame.width * 3, QImage::Format_RGB888)
                             .copy()); // (the bytes are the event's: the picture keeps its own)
    showPlace();
    if (wanted_)
        send();
    else if (playing_)
        playOn();
}

void StyleEditorDialog::showPlace() {
    const qlonglong last = static_cast<qlonglong>(times_.size()) - 1;
    filling_ = true;
    slider_->setValue(static_cast<int>(frame_));
    filling_ = false;
    const bool there = !opening_ && last >= 0;
    for (QWidget *control : {static_cast<QWidget *>(play_), static_cast<QWidget *>(back_), static_cast<QWidget *>(on_),
                             static_cast<QWidget *>(slider_)})
        control->setEnabled(there);
    if (!there) {
        time_->setText(QStringLiteral("0:00:00.00 / 0:00:00.00"));
        return;
    }
    time_->setText(tr("%1 / %2   Frame %3 / %4")
                       .arg(text(vsg::editor::editor_time(static_cast<double>(times_[static_cast<size_t>(frame_)]))),
                            text(vsg::editor::editor_time(static_cast<double>(times_.back()))))
                       .arg(frame_)
                       .arg(last));
}

void StyleEditorDialog::step(int by) {
    stopPlaying();
    // one frame on is played to (a line keeps its place, as when the video runs); one back is gone to
    show(frame_ + by, by > 0);
}

void StyleEditorDialog::togglePlay() {
    if (playing_) {
        stopPlaying();
        return;
    }
    if (opening_ || times_.empty()) return;
    playing_ = true;
    play_->setText(tr("Pause"));
    // from the last frame: from the start again
    const bool atEnd = frame_ >= static_cast<qlonglong>(times_.size()) - 1;
    playFromMs_ = atEnd ? times_.front() : times_[static_cast<size_t>(frame_)];
    playClock_.restart();
    if (atEnd)
        show(0, false);
    else
        playOn();
}

void StyleEditorDialog::playOn() {
    if (!playing_ || awaiting_) return;
    const qlonglong last = static_cast<qlonglong>(times_.size()) - 1;
    if (frame_ >= last) {
        stopPlaying();
        return;
    }
    // the frame that is due by the clock: the next one, or one further on when pictures come slower than the video runs
    const qint64 now = playFromMs_ + playClock_.elapsed();
    const qlonglong due = vsg::editor::frame_shown_at(times_, now);
    if (due <= frame_) {
        QTimer::singleShot(static_cast<int>(std::max<qint64>(1, times_[static_cast<size_t>(frame_ + 1)] - now)), this,
                           [this] { playOn(); });
        return;
    }
    show(due, true);
}

void StyleEditorDialog::stopPlaying() {
    if (!playing_) return;
    playing_ = false;
    play_->setText(tr("Play"));
}

void StyleEditorDialog::done(int result) {
    stopPlaying();
    Q_EMIT link_->closeAsked();
    QDialog::done(result);
}

// ---------------------------------------------------------------- the tests

bool StyleEditorDialog::testStep(const QJsonObject &step) {
    const QString what = step.value(QStringLiteral("do")).toString();
    if (what == QLatin1String("editor-pick")) {
        const QString name = step.value(QStringLiteral("style")).toString();
        if (style_->findText(name) < 0) return false;
        style_->setCurrentText(name);
        return true;
    }
    if (what == QLatin1String("editor-set")) {
        // a control changed as by hand
        const QString key = step.value(QStringLiteral("key")).toString();
        const QJsonValue value = step.value(QStringLiteral("value"));
        if (!form_->isEnabled()) return false;
        if (key == QLatin1String("fontname")) {
            fontName_->setText(value.toString());
            Q_EMIT fontName_->editingFinished();
        } else if (key == QLatin1String("fontsize")) {
            fontSize_->setValue(value.toDouble());
        } else if (key == QLatin1String("outline")) {
            outline_->setValue(value.toDouble());
        } else if (key == QLatin1String("shadow")) {
            shadow_->setValue(value.toDouble());
        } else if (switches_.contains(key)) {
            switches_[key]->setChecked(value.toBool());
        } else if (margins_.contains(key)) {
            margins_[key]->setValue(value.toInt());
        } else if (colours_.contains(key)) {
            setControl(key, value.toString()); // the colour window, closed with OK
        } else {
            return false;
        }
        return true;
    }
    if (what == QLatin1String("editor-favorite-save")) {
        // a colour's star, its question answered with this name
        const QString key = step.value(QStringLiteral("key")).toString();
        if (!stars_.contains(key) || !form_->isEnabled()) return false;
        starColour(key, step.value(QStringLiteral("name")).toString());
        return true;
    }
    if (what == QLatin1String("editor-favorite-menu")) {
        // an entry of a colour's menu of favourites, by what it says (or by its place)
        const QString key = step.value(QStringLiteral("key")).toString();
        if (!loads_.contains(key) || !form_->isEnabled()) return false;
        QMenu *menu = favoritesMenuOf(key);
        menu->deleteLater();
        const QList<QAction *> entries = menu->actions();
        const int place = step.value(QStringLiteral("index")).toInt(-1);
        for (int i = 0; i < entries.size(); ++i) {
            QAction *entry = entries[i];
            const bool wanted =
                place >= 0 ? i == place : entry->text() == step.value(QStringLiteral("text")).toString();
            if (!wanted || entry->isSeparator()) continue;
            if (!entry->isEnabled()) return false;
            entry->trigger();
            return true;
        }
        return false;
    }
    if (what == QLatin1String("editor-panel")) {
        const int index = panel_->findText(step.value(QStringLiteral("name")).toString());
        const auto *model = qobject_cast<QStandardItemModel *>(panel_->model());
        if (index < 0 || !model || !model->item(index)->isEnabled()) return false;
        panel_->setCurrentIndex(index);
        return true;
    }
    if (what == QLatin1String("editor-font")) {
        // a font picked in a style's list: by the entry's place, or by what it shows
        const QString style = step.value(QStringLiteral("style")).toString();
        for (size_t at = 0; at < fontRows_.size(); ++at) {
            if (text(fontRows_[at].style) != style) continue;
            QComboBox *combo = fontCombos_[static_cast<int>(at)];
            const int index = step.contains(QStringLiteral("index"))
                                  ? step.value(QStringLiteral("index")).toInt(-1)
                                  : combo->findText(step.value(QStringLiteral("shown")).toString());
            if (index < 0 || index >= combo->count()) return false;
            combo->setCurrentIndex(index);
            return true;
        }
        return false;
    }
    if (what == QLatin1String("editor-font-list")) {
        // a style's list as it drops down, as a picture
        const QString style = step.value(QStringLiteral("style")).toString();
        for (size_t at = 0; at < fontRows_.size(); ++at) {
            if (text(fontRows_[at].style) != style) continue;
            QComboBox *combo = fontCombos_[static_cast<int>(at)];
            combo->showPopup();
            const bool saved = combo->view()->window()->grab().save(step.value(QStringLiteral("file")).toString());
            combo->hidePopup();
            return saved;
        }
        return false;
    }
    if (what == QLatin1String("editor-fonts-apply") || what == QLatin1String("editor-fonts-refresh") ||
        what == QLatin1String("editor-fonts-clear")) {
        auto *button = findChild<QPushButton *>(what.mid(7));
        if (!button) return false;
        button->click();
        return true;
    }
    if (what == QLatin1String("editor-filter-mode")) {
        (step.value(QStringLiteral("mode")).toString() == QLatin1String("include") ? include_ : exclude_)->click();
        return true;
    }
    if (what == QLatin1String("editor-filter-style")) {
        QCheckBox *box = ticks_.value(step.value(QStringLiteral("style")).toString());
        if (!box) return false;
        box->setChecked(step.value(QStringLiteral("on")).toBool(true));
        return true;
    }
    if (what == QLatin1String("editor-filter-all") || what == QLatin1String("editor-filter-none")) {
        auto *button = pages_->findChild<QPushButton *>(
            what == QLatin1String("editor-filter-all") ? QStringLiteral("filter-all") : QStringLiteral("filter-none"));
        if (!button) return false;
        button->click();
        return true;
    }
    if (what == QLatin1String("editor-filter-preview")) {
        previewFilter_->setChecked(step.value(QStringLiteral("on")).toBool(true));
        return true;
    }
    if (what == QLatin1String("editor-filter-flag")) {
        flagEffects_->setChecked(step.value(QStringLiteral("on")).toBool(true));
        return true;
    }
    if (what == QLatin1String("editor-next-flagged")) {
        if (!nextFlagged_->isEnabled()) return false;
        nextFlagged_->click();
        return true;
    }
    if (what == QLatin1String("editor-line-menu")) {
        // an entry of a line's own menu, by its text; one that is off does nothing
        const int line = step.value(QStringLiteral("line")).toInt(-1);
        if (line < 0 || line >= table_->rowCount()) return false;
        table_->selectRow(line);
        QMenu *menu = lineMenuOf(line);
        bool found = false;
        const QList<QAction *> entries = menu->actions();
        for (QAction *entry : entries) {
            if (entry->text() != step.value(QStringLiteral("text")).toString()) continue;
            found = true;
            entry->trigger();
            break;
        }
        menu->deleteLater();
        return found;
    }
    if (what == QLatin1String("editor-reset")) {
        if (!reset_->isEnabled()) return false;
        reset_->click();
        return true;
    }
    if (what == QLatin1String("editor-lines")) {
        // several lines selected (Ctrl and Shift): the first is the one the panels follow
        QList<int> rows;
        for (const QJsonValue &line : step.value(QStringLiteral("lines")).toArray()) {
            if (line.toInt(-1) < 0 || line.toInt(-1) >= table_->rowCount()) return false;
            rows.append(line.toInt());
        }
        selectLines(rows);
        return true;
    }
    if (what == QLatin1String("editor-strip")) {
        strip_->click();
        return true;
    }
    if (what == QLatin1String("editor-line-style")) {
        // a line's "Change style...", its window closed with OK on this style
        const int line = step.value(QStringLiteral("line")).toInt(-1);
        const QString style = step.value(QStringLiteral("style")).toString();
        if (line < 0 || line >= table_->rowCount() || style_->findText(style) < 0) return false;
        table_->selectRow(line);
        changeLineStyle(line, style);
        return true;
    }
    if (what == QLatin1String("editor-resample-open")) {
        resample_->click();
        return !resampleWindow_.isNull();
    }
    if (what.startsWith(QLatin1String("editor-resample-"))) {
        if (!resampleWindow_) return false;
        if (what == QLatin1String("editor-resample-set")) {
            resampleX_->setValue(step.value(QStringLiteral("width")).toInt());
            resampleY_->setValue(step.value(QStringLiteral("height")).toInt());
        } else if (what == QLatin1String("editor-resample-video")) {
            if (!fromVideo_->isEnabled()) return false;
            fromVideo_->click();
        } else if (what == QLatin1String("editor-resample-ok")) {
            resampleWindow_->accept();
        } else if (what == QLatin1String("editor-resample-cancel")) {
            resampleWindow_->reject();
        } else {
            return false;
        }
        return true;
    }
    if (what == QLatin1String("editor-line")) {
        const int line = step.value(QStringLiteral("line")).toInt(-1);
        if (line < 0 || line >= table_->rowCount()) return false;
        table_->selectRow(line);
        return true;
    }
    if (what == QLatin1String("editor-seek")) {
        if (!slider_->isEnabled()) return false;
        slider_->setValue(step.value(QStringLiteral("frame")).toInt());
        return true;
    }
    if (what == QLatin1String("editor-step")) {
        QPushButton *button = step.value(QStringLiteral("by")).toInt() < 0 ? back_ : on_;
        if (!button->isEnabled()) return false;
        button->click();
        return true;
    }
    if (what == QLatin1String("editor-play")) {
        if (!play_->isEnabled()) return false;
        play_->click();
        return true;
    }
    if (what == QLatin1String("editor-play-for")) {
        // played for so long, then paused (a video too long to be played to its end)
        if (!play_->isEnabled() || playing_) return false;
        play_->click();
        QTimer::singleShot(step.value(QStringLiteral("ms")).toInt(1000), this, [this] { stopPlaying(); });
        return true;
    }
    if (what == QLatin1String("editor-picture"))
        return !picture_->picture().isNull() && picture_->picture().save(step.value(QStringLiteral("file")).toString());
    if (what == QLatin1String("editor-ok")) {
        accept();
        return true;
    }
    if (what == QLatin1String("editor-cancel")) {
        reject();
        return true;
    }
    return false;
}

QJsonObject StyleEditorDialog::state() const {
    QJsonArray styles, highlighted, panels;
    for (int i = 0; i < style_->count(); ++i) styles.append(style_->itemText(i));
    for (const int row : highlighted_) highlighted.append(row);
    if (const auto *model = qobject_cast<QStandardItemModel *>(panel_->model()))
        for (int i = 0; i < panel_->count(); ++i)
            panels.append(QJsonObject{{QStringLiteral("name"), panel_->itemText(i)},
                                      {QStringLiteral("enabled"), model->item(i)->isEnabled()}});
    QJsonArray ticks, dimmed, flagged, numbers;
    for (const QString &name : tickOrder_)
        ticks.append(QJsonObject{{QStringLiteral("label"), ticks_[name]->text()},
                                 {QStringLiteral("on"), ticks_[name]->isChecked()},
                                 {QStringLiteral("bold"), !ticks_[name]->styleSheet().isEmpty()}});
    for (const int row : dimmed_) dimmed.append(row);
    for (const int row : flagged_) flagged.append(row);
    QJsonArray marks; // each row as it is coloured: on screen with the picked line, dropped by the filter, or neither
    const bool darkTheme = palette().color(QPalette::Base).lightness() < 128;
    for (int row = 0; row < table_->rowCount(); ++row) {
        numbers.append(table_->item(row, C_NUMBER)->text());
        const QBrush colour = table_->item(row, C_STYLE)->background();
        marks.append(colour.style() == Qt::NoBrush ? QString()
                     : colour.color() == (darkTheme ? QColor(80, 80, 50) : QColor(255, 243, 176))
                         ? QStringLiteral("overlap")
                         : QStringLiteral("dropped"));
    }
    const QJsonObject filter{
        {QStringLiteral("mode"), include_->isChecked() ? QStringLiteral("include") : QStringLiteral("exclude")},
        {QStringLiteral("styles"), ticks},
        {QStringLiteral("preview"), previewFilter_->isChecked()},
        {QStringLiteral("flag"), flagEffects_->isChecked()},
        {QStringLiteral("found"), found_->text()},
        {QStringLiteral("next"), nextFlagged_->isEnabled()},
        {QStringLiteral("said"), said_->text()},
        {QStringLiteral("dimmed"), dimmed},
        {QStringLiteral("flagged"), flagged},
        {QStringLiteral("numbers"), numbers},
        {QStringLiteral("marks"), marks}};
    QJsonArray fontRows; // the Fonts panel: each row with its list, what is picked, and the typeface of every entry
    for (int row = 0; row < fontTable_->rowCount(); ++row) {
        const QComboBox *combo = fontCombos_[row];
        QJsonArray choices, faces;
        for (int entry = 0; entry < combo->count(); ++entry) {
            choices.append(combo->itemText(entry));
            const QFont face = combo->itemData(entry, Qt::FontRole).value<QFont>();
            faces.append(face.styleName().isEmpty() ? face.family()
                                                    : face.family() + QLatin1Char('|') + face.styleName());
        }
        fontRows.append(QJsonObject{{QStringLiteral("number"), fontTable_->item(row, 0)->text()},
                                    {QStringLiteral("style"), fontTable_->item(row, 1)->text()},
                                    {QStringLiteral("original"), fontTable_->item(row, 2)->text()},
                                    {QStringLiteral("picked"), combo->currentText()},
                                    {QStringLiteral("index"), combo->currentIndex()},
                                    {QStringLiteral("choices"), choices},
                                    {QStringLiteral("faces"), faces}});
    }
    QJsonArray drawnWith;
    for (const std::string &file : sentFontFiles_) drawnWith.append(text(file));
    const QJsonObject fonts{{QStringLiteral("folder"), fontFolder_->text()},
                            {QStringLiteral("rows"), fontRows},
                            {QStringLiteral("drawn_with"), drawnWith}};
    // the favourite colours: every star, and the menu a colour's button opens (the same for the four)
    QJsonObject stars, offered;
    for (auto it = stars_.begin(); it != stars_.end(); ++it) {
        stars.insert(it.key(), it.value()->text());
        offered.insert(it.key(), offeredName(it.key()));
    }
    QJsonArray favoritesMenu;
    {
        QMenu *menu = const_cast<StyleEditorDialog *>(this)->favoritesMenuOf(QStringLiteral("primarycolor"));
        for (const QAction *entry : menu->actions())
            favoritesMenu.append(QJsonObject{{QStringLiteral("text"), entry->text()},
                                             {QStringLiteral("enabled"), entry->isEnabled()},
                                             {QStringLiteral("separator"), entry->isSeparator()},
                                             {QStringLiteral("data"), QJsonValue::fromVariant(entry->data())}});
        delete menu;
    }
    const QJsonObject favorites{{QStringLiteral("stars"), stars},
                                {QStringLiteral("offered"), offered},
                                {QStringLiteral("menu"), favoritesMenu}};
    QJsonObject form;
    if (form_->isEnabled()) {
        form = {{QStringLiteral("fontname"), fontName_->text()},
                {QStringLiteral("fontsize"), fontSize_->value()},
                {QStringLiteral("outline"), outline_->value()},
                {QStringLiteral("shadow"), shadow_->value()}};
        for (auto it = switches_.begin(); it != switches_.end(); ++it) form.insert(it.key(), it.value()->isChecked());
        for (auto it = margins_.begin(); it != margins_.end(); ++it) form.insert(it.key(), it.value()->value());
        for (auto it = colourValues_.begin(); it != colourValues_.end(); ++it) form.insert(it.key(), it.value());
    }
    QJsonArray first;
    if (table_->rowCount() > 0)
        for (int column = 0; column < C_COUNT; ++column) first.append(table_->item(0, column)->text());
    const QImage &shown = picture_->picture();
    QJsonArray selected, tableRows;
    for (const int row : selectedLines()) selected.append(row);
    for (int row = 0; row < table_->rowCount(); ++row)
        tableRows.append(QJsonObject{{QStringLiteral("style"), table_->item(row, C_STYLE)->text()},
                                     {QStringLiteral("text"), table_->item(row, C_TEXT)->text()}});
    // the script itself: its resolution as the panel says it, and what was done to it
    const auto [scriptWidth, scriptHeight] = vsg::editor::script_size(doc_.data);
    const std::string edits = vsg::editor::script_edits_json(doc_.edits);
    const QJsonObject script{
        {QStringLiteral("size"), QJsonArray{static_cast<qlonglong>(scriptWidth), static_cast<qlonglong>(scriptHeight)}},
        {QStringLiteral("said"), scriptSize_->text()},
        {QStringLiteral("edits"),
         edits.empty() ? QJsonValue(QJsonValue::Null)
                       : QJsonValue(QJsonDocument::fromJson(QByteArray::fromStdString(edits)).object())}};
    QJsonValue resampleWindow(QJsonValue::Null);
    if (resampleWindow_)
        resampleWindow = QJsonObject{{QStringLiteral("title"), resampleWindow_->windowTitle()},
                                     {QStringLiteral("width"), resampleX_->value()},
                                     {QStringLiteral("height"), resampleY_->value()},
                                     {QStringLiteral("from_video"), fromVideo_->isEnabled()}};
    return {
        {QStringLiteral("title"), windowTitle()},
        {QStringLiteral("ready"), !opening_},
        {QStringLiteral("styles"), styles},
        {QStringLiteral("style"), style_->currentText()},
        {QStringLiteral("form"), form_->isEnabled() ? QJsonValue(form) : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("panels"), panels},
        {QStringLiteral("lines"), table_->rowCount()},
        {QStringLiteral("first_line"), first},
        {QStringLiteral("line"), pickedLine()},
        {QStringLiteral("selected"), selected},
        {QStringLiteral("rows"), tableRows},
        {QStringLiteral("script"), script},
        {QStringLiteral("resample_window"), resampleWindow},
        {QStringLiteral("warning_done"),
         warning_->isVisible() && warning_->styleSheet().contains(QLatin1String("#00AA00"))},
        {QStringLiteral("overlapping"), highlighted},
        {QStringLiteral("panel"), panel_->currentText()},
        {QStringLiteral("filter"), filter},
        {QStringLiteral("fonts"), fonts},
        {QStringLiteral("favorites"), favorites},
        {QStringLiteral("warning"), warning_->isVisible() ? warning_->text() : QString()},
        {QStringLiteral("note"), note_->isVisible() ? note_->text() : QString()},
        {QStringLiteral("frame"), frame_},
        {QStringLiteral("frames"), static_cast<qlonglong>(times_.size())},
        {QStringLiteral("time"), time_->text()},
        {QStringLiteral("playing"), playing_},
        {QStringLiteral("pictures"), pictures_},
        {QStringLiteral("time_ms"), times_.empty() ? 0 : static_cast<qlonglong>(times_[static_cast<size_t>(frame_)])},
        {QStringLiteral("play"), play_->text()},
        {QStringLiteral("picture"), shown.isNull()
                                        ? QJsonValue(QJsonValue::Null)
                                        : QJsonValue(QJsonObject{{QStringLiteral("width"), shown.width()},
                                                                 {QStringLiteral("height"), shown.height()}})}};
}
