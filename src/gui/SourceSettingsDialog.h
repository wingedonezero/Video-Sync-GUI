// A source's settings in a job's set-up: which of its audio tracks is
// correlated (for Source 1: which is the reference for every comparison),
// and for another source whether both are separated first. Laid out as the
// Python app's "Correlation Settings" window.
//
// What the window offers and what it opens with are the engine's rules
// (engine/setup.h: source_settings_offer, source_settings_of); OK hands its
// values to set_source_settings.

#ifndef VSG_GUI_SOURCESETTINGSDIALOG_H
#define VSG_GUI_SOURCESETTINGSDIALOG_H

#include <QDialog>
#include <QJsonObject>
#include <QPointer>

#include "EngineHost.h"

class QCheckBox;
class QComboBox;

class SourceSettingsDialog : public QDialog {
    Q_OBJECT

  public:
    SourceSettingsDialog(const vsg::jobs::SourceSettingsOffer &offer, const vsg::jobs::SourceSettings &opened,
                         QWidget *parent = nullptr);

    // The window's values, to be kept for the source.
    vsg::jobs::SourceSettings values() const;

    // the one that is open, for the tests
    static SourceSettingsDialog *current() { return current_; }
    bool testStep(const QJsonObject &step);
    QJsonObject state() const;

  private:
    void reset();

    vsg::jobs::SourceSettingsOffer offer_;
    QComboBox *track_ = nullptr;
    QCheckBox *separation_ = nullptr; // none for Source 1
    static QPointer<SourceSettingsDialog> current_;
};

#endif
