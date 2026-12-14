// The settings window: the Python app's options window, tab by tab. A row
// the engine has a setting for is a control that changes it; a row it has
// none for is greyed out and says so (SettingsLayout.h). The values shown are
// the engine's (Engine::settings) and a change is the engine's to make
// (Engine::set_settings): the window only collects what was changed.

#ifndef VSG_GUI_SETTINGSDIALOG_H
#define VSG_GUI_SETTINGSDIALOG_H

#include <QDialog>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QString>

#include <vector>

#include "EngineHost.h"

class QComboBox;
class QFormLayout;
class QLabel;
class QPushButton;
class QTabWidget;

class SettingsDialog : public QDialog {
    Q_OBJECT

  public:
    using Changes = QList<QPair<QString, QString>>; // a setting's name and its new value

    SettingsDialog(const QList<vsg::EventSetting> &settings, QWidget *parent = nullptr);

    // What differs from the values the window was opened with (or last stored).
    Changes changes() const;
    // The engine stored this value: it is the row's value to compare with from now on.
    void stored(const QString &name, const QString &value);
    void setBusy(bool busy);
    void showProblem(const QString &text);
    // The fonts of the fonts folder (the engine's answer): what "Default Font" offers.
    void setFonts(const vsg::EventFonts &fonts);
    // The app's models (the engine's answer): what "Separation Model" offers.
    void setModels(const vsg::EventModels &models);

    // As if Save were pressed: nothing changed closes the window, else saveRequested().
    void save();

    // For the tests: a control set as a user would, a tab brought to the front, what the window shows.
    bool setValue(const QString &name, const QString &value);
    bool showTab(const QString &title);
    QJsonObject state() const;

  Q_SIGNALS:
    void saveRequested(const SettingsDialog::Changes &changes);
    // "Manage Saved Track Names…": the list of saved names is to be shown
    void trackNamesRequested();
    void dictionariesRequested(); // "Edit Dictionaries...": the OCR dictionary editor
    void modelsRequested();       // "Manage Models...": the models window
    void fontsRequested();        // "Scan" (shown as "Manage Fonts…"): the fonts window

  private:
    struct Row {
        QString tab, group, heading, python, native, label, kind;
        bool built = false;
        QWidget *editor = nullptr;
        QString original;
        // a number box, as the Python window has it
        double step = 0;
        int decimals = 0;
        QString suffix;
        QString pythonTip = {};      // the Python window's tip of the row
        QFormLayout *form = nullptr; // the box the row is in, and what of it is in the form: to show and hide it
        QWidget *field = nullptr;
    };
    // A button of the Python window that opens another window: shown where it is there, not built yet.
    struct Button {
        QString tab, group, text;
        QPushButton *button = nullptr;
    };
    QList<Button> buttons_;
    QString valueOf(const Row &row) const;

    QList<Row> rows_;
    void applyLinks(); // rows shown, hidden and greyed by what other rows are set to, as in the Python window
    QComboBox *modelCombo_ = nullptr;     // "Separation Model": the separation models of the app's list
    std::vector<QComboBox *> fontCombos_; // "Default Font", "SD Font": the fonts folder's fonts, each drawn in itself
    QLabel *sizeLine_ = nullptr;          // under "Font Size Ratio": what the ratio makes of three picture heights
    QTabWidget *tabs_ = nullptr;
    QLabel *footer_ = nullptr;
    QLabel *problem_ = nullptr;
    QPushButton *save_ = nullptr;
    QStringList titles_, summaries_; // one per tab
    QStringList notes_;              // the grey lines that say what a group of rows is for, in their order
    bool busy_ = false;
};

#endif
