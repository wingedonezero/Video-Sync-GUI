// The pop-up that asks for a job's sources: Source 1 (the reference) and any
// number of others, each a file or a folder. It only collects the paths; the
// engine finds the jobs (the window sends them and tells the dialog how it
// went). Paths dropped on the window arrive here already filled in.

#ifndef VSG_GUI_ADDJOBDIALOG_H
#define VSG_GUI_ADDJOBDIALOG_H

#include <QDialog>
#include <QList>
#include <QStringList>

class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

class AddJobDialog : public QDialog {
    Q_OBJECT

  public:
    explicit AddJobDialog(QWidget *parent = nullptr);

    // One field per path, in order (Source 1 first); never fewer than two fields.
    void setPaths(const QStringList &paths);
    // Every field's text as it stands, Source 1 first.
    QStringList fields() const;

    // While the engine looks for the jobs the dialog cannot be sent again.
    void setBusy(bool busy);
    bool busy() const { return busy_; }
    // Why nothing was added; the dialog stays open.
    void showProblem(const QString &text);
    QString problem() const;

    // As if "Find & Add Jobs" were pressed.
    void find();

  Q_SIGNALS:
    void findRequested(const QStringList &fields);

  private:
    void addField();

    QVBoxLayout *rows_ = nullptr;
    QList<QLineEdit *> edits_;
    QLabel *problem_ = nullptr;
    QPushButton *find_ = nullptr;
    QPushButton *another_ = nullptr;
    bool busy_ = false;
};

#endif
