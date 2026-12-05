#include "AddJobDialog.h"

#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPushButton>
#include <QScrollArea>
#include <QUrl>
#include <QVBoxLayout>

namespace {

// A path field: a file or folder dropped on it becomes its text (a plain
// line edit would put the file's URL there).
class PathEdit : public QLineEdit {
  public:
    using QLineEdit::QLineEdit;

  protected:
    void dragEnterEvent(QDragEnterEvent *event) override {
        if (event->mimeData()->hasUrls()) {
            event->acceptProposedAction();
        } else {
            QLineEdit::dragEnterEvent(event);
        }
    }
    void dragMoveEvent(QDragMoveEvent *event) override {
        if (event->mimeData()->hasUrls()) {
            event->acceptProposedAction();
        } else {
            QLineEdit::dragMoveEvent(event);
        }
    }
    void dropEvent(QDropEvent *event) override {
        if (!event->mimeData()->hasUrls()) {
            QLineEdit::dropEvent(event);
            return;
        }
        const QList<QUrl> urls = event->mimeData()->urls();
        if (!urls.isEmpty() && urls.first().isLocalFile()) setText(urls.first().toLocalFile());
        event->acceptProposedAction();
    }
};

} // namespace

AddJobDialog::AddJobDialog(QWidget *parent) : QDialog(parent) {
    setWindowTitle(tr("Add Job(s) to Queue"));
    setMinimumSize(760, 320);

    auto *layout = new QVBoxLayout(this);
    auto *hint = new QLabel(tr("A file for each source makes one job. Folders make a batch: one job for every video in "
                               "Source 1's folder, with the files of the same name from the other folders."));
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    auto *container = new QWidget;
    rows_ = new QVBoxLayout(container);
    rows_->addStretch();
    scroll->setWidget(container);
    layout->addWidget(scroll, 1);

    another_ = new QPushButton(tr("Add Another Source"));
    layout->addWidget(another_);
    connect(another_, &QPushButton::clicked, this, &AddJobDialog::addField);

    problem_ = new QLabel;
    problem_->setWordWrap(true);
    problem_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    problem_->setStyleSheet(QStringLiteral("color: #d03030;"));
    problem_->hide();
    layout->addWidget(problem_);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    find_ = buttons->button(QDialogButtonBox::Ok);
    find_->setText(tr("Find && Add Jobs"));
    connect(find_, &QPushButton::clicked, this, &AddJobDialog::find);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    addField();
    addField();
}

void AddJobDialog::addField() {
    const int number = static_cast<int>(edits_.size()) + 1;
    auto *row = new QWidget;
    auto *line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    auto *label = new QLabel(number == 1 ? tr("Source 1 (Reference):") : tr("Source %1:").arg(number));
    label->setMinimumWidth(150);
    auto *edit = new PathEdit;
    edit->setPlaceholderText(tr("A file or a folder: type it, drop it here, or pick it"));
    auto *file = new QPushButton(tr("File…"));
    auto *folder = new QPushButton(tr("Folder…"));
    for (QPushButton *button : {file, folder}) button->setAutoDefault(false);
    line->addWidget(label);
    line->addWidget(edit, 1);
    line->addWidget(file);
    line->addWidget(folder);
    connect(file, &QPushButton::clicked, this, [this, edit] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Select Source"), edit->text());
        if (!path.isEmpty()) edit->setText(path);
    });
    connect(folder, &QPushButton::clicked, this, [this, edit] {
        const QString path = QFileDialog::getExistingDirectory(this, tr("Select Source Folder"), edit->text());
        if (!path.isEmpty()) edit->setText(path);
    });
    rows_->insertWidget(rows_->count() - 1, row); // before the stretch
    edits_.append(edit);
}

void AddJobDialog::setPaths(const QStringList &paths) {
    while (edits_.size() < paths.size()) addField();
    for (qsizetype i = 0; i < edits_.size(); ++i) edits_[i]->setText(i < paths.size() ? paths[i] : QString());
}

QStringList AddJobDialog::fields() const {
    QStringList out;
    for (const QLineEdit *edit : edits_) out.append(edit->text());
    return out;
}

void AddJobDialog::setBusy(bool busy) {
    busy_ = busy;
    find_->setEnabled(!busy);
    another_->setEnabled(!busy);
    for (QLineEdit *edit : std::as_const(edits_)) edit->setEnabled(!busy);
}

void AddJobDialog::showProblem(const QString &text) {
    problem_->setText(text);
    problem_->setVisible(!text.isEmpty());
}

QString AddJobDialog::problem() const {
    return problem_->isVisible() || !problem_->text().isEmpty() ? problem_->text() : QString();
}

void AddJobDialog::find() {
    if (busy_) return;
    showProblem(QString());
    Q_EMIT findRequested(fields());
}
