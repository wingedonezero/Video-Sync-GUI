#include "SourceSettingsDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

QPointer<SourceSettingsDialog> SourceSettingsDialog::current_;

SourceSettingsDialog::SourceSettingsDialog(const vsg::jobs::SourceSettingsOffer &offer,
                                           const vsg::jobs::SourceSettings &opened, QWidget *parent)
    : QDialog(parent), offer_(offer) {
    current_ = this;
    const QString source = QString::fromStdString(offer.source);
    setWindowTitle(tr("%1 Correlation Settings").arg(source));
    setMinimumWidth(500);

    auto *layout = new QVBoxLayout(this);
    auto *trackBox = new QGroupBox(offer.is_source1 ? tr("Reference Track") : tr("%1 Audio Track").arg(source), this);
    auto *trackLayout = new QVBoxLayout(trackBox);
    auto *explanation = new QLabel(
        offer.is_source1 ? tr("Select which Source 1 audio track to use as reference for ALL correlation comparisons.\n"
                              "'Auto (Language Fallback)' uses the global Analysis Language setting.")
                         : tr("Select which audio track from %1 to use for correlation.\n"
                              "'Auto (Language Fallback)' uses the global Analysis Language setting.")
                               .arg(source),
        trackBox);
    explanation->setWordWrap(true);
    explanation->setStyleSheet(QStringLiteral("color: #666; font-size: 11px;"));
    trackLayout->addWidget(explanation);
    track_ = new QComboBox(trackBox);
    // (a track's line is long: the list is not to take the room of the label beside it)
    track_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    track_->setMinimumContentsLength(34);
    for (const vsg::jobs::SourceTrackChoice &choice : offer.tracks)
        track_->addItem(QString::fromStdString(choice.label),
                        choice.index ? QVariant(static_cast<qlonglong>(*choice.index)) : QVariant());
    auto *form = new QFormLayout;
    form->addRow(offer.is_source1 ? tr("Use as Reference:") : tr("Use %1 Track:").arg(source), track_);
    trackLayout->addLayout(form);
    layout->addWidget(trackBox);

    if (offer.separation) {
        auto *separationBox = new QGroupBox(tr("Source Separation"), this);
        auto *separationLayout = new QVBoxLayout(separationBox);
        separation_ = new QCheckBox(tr("Use Source Separation for this source"), separationBox);
        separation_->setToolTip(tr("When enabled, applies source separation to both Source 1 and this source\n"
                                   "during correlation. Uses the separation mode and model configured in Settings.\n\n"
                                   "Use this when the audio contains music or effects that interfere with correlation\n"
                                   "(e.g., WEB-DL with no clean audio source)."));
        separationLayout->addWidget(separation_);
        auto *note = new QLabel(tr("Note: Requires Source Separation Mode to be configured in Settings > Analysis."),
                                separationBox);
        note->setWordWrap(true);
        note->setStyleSheet(QStringLiteral("color: #888; font-size: 10px;"));
        separationLayout->addWidget(note);
        layout->addWidget(separationBox);
    }
    layout->addStretch();

    auto *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Reset, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Reset), &QPushButton::clicked, this, [this] { reset(); });
    layout->addWidget(buttons);

    // what the engine says the window opens with (a track the source has not is "Auto")
    const std::optional<int64_t> &chosen =
        offer.is_source1 ? opened.correlation_ref_track : opened.correlation_source_track;
    track_->setCurrentIndex(chosen ? qMax(0, track_->findData(static_cast<qlonglong>(*chosen))) : 0);
    if (separation_) separation_->setChecked(opened.use_source_separation);
}

void SourceSettingsDialog::reset() {
    track_->setCurrentIndex(0); // Auto
    if (separation_) separation_->setChecked(false);
}

vsg::jobs::SourceSettings SourceSettingsDialog::values() const {
    vsg::jobs::SourceSettings out;
    out.source = offer_.source;
    const QVariant chosen = track_->currentData();
    const std::optional<int64_t> track = chosen.isValid() ? std::optional<int64_t>(chosen.toLongLong()) : std::nullopt;
    (offer_.is_source1 ? out.correlation_ref_track : out.correlation_source_track) = track;
    out.use_source_separation = separation_ && separation_->isChecked();
    return out;
}

bool SourceSettingsDialog::testStep(const QJsonObject &step) {
    const QString what = step.value(QStringLiteral("do")).toString();
    if (what == QLatin1String("source-set")) {
        const QString name = step.value(QStringLiteral("name")).toString();
        const QJsonValue value = step.value(QStringLiteral("value"));
        if (name == QLatin1String("track")) {
            // a track of the list, by its place among the source's audio tracks (null: Auto)
            const int index = value.isNull() ? 0 : track_->findData(static_cast<qlonglong>(value.toInteger()));
            if (index < 0) return false;
            track_->setCurrentIndex(index);
            return true;
        }
        if (name == QLatin1String("separation")) {
            if (separation_ && separation_->isChecked() != value.toBool())
                separation_->click(); // (Source 1 has no such box)
            return true;
        }
        return false;
    }
    if (what == QLatin1String("source-reset")) {
        reset();
        return true;
    }
    if (what == QLatin1String("source-ok")) {
        accept();
        return true;
    }
    if (what == QLatin1String("source-cancel")) {
        reject();
        return true;
    }
    return false;
}

QJsonObject SourceSettingsDialog::state() const {
    QStringList tracks;
    for (int i = 0; i < track_->count(); ++i) tracks.append(track_->itemText(i));
    const QVariant chosen = track_->currentData();
    return {{QStringLiteral("title"), windowTitle()},
            {QStringLiteral("tracks"), QJsonArray::fromStringList(tracks)},
            {QStringLiteral("track"), chosen.isValid() ? QJsonValue(chosen.toLongLong()) : QJsonValue()},
            {QStringLiteral("track_shown"), track_->currentText()},
            {QStringLiteral("separation"), separation_ ? QJsonValue(separation_->isChecked()) : QJsonValue()}};
}
