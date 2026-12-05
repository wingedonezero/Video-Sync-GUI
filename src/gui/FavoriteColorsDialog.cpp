#include "FavoriteColorsDialog.h"

#include <QColorDialog>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace {

QString text(const std::string &s) {
    return QString::fromStdString(s);
}

} // namespace

QPointer<FavoriteColorsDialog> FavoriteColorsDialog::current_;

FavoriteColorsDialog::FavoriteColorsDialog(PreviewLink *link, const vsg::EventFavoriteColors &known, QWidget *parent)
    : QDialog(parent), link_(link), colors_(known), currentHex_(QStringLiteral("#FFFFFFFF")) {
    current_ = this;
    setWindowTitle(tr("Manage Favorite Colors"));
    setMinimumSize(450, 400);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(tr("Saved favorite colors:"), this));
    list_ = new QListWidget(this);
    list_->setAlternatingRowColors(true);
    layout->addWidget(list_, 1);

    // the favourite picked: its colour, its name, and the two ways to change it
    auto *edit = new QHBoxLayout;
    swatch_ = new QLabel(this);
    swatch_->setFixedSize(28, 28);
    edit->addWidget(swatch_);
    name_ = new QLineEdit(this);
    name_->setPlaceholderText(tr("Color name..."));
    edit->addWidget(name_, 1);
    change_ = new QPushButton(tr("Change Color"), this);
    edit->addWidget(change_);
    save_ = new QPushButton(tr("Save"), this);
    save_->setEnabled(false);
    edit->addWidget(save_);
    layout->addLayout(edit);

    auto *buttons = new QHBoxLayout;
    auto *add = new QPushButton(tr("Add Color..."), this);
    buttons->addWidget(add);
    delete_ = new QPushButton(tr("Delete"), this);
    delete_->setEnabled(false);
    buttons->addWidget(delete_);
    buttons->addStretch();
    auto *close = new QPushButton(tr("Close"), this);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    connect(list_, &QListWidget::currentRowChanged, this, &FavoriteColorsDialog::picked);
    connect(name_, &QLineEdit::textChanged, this, [this] {
        if (!currentId_.isEmpty()) save_->setEnabled(true);
    });
    connect(change_, &QPushButton::clicked, this, [this] {
        if (currentId_.isEmpty()) return;
        const QColor color = QColorDialog::getColor(QColor(currentHex_), this, tr("Select Color"));
        if (color.isValid()) changeColor(color);
    });
    connect(save_, &QPushButton::clicked, this, &FavoriteColorsDialog::save);
    connect(add, &QPushButton::clicked, this, [this] {
        const QColor color =
            QColorDialog::getColor(QColor(QStringLiteral("#FFFFFFFF")), this, tr("Select Color to Add"));
        if (color.isValid()) addColor(color);
    });
    connect(delete_, &QPushButton::clicked, this, [this] {
        if (currentId_.isEmpty()) return;
        const int row = list_->currentRow();
        if (row < 0 || row >= static_cast<int>(colors_.colors.size())) return;
        const QString name = text(colors_.colors[static_cast<size_t>(row)].name);
        if (QMessageBox::question(this, tr("Delete Favorite"), tr("Delete '%1'?").arg(name),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)
            removeCurrent();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    connect(link_, &PreviewLink::favoritesArrived, this, &FavoriteColorsDialog::arrived);

    setSwatch(QStringLiteral("#FFFFFF"));
    refresh();
}

void FavoriteColorsDialog::setSwatch(const QString &hex) {
    swatchColor_ = QColor(hex).name();
    swatch_->setStyleSheet(
        QStringLiteral("background-color: %1; border: 1px solid #666; border-radius: 2px;").arg(swatchColor_));
}

void FavoriteColorsDialog::arrived(const vsg::EventFavoriteColors &colors) {
    colors_ = colors;
    if (awaitingAdd_) {
        awaitingAdd_ = false;
        // the one just added is stood on, its name ready to be typed over
        selectNext_ = text(colors.touched);
        editNext_ = !selectNext_.isEmpty();
    }
    refresh();
}

void FavoriteColorsDialog::refresh() {
    list_->clear(); // (nothing is picked now: Save and Delete go off)
    for (const vsg::EventFavoriteColors::One &color : colors_.colors) {
        auto *item = new QListWidgetItem(text(color.row));
        item->setData(Qt::UserRole, text(color.id));
        QColor tint(text(color.hex)); // a hint of the colour behind its row
        tint.setAlpha(60);
        item->setBackground(tint);
        list_->addItem(item);
    }
    if (colors_.colors.empty()) {
        name_->blockSignals(true);
        name_->clear();
        name_->blockSignals(false);
        setSwatch(QStringLiteral("#FFFFFF"));
    }
    if (!selectNext_.isEmpty()) {
        const QString wanted = selectNext_;
        const bool edit = editNext_;
        selectNext_.clear();
        editNext_ = false;
        for (int row = 0; row < list_->count(); ++row)
            if (list_->item(row)->data(Qt::UserRole).toString() == wanted) {
                list_->setCurrentRow(row);
                if (edit) {
                    name_->setFocus();
                    name_->selectAll();
                }
                break;
            }
    }
}

void FavoriteColorsDialog::picked(int row) {
    if (row < 0 || row >= static_cast<int>(colors_.colors.size())) {
        currentId_.clear();
        delete_->setEnabled(false);
        save_->setEnabled(false);
        return;
    }
    const vsg::EventFavoriteColors::One &color = colors_.colors[static_cast<size_t>(row)];
    currentId_ = text(color.id);
    currentHex_ = text(color.hex);
    colorChanged_ = false;
    name_->blockSignals(true);
    name_->setText(text(color.name));
    name_->blockSignals(false);
    setSwatch(currentHex_);
    delete_->setEnabled(true);
    save_->setEnabled(false);
}

void FavoriteColorsDialog::changeColor(const QColor &color) {
    currentHex_ = color.name(QColor::HexArgb);
    colorChanged_ = true;
    setSwatch(currentHex_);
    save_->setEnabled(true);
}

void FavoriteColorsDialog::save() {
    if (currentId_.isEmpty()) return;
    save_->setEnabled(false);
    selectNext_ = currentId_;
    // the name as it was typed (what it becomes is the engine's rule); the colour only when another was picked
    Q_EMIT link_->favoritesAsked(QStringLiteral("update"), currentId_, name_->text(),
                                 colorChanged_ ? currentHex_ : QString());
}

void FavoriteColorsDialog::addColor(const QColor &color) {
    awaitingAdd_ = true;
    Q_EMIT link_->favoritesAsked(QStringLiteral("add"), tr("New Color"), color.name(QColor::HexArgb), QString());
}

void FavoriteColorsDialog::removeCurrent() {
    if (currentId_.isEmpty()) return;
    const QString id = currentId_;
    currentId_.clear();
    Q_EMIT link_->favoritesAsked(QStringLiteral("remove"), id, QString(), QString());
}

bool FavoriteColorsDialog::testStep(const QJsonObject &step) {
    const QString what = step.value(QStringLiteral("do")).toString();
    if (what == QLatin1String("favorites-pick")) {
        const int row = step.value(QStringLiteral("row")).toInt(-1);
        if (row < 0 || row >= list_->count()) return false;
        list_->setCurrentRow(row);
        return true;
    }
    if (what == QLatin1String("favorites-name")) {
        name_->setText(step.value(QStringLiteral("text")).toString()); // as typed
        return true;
    }
    if (what == QLatin1String("favorites-color")) {
        // "Change Color", its window closed with OK on this colour
        const QColor color(step.value(QStringLiteral("hex")).toString());
        if (currentId_.isEmpty() || !color.isValid()) return false;
        changeColor(color);
        return true;
    }
    if (what == QLatin1String("favorites-save")) {
        if (!save_->isEnabled()) return false;
        save_->click();
        return true;
    }
    if (what == QLatin1String("favorites-add")) {
        // "Add Color...", its window closed with OK on this colour
        const QColor color(step.value(QStringLiteral("hex")).toString());
        if (!color.isValid()) return false;
        addColor(color);
        return true;
    }
    if (what == QLatin1String("favorites-delete")) {
        // "Delete", its question answered
        if (!delete_->isEnabled()) return false;
        if (step.value(QStringLiteral("confirm")).toBool()) removeCurrent();
        return true;
    }
    if (what == QLatin1String("favorites-close")) {
        accept();
        return true;
    }
    return false;
}

QJsonObject FavoriteColorsDialog::state() const {
    QJsonArray rows;
    for (int row = 0; row < list_->count(); ++row) {
        const QColor tint = list_->item(row)->background().color();
        rows.append(
            QJsonObject{{QStringLiteral("text"), list_->item(row)->text()},
                        {QStringLiteral("id"), list_->item(row)->data(Qt::UserRole).toString()},
                        {QStringLiteral("tint"), QJsonArray{tint.red(), tint.green(), tint.blue(), tint.alpha()}}});
    }
    return {{QStringLiteral("title"), windowTitle()},
            {QStringLiteral("rows"), rows},
            {QStringLiteral("row"), list_->currentRow()},
            {QStringLiteral("name"), name_->text()},
            {QStringLiteral("name_selected"), name_->selectedText()},
            {QStringLiteral("swatch"), swatchColor_},
            {QStringLiteral("save"), save_->isEnabled()},
            {QStringLiteral("delete"), delete_->isEnabled()}};
}
