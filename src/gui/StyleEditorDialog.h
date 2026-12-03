// The style editor: a subtitle track with a preview of the video, the
// track's lines, and its styles to change. Laid out as the Python app's
// "Subtitle Editor": the video on the left, a panel on the right (Styles,
// Filtering, Fonts), the lines below.
//
// The Filtering panel is where a track made of another's lines (a signs
// track) is told which lines it keeps: the styles ticked are kept alone
// (include) or left out (exclude), and a line's own menu in the table
// forces it in or out. The table can show what the filter drops, and mark
// the dropped lines that look like signs or songs.
//
// A colour of a style can be kept as a favourite (the star beside it asks
// for a name) and taken from the favourites (the menu beside the star,
// which also opens "Manage Favorite Colors"). The favourites are the
// engine's (Engine::favorite_colors).
//
// The script itself can be changed too, and what is changed is kept on the
// row like the style changes (the engine's script edits): "Resample..."
// gives it another resolution, "Strip Tags" takes the style tags out of the
// lines that are selected (several can be: Ctrl and Shift), and a line's
// menu gives it another style or its stripped tags back.
//
// The Fonts panel puts another font in a style's place: every style that
// names a font has a list of the fonts of the user's fonts folder, each
// shown in its own typeface. "Apply Replacements" makes the picks the
// document's; the preview is then drawn with those fonts' files.
//
// The window holds the document the engine gave it (Engine::edit_row: an
// EventEditTrack) and changes it only through the engine's rules
// (engine/editor.h): a control that is changed is a step of the editor,
// done by the rule; what the controls and the table show is always the
// document's. The preview's pictures are the engine's (Engine::
// preview_open, preview_show), asked for through a PreviewLink; nothing is
// written to a file. OK hands the document back, for its records to
// be put on the set-up's row.
//
// The preview is a player in times, as subtitles are: Play, a slider, the
// time. One frame back and one frame on are buttons of their own. A click
// on a line shows the first frame the line is on. No sound.

#ifndef VSG_GUI_STYLEEDITORDIALOG_H
#define VSG_GUI_STYLEEDITORDIALOG_H

#include <QDialog>
#include <QElapsedTimer>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QPointer>

#include "EngineHost.h"
#include "engine/editor.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QRadioButton;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QTableWidget;
class QVBoxLayout;

// What joins the editor's preview to the engine: the window asks through
// it, the main window sends the question on and hands back the engine's
// answers.
class PreviewLink : public QObject {
    Q_OBJECT

  public:
    using QObject::QObject;

  Q_SIGNALS:
    void openAsked(const QString &video, const QString &fonts);
    // script: the script to draw from now on, when withScript
    // fontFiles: the single font files to draw with from now on, when withFonts
    void showAsked(const QString &script, bool withScript, const QStringList &fontFiles, bool withFonts,
                   qlonglong frame, bool played);
    void fontsAsked(); // the fonts of the user's fonts folder
    void fontsArrived(const vsg::EventFonts &fonts);
    // the favourite colours: the list, or one added, changed or removed (Engine::favorite_colors)
    void favoritesAsked(const QString &action, const QString &first, const QString &second, const QString &third);
    void favoritesArrived(const vsg::EventFavoriteColors &colors);
    void closeAsked();
    void opened(const vsg::EventPreview &preview);
    void shown(const vsg::EventPreviewFrame &frame);
    void failed(const QString &why);
};

// The preview's picture, as large as it fits, its shape kept.
class PictureView : public QWidget {
    Q_OBJECT

  public:
    using QWidget::QWidget;
    void setPicture(QImage picture);
    const QImage &picture() const { return picture_; }

  protected:
    void paintEvent(QPaintEvent *event) override;

  private:
    QImage picture_;
};

class StyleEditorDialog : public QDialog {
    Q_OBJECT

  public:
    StyleEditorDialog(const vsg::EventEditTrack &track, PreviewLink *link, QWidget *parent = nullptr);
    ~StyleEditorDialog() override;

    // The document as it is now: what OK hands back.
    const vsg::editor::EditorDoc &doc() const { return doc_; }
    // The panel shown: "Styles", "Filtering", "Fonts".
    void showPanel(const QString &name);

    // the one that is open, for the tests
    static StyleEditorDialog *current() { return current_; }
    // a picture is awaited, or the video is playing: a test's next step waits for it
    bool busy() const { return opening_ || awaiting_ || playing_ || fontsAwaited_; }
    bool testStep(const QJsonObject &step);
    QJsonObject state() const;

  protected:
    void done(int result) override;

  private:
    void buildVideo(QWidget *into);
    void buildStyles(QWidget *into);
    QWidget *buildFiltering();
    // a change of the filter: a step of the editor, done by the rule (the script stays as it is)
    void doFilterStep(const QJsonObject &step);
    void fillFilter();
    void tickedChanged();
    void lineMenu(const QPoint &at);
    QMenu *lineMenuOf(int row); // a line's own menu: forced in, forced out, left to its style
    void nextFlagged();
    QWidget *buildFonts();
    void askFonts(); // the fonts folder is read (again)
    void fontsArrived(const vsg::EventFonts &fonts);
    void fillFonts();  // the rows, from the document and the folder's fonts
    void applyFonts(); // "Apply Replacements": the rows' picks become the document's
    // every row's colour and number, from what is picked, what the filter keeps and what is flagged
    void paintRows();
    void fillTable();
    void fillForm();
    void pickStyle(const QString &name);
    // a control was changed by the user: a step of the editor, done by the rule
    void setControl(const QString &key, const QJsonValue &value);
    void doStep(const QJsonObject &step);
    void pickColour(const QString &key);
    // an edit of the script itself (a resample, tags stripped or given back, a line's style): a step of the editor,
    // then everything is drawn from the document again
    void doEditStep(const QJsonObject &step);
    void refreshView();
    QList<int> selectedLines() const; // the rows that are selected, in order
    int pickedLine() const;           // the one of them the panels follow; -1 for none
    void selectLines(const QList<int> &rows);
    void warnFor(int row); // the note under the buttons, for a line with inline tags
    void stripTags();
    void openResample();
    void changeLineStyle(int row, const QString &style);
    void fillScript(); // the script's resolution, beside the buttons
    // the star: the colour kept as a favourite under the name typed (the engine says what a name is worth)
    void starColour(const QString &key, const QString &typed);
    QMenu *favoritesMenuOf(const QString &key); // the favourites to take a colour from, and "Manage Favorites..."
    void favoritesArrived(const vsg::EventFavoriteColors &colors);
    void lineSelected(int row);
    void say(const QString &text);

    void previewOpened(const vsg::EventPreview &preview);
    void pictureArrived(const vsg::EventPreviewFrame &frame);
    void previewFailed(const QString &why);
    // a frame is asked for (the latest asked for wins while one is awaited)
    void show(qlonglong frame, bool played);
    void send();
    void step(int by);
    void togglePlay();
    void playOn();
    void stopPlaying();
    void showPlace();

    vsg::editor::EditorDoc doc_;
    vsg::editor::EditorView view_;
    PreviewLink *link_ = nullptr;
    QString video_, fonts_;

    // the preview
    std::vector<int64_t> times_;
    qlonglong frame_ = 0;       // the frame that is shown
    bool opening_ = true;       // the video is being opened
    bool awaiting_ = false;     // a picture was asked for and has not come
    bool wanted_ = false;       // another was asked for meanwhile:
    qlonglong wantedFrame_ = 0; //   this frame
    bool wantedPlayed_ = false; //   played to, or gone to
    bool scriptChanged_ = true; // the engine has not been given the script as it is now
    bool playing_ = false;
    qlonglong pictures_ = 0; // how many pictures have come (the tests count them)
    QElapsedTimer playClock_;
    qint64 playFromMs_ = 0;

    PictureView *picture_ = nullptr;
    QPushButton *play_ = nullptr, *back_ = nullptr, *on_ = nullptr;
    QSlider *slider_ = nullptr;
    QLabel *time_ = nullptr, *note_ = nullptr;

    // the Styles panel
    bool filling_ = false;
    QComboBox *panel_ = nullptr, *style_ = nullptr;
    QPushButton *reset_ = nullptr, *resample_ = nullptr, *strip_ = nullptr;
    QLabel *scriptSize_ = nullptr;
    QPointer<QDialog> resampleWindow_; // "Resample Resolution", while it is open
    QSpinBox *resampleX_ = nullptr, *resampleY_ = nullptr;
    QPushButton *fromVideo_ = nullptr;
    int videoWidth_ = 0, videoHeight_ = 0; // the video's picture, once the preview is open
    QLabel *warning_ = nullptr;
    QWidget *form_ = nullptr;
    QLineEdit *fontName_ = nullptr;
    QDoubleSpinBox *fontSize_ = nullptr, *outline_ = nullptr, *shadow_ = nullptr;
    QHash<QString, QPushButton *> colours_;
    QHash<QString, QString> colourValues_;
    QHash<QString, QPushButton *> stars_, loads_;
    vsg::EventFavoriteColors favorites_; // the favourite colours as the engine last gave them
    QString starAwaited_;                // the colour whose star was pressed: filled when the favourite is saved
    QHash<QString, QCheckBox *> switches_;
    QHash<QString, QSpinBox *> margins_;

    // the Filtering panel
    QStackedWidget *pages_ = nullptr;
    QRadioButton *include_ = nullptr, *exclude_ = nullptr;
    QVBoxLayout *styleBoxes_ = nullptr;
    QHash<QString, QCheckBox *> ticks_;
    QStringList tickOrder_;
    QCheckBox *previewFilter_ = nullptr, *flagEffects_ = nullptr;
    QLabel *found_ = nullptr, *said_ = nullptr;
    QPushButton *nextFlagged_ = nullptr;

    // the Fonts panel
    std::vector<vsg::editor::FontFile> userFonts_; // the fonts of the user's fonts folder
    std::vector<vsg::editor::FontRow> fontRows_;   // the rows, each with what is picked in it (not yet applied)
    bool fontsAwaited_ = false;
    QLabel *fontFolder_ = nullptr;
    QTableWidget *fontTable_ = nullptr;
    QList<QComboBox *> fontCombos_;
    QHash<QString, QFont> faces_;            // a font file given to Qt: the font Qt draws with for it
    QList<int> faceIds_;                     // Qt's numbers of those, taken back when the window goes
    std::vector<std::string> sentFontFiles_; // the font files the preview draws with now

    QTableWidget *table_ = nullptr;
    QList<int> highlighted_; // the lines on screen with the one picked
    QList<int> dimmed_;      // the lines the filter drops, when the table shows it
    QList<int> flagged_;     // the dropped lines with effect tags, when they are flagged

    static QPointer<StyleEditorDialog> current_;
};

#endif
