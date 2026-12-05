// "OCR Dictionary Editor": the files of the OCR folder looked after. Opened
// from the settings window's "Edit Dictionaries..." button. Laid out as the
// Python app's (vsg_qt/ocr_dictionary_dialog/ui.py), tab by tab:
//
//   Replacements     the correction rules: the table, the form, Add New,
//                    Update Selected, Delete Selected, import, export, reset
//   User Dictionary  a word list: filter, add, delete, import, export, clear
//   Names            the same for the names
//   Subtitle Edit    which kinds of Subtitle Edit's files are used
//   Romaji           the romaji list: its state, Build, Rebuild
//   Word Lists       what each word list is used for, and their order
//
// The window holds no rule. Everything it shows is the engine's answer
// (Engine::ocr_dictionaries: an EventOcrDictionaries), every button sends
// one step (ocr/dict_edit.h's, by the engine's name for them) and shows the
// message boxes that step answers with; the Romaji tab's build is
// Engine::romaji.

#ifndef VSG_GUI_OCRDICTIONARYDIALOG_H
#define VSG_GUI_OCRDICTIONARYDIALOG_H

#include <deque>

#include <QDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QStringList>

#include "engine/events.h"

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;
class QTabWidget;
class QTableWidget;

// What joins the editor to the engine: the window asks through it, the main
// window sends the question on and hands back the engine's answer.
class DictLink : public QObject {
    Q_OBJECT

  public:
    using QObject::QObject;

  Q_SIGNALS:
    // steps to do and what to show after them, as a steps file's text
    void asked(const QString &request);
    // the romaji list built ("build") or built anew ("rebuild"); addresses: where the JMdict file is fetched
    // from instead of its project's servers (a test's own server)
    void romajiAsked(const QString &action, const QStringList &addresses);
    void arrived(const vsg::EventOcrDictionaries &shown);
    void romajiArrived(const vsg::EventRomaji &result);
    // how far a build is: what it is doing, and how much of it is done (below 0: not known)
    void romajiProgress(const QString &doing, double done);
};

class OcrDictionaryDialog : public QDialog {
    Q_OBJECT

  public:
    explicit OcrDictionaryDialog(DictLink *link, QWidget *parent = nullptr);

    // the one that is open, for the tests
    static OcrDictionaryDialog *current() { return current_; }
    bool testStep(const QJsonObject &step);
    QJsonObject state() const;
    // In a test no message box is put on the screen (nobody would close it); they are in state() either way.
    static void setQuiet(bool quiet) { quiet_ = quiet; }

  private:
    // What is to happen in the window once a request's answer is here.
    enum class After { Nothing, ClearFormWhenDone, ClearForm, ClearAddUser, ClearAddNames, SelectList };
    struct WordsTab {
        vsg::ocr::PlainList which;
        QString key; // "user", "names"
        QLineEdit *filter = nullptr, *add = nullptr;
        QListWidget *list = nullptr;
        QLabel *stats = nullptr;
    };

    QWidget *buildRules();
    QWidget *buildWords(WordsTab &tab);
    QWidget *buildSubtitleEdit();
    QWidget *buildRomaji();
    QWidget *buildLists();

    void send(const QJsonArray &steps, After after = After::Nothing, int row = -1);
    void arrived(const vsg::EventOcrDictionaries &shown);
    void say(const vsg::ocr::DictMessage &message);
    void fillRules();
    void fillWords(WordsTab &tab, const vsg::ocr::WordsView &words);
    void fillSubtitleEdit();
    void fillRomaji(const vsg::ocr::RomajiStatus &status);
    void fillLists();
    void updateHelp(int tab);

    // the Replacements tab
    QJsonObject formStep(const QString &what) const; // the form as a step's values
    void rulePicked();
    void clearForm();
    void addRule();
    void updateRule();
    void deleteRule(); // "Delete Selected", confirmed
    void importRules(const QString &file);
    void exportRules(const QString &file);
    void resetRules(); // "Reset to Defaults", confirmed
    // a word list's tab
    void filterWords(WordsTab &tab);
    void addWord(WordsTab &tab);
    void deleteWords(WordsTab &tab, const QStringList &words); // "Delete Selected", confirmed
    void importWords(WordsTab &tab, const QString &file);
    void exportWords(WordsTab &tab, const QString &file);
    void clearWords(WordsTab &tab); // "Clear All", confirmed
    // the Romaji tab
    void buildRomajiList(const QString &action, const QStringList &addresses = {});
    void romajiArrived(const vsg::EventRomaji &result);
    // the Word Lists tab
    void moveList(bool up);
    void resetLists(); // "Reset to Defaults", confirmed

    WordsTab *wordsTab(const QString &key);
    bool confirmed(const QString &title, const QString &text);

    DictLink *link_;
    vsg::EventOcrDictionaries shown_;
    bool have_ = false;
    std::deque<std::pair<After, int>> waiting_; // one for every request whose answer is not here yet
    QJsonArray messages_;                       // every message box since the window opened: [kind, title, text]

    QTabWidget *tabs_ = nullptr;
    QLabel *help_ = nullptr;
    // Replacements
    QComboBox *rulesFilter_ = nullptr, *type_ = nullptr;
    QLabel *rulesCount_ = nullptr;
    QTableWidget *rules_ = nullptr;
    QLineEdit *pattern_ = nullptr, *replacement_ = nullptr, *description_ = nullptr;
    QCheckBox *gated_ = nullptr;
    QPushButton *updateRule_ = nullptr, *deleteRule_ = nullptr;
    // the word lists
    WordsTab user_, names_;
    // Subtitle Edit
    QLineEdit *seFolder_ = nullptr;
    QList<QPair<QString, QCheckBox *>> seTypes_; // by kind, in the window's order
    QTableWidget *seFiles_ = nullptr;
    QLabel *seStats_ = nullptr;
    // Romaji
    QLineEdit *romajiPath_ = nullptr; // (a path is long: one line that can be scrolled and copied, never wrapped)
    QLabel *romajiStatus_ = nullptr, *romajiWords_ = nullptr, *romajiCache_ = nullptr, *romajiConfig_ = nullptr,
           *romajiDoing_ = nullptr;
    QGroupBox *romajiProgressBox_ = nullptr;
    QProgressBar *romajiBar_ = nullptr;
    QPushButton *romajiBuild_ = nullptr, *romajiRebuild_ = nullptr;
    bool building_ = false;
    // Word Lists
    QTableWidget *lists_ = nullptr;
    QLabel *listsStatus_ = nullptr;

    static QPointer<OcrDictionaryDialog> current_;
    static bool quiet_;
};

#endif
