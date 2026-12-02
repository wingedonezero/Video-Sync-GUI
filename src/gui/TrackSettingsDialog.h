// A track's settings in a job's set-up: its language, a custom name, and
// what is done to it (an audio track made FLAC; a subtitle track read by
// OCR, made ASS, rescaled, its size). Laid out as the Python app's "Track
// Settings" window.
//
// What the window offers for the row's kind of track, what it opens with
// and what its values do to the row are the engine's rules
// (engine/setup.h: track_settings_offer, track_settings_of,
// set_track_settings); the window only shows and collects.

#ifndef VSG_GUI_TRACKSETTINGSDIALOG_H
#define VSG_GUI_TRACKSETTINGSDIALOG_H

#include <QDialog>
#include <QJsonObject>
#include <QPointer>

#include "EngineHost.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLineEdit;
class QPushButton;
class TrackNamesLink;

class TrackSettingsDialog : public QDialog {
    Q_OBJECT

  public:
    TrackSettingsDialog(const vsg::jobs::LayoutItem &row, TrackNamesLink *names, QWidget *parent = nullptr);

    // The window's values, to be put onto the row.
    vsg::jobs::TrackSettings values() const;

    // the one that is open, for the tests
    static TrackSettingsDialog *current() { return current_; }
    bool testStep(const QJsonObject &step);
    QJsonObject state() const;

  private:
    void openSavedNames();

    vsg::jobs::TrackSettingsOffer offer_;
    TrackNamesLink *names_;
    QComboBox *language_ = nullptr;
    QLineEdit *name_ = nullptr;
    QPushButton *savedNames_ = nullptr, *syncExclusions_ = nullptr;
    QGroupBox *audio_ = nullptr, *subtitles_ = nullptr;
    QCheckBox *flac_ = nullptr, *ocr_ = nullptr, *toAss_ = nullptr, *rescale_ = nullptr;
    QDoubleSpinBox *size_ = nullptr;
    static QPointer<TrackSettingsDialog> current_;
};

#endif
