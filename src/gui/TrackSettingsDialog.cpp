#include "TrackSettingsDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "TrackNamesDialog.h"

QPointer<TrackSettingsDialog> TrackSettingsDialog::current_;

TrackSettingsDialog::TrackSettingsDialog(const vsg::jobs::LayoutItem &row, TrackNamesLink *names, QWidget *parent)
    : QDialog(parent), offer_(vsg::setup::track_settings_offer(row.type, row.codec_id)), names_(names) {
    current_ = this;
    setWindowTitle(tr("Track Settings"));
    setMinimumWidth(400);
    const vsg::jobs::TrackSettings opened = vsg::setup::track_settings_of(row);

    auto *layout = new QVBoxLayout(this);

    auto *languageBox = new QGroupBox(tr("Language Settings"), this);
    language_ = new QComboBox(languageBox);
    for (const vsg::jobs::LanguageChoice &choice : vsg::setup::language_choices()) {
        if (choice.line_before) language_->insertSeparator(language_->count());
        language_->addItem(QString::fromStdString(choice.label), QString::fromStdString(choice.code));
    }
    language_->setCurrentIndex(qMax(0, language_->findData(QString::fromStdString(opened.custom_lang))));
    (new QFormLayout(languageBox))->addRow(tr("Language Code:"), language_);
    layout->addWidget(languageBox);

    auto *nameBox = new QGroupBox(tr("Track Name"), this);
    auto *nameRow = new QWidget(nameBox);
    auto *nameLayout = new QHBoxLayout(nameRow);
    nameLayout->setContentsMargins(0, 0, 0, 0);
    name_ = new QLineEdit(QString::fromStdString(opened.custom_name), nameRow);
    savedNames_ = new QPushButton(tr("Saved…"), nameRow);
    savedNames_->setToolTip(tr("Pick a name from your saved custom track names."));
    savedNames_->setVisible(offer_.saved_names);
    connect(savedNames_, &QPushButton::clicked, this, [this] { openSavedNames(); });
    nameLayout->addWidget(name_);
    nameLayout->addWidget(savedNames_);
    (new QFormLayout(nameBox))->addRow(tr("Custom Name:"), nameRow);
    layout->addWidget(nameBox);

    audio_ = new QGroupBox(tr("Audio Options"), this);
    flac_ = new QCheckBox(tr("Convert to FLAC (lossless, max compression)"), audio_);
    flac_->setChecked(opened.convert_to_flac);
    flac_->setEnabled(offer_.to_flac);
    flac_->setToolTip(
        offer_.to_flac ? tr("Losslessly re-encode this track to FLAC (verified bit-identical), with its delay and end "
                            "trim cut to the "
                            "sample. Object-based audio (Atmos/DTS:X) and lossy DTS profiles are skipped at run time.\n"
                            "Unticked, the track keeps its codec and the app cuts it in whole frames instead. For "
                            "TrueHD, FLAC keeps only "
                            "the top mix: the disc's own stereo / 5.1 mixes are not kept.")
                       : tr("Only lossless codecs (PCM, TrueHD, DTS-HD MA) can be converted to FLAC without quality "
                            "loss. This track "
                            "keeps its codec; the app cuts it in whole frames at the start and, with the end trim on, "
                            "at the video end."));
    (new QVBoxLayout(audio_))->addWidget(flac_);
    audio_->setVisible(offer_.audio_options);
    layout->addWidget(audio_);

    subtitles_ = new QGroupBox(tr("Subtitle Options"), this);
    ocr_ = new QCheckBox(tr("Perform OCR"), subtitles_);
    toAss_ = new QCheckBox(tr("Convert to ASS (SRT only)"), subtitles_);
    rescale_ = new QCheckBox(tr("Rescale to video resolution"), subtitles_);
    size_ = new QDoubleSpinBox(subtitles_);
    size_->setRange(0.1, 10.0);
    size_->setSingleStep(0.1);
    size_->setDecimals(2);
    size_->setPrefix(tr("Size multiplier: "));
    size_->setSuffix(QStringLiteral("x"));
    syncExclusions_ = new QPushButton(tr("Configure Frame Sync Exclusions..."), subtitles_);
    syncExclusions_->setEnabled(false); // its window is not built yet
    syncExclusions_->setToolTip(tr("Not built yet"));
    ocr_->setChecked(opened.perform_ocr);
    ocr_->setEnabled(offer_.ocr);
    toAss_->setChecked(opened.convert_to_ass);
    toAss_->setEnabled(offer_.to_ass);
    rescale_->setChecked(opened.rescale);
    size_->setValue(opened.size_multiplier);
    syncExclusions_->setVisible(offer_.sync_exclusions);
    auto *subtitleLayout = new QVBoxLayout(subtitles_);
    subtitleLayout->addWidget(ocr_);
    subtitleLayout->addWidget(toAss_);
    subtitleLayout->addWidget(rescale_);
    subtitleLayout->addWidget(size_);
    subtitleLayout->addWidget(syncExclusions_);
    subtitles_->setVisible(offer_.subtitle_options);
    layout->addWidget(subtitles_);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

vsg::jobs::TrackSettings TrackSettingsDialog::values() const {
    vsg::jobs::TrackSettings out;
    out.custom_lang = language_->currentData().toString().toStdString();
    out.custom_name = name_->text().toStdString();
    out.perform_ocr = ocr_->isChecked();
    out.convert_to_ass = toAss_->isChecked();
    out.convert_to_flac = flac_->isChecked();
    out.rescale = rescale_->isChecked();
    out.size_multiplier = size_->value();
    return out;
}

void TrackSettingsDialog::openSavedNames() {
    auto *dialog = new TrackNamesDialog(names_, true, offer_.audio_options, name_->text(), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        if (!dialog->selectedName().isEmpty()) name_->setText(dialog->selectedName());
    });
    dialog->open();
}

bool TrackSettingsDialog::testStep(const QJsonObject &step) {
    const QString what = step.value(QStringLiteral("do")).toString();
    if (what == QLatin1String("track-set")) {
        // a control changed as a user changes it; one that is greyed out or not shown takes no change
        const QString name = step.value(QStringLiteral("name")).toString();
        const QJsonValue value = step.value(QStringLiteral("value"));
        QCheckBox *box = name == QLatin1String("flac")      ? flac_
                         : name == QLatin1String("ocr")     ? ocr_
                         : name == QLatin1String("to_ass")  ? toAss_
                         : name == QLatin1String("rescale") ? rescale_
                                                            : nullptr;
        if (box) {
            if (box->isEnabled() && box->isVisibleTo(this) && box->isChecked() != value.toBool()) box->click();
            return true;
        }
        if (name == QLatin1String("size")) {
            if (size_->isVisibleTo(this)) size_->setValue(value.toDouble());
            return true;
        }
        if (name == QLatin1String("language")) {
            const int index = language_->findData(value.toString());
            if (index < 0) return false;
            language_->setCurrentIndex(index);
            return true;
        }
        if (name == QLatin1String("name")) {
            name_->setText(value.toString());
            return true;
        }
        return false;
    }
    if (what == QLatin1String("track-saved")) {
        if (savedNames_->isVisibleTo(this)) savedNames_->click();
        return true;
    }
    if (what == QLatin1String("track-ok")) {
        accept();
        return true;
    }
    if (what == QLatin1String("track-cancel")) {
        reject();
        return true;
    }
    return false;
}

QJsonObject TrackSettingsDialog::state() const {
    auto box = [this](const QCheckBox *b) {
        return QJsonObject{{QStringLiteral("shown"), b->isVisibleTo(this)},
                           {QStringLiteral("enabled"), b->isEnabled()},
                           {QStringLiteral("on"), b->isChecked()}};
    };
    return {
        {QStringLiteral("title"), windowTitle()},
        {QStringLiteral("language"), language_->currentData().toString()},
        {QStringLiteral("language_shown"), language_->currentText()},
        {QStringLiteral("languages"), language_->count()},
        {QStringLiteral("name"), name_->text()},
        {QStringLiteral("saved_names"), savedNames_->isVisibleTo(this)},
        {QStringLiteral("audio"), audio_->isVisibleTo(this)},
        {QStringLiteral("subtitles"), subtitles_->isVisibleTo(this)},
        {QStringLiteral("flac"), box(flac_)},
        {QStringLiteral("ocr"), box(ocr_)},
        {QStringLiteral("to_ass"), box(toAss_)},
        {QStringLiteral("rescale"), box(rescale_)},
        {QStringLiteral("size"), size_->value()},
        {QStringLiteral("sync_exclusions"), QJsonObject{{QStringLiteral("shown"), syncExclusions_->isVisibleTo(this)},
                                                        {QStringLiteral("enabled"), syncExclusions_->isEnabled()}}}};
}
