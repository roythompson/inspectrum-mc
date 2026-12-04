/*
 *  Copyright (C) 2015, Mike Walters <mike@flomp.net>
 *  Copyright (C) 2015, Jared Boone <jared@sharebrained.com>
 *  Copyright (C) 2026, Roy Thompson
 *
 *  This file is part of inspectrum.
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "spectrogramcontrols.h"
#include <QAction>
#include <QDoubleValidator>
#include <QIntValidator>
#include <QFileDialog>
#include <QSettings>
#include <QLabel>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QSignalBlocker>
#include <cmath>
#include "collectionchannelcolor.h"
#include "spectrogramdecimation.h"
#include "util.h"

SpectrogramControls::SpectrogramControls(const QString & title, QWidget * parent)
    : QDockWidget::QDockWidget(title, parent)
{
    widget = new QWidget(this);
    widget->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout = new QFormLayout(widget);

    fileOpenButton = new QPushButton("Open file...", widget);
    layout->addRow(fileOpenButton);

    sampleRate = new QLineEdit();
    auto double_validator = new QDoubleValidator(this);
    double_validator->setBottom(0.0);
    sampleRate->setValidator(double_validator);
    auto sampleRateWidget = new QWidget(widget);
    auto sampleRateLayout = new QHBoxLayout(sampleRateWidget);
    sampleRateLayout->setContentsMargins(0, 0, 0, 0);
    sampleRateLayout->addWidget(sampleRate, 1);
    metadataButton = new QToolButton(sampleRateWidget);
    metadataButton->setObjectName(QStringLiteral("metadataButton"));
    metadataButton->setText(tr("Metadata"));
    metadataButton->setEnabled(false);
    sampleRateLayout->addWidget(metadataButton);
    layout->addRow(new QLabel(tr("Sample rate:")), sampleRateWidget);

    collectionGroupBox = new QGroupBox(tr("Collection channels"), widget);
    collectionGroupBox->setSizePolicy(
        QSizePolicy::Ignored, QSizePolicy::Preferred);
    collectionLayout = new QVBoxLayout(collectionGroupBox);
    auto collectionModeWidget = new QWidget(collectionGroupBox);
    auto collectionModeLayout = new QHBoxLayout(collectionModeWidget);
    collectionModeLayout->setContentsMargins(0, 0, 0, 0);
    collectionLayoutComboBox = new QComboBox(collectionModeWidget);
    collectionLayoutComboBox->addItem(tr("Stacked"));
    collectionLayoutComboBox->addItem(tr("Overlay"));
    collectionModeLayout->addWidget(new QLabel(tr("Layout:"), collectionModeWidget));
    collectionModeLayout->addWidget(collectionLayoutComboBox, 1);
    collectionLayout->addWidget(collectionModeWidget);
    collectionColorizeCheckBox = new QCheckBox(tr("Colorize channels"), collectionGroupBox);
    collectionColorizeCheckBox->setEnabled(false);
    collectionLayout->addWidget(collectionColorizeCheckBox);
    auto overlayColorModeWidget = new QWidget(collectionGroupBox);
    auto overlayColorModeLayout = new QHBoxLayout(overlayColorModeWidget);
    overlayColorModeLayout->setContentsMargins(0, 0, 0, 0);
    collectionOverlayColorModeComboBox = new QComboBox(overlayColorModeWidget);
    collectionOverlayColorModeComboBox->addItem(tr("Dominant channel"));
    collectionOverlayColorModeComboBox->addItem(tr("RGB mix"));
    collectionOverlayColorModeComboBox->addItem(tr("Blended hues"));
    collectionOverlayColorModeComboBox->setToolTip(tr(
        "Dominant shows the strongest channel hue; RGB mix is most useful "
        "with three channels; blended hues retains the original behavior."));
    overlayColorModeLayout->addWidget(
        new QLabel(tr("Overlay colors:"), overlayColorModeWidget));
    overlayColorModeLayout->addWidget(collectionOverlayColorModeComboBox, 1);
    collectionLayout->addWidget(overlayColorModeWidget);
    collectionChannelList = new QListWidget(collectionGroupBox);
    collectionChannelList->setObjectName(QStringLiteral("collectionChannelList"));
    collectionChannelList->setDragDropMode(QAbstractItemView::InternalMove);
    collectionChannelList->setDefaultDropAction(Qt::MoveAction);
    collectionChannelList->setSelectionMode(QAbstractItemView::SingleSelection);
    collectionChannelList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    collectionChannelList->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    collectionChannelList->setTextElideMode(Qt::ElideRight);
    collectionChannelList->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    // Look like plain checkboxes on the panel: no frame, background or row highlight.
    collectionChannelList->setFrameShape(QFrame::NoFrame);
    collectionChannelList->setAttribute(Qt::WA_MacShowFocusRect, false);
    collectionChannelList->viewport()->setAutoFillBackground(false);
    QPalette channelListPalette = collectionChannelList->palette();
    channelListPalette.setColor(QPalette::Base, Qt::transparent);
    channelListPalette.setColor(QPalette::Highlight, Qt::transparent);
    channelListPalette.setColor(QPalette::HighlightedText,
                                channelListPalette.color(QPalette::Text));
    collectionChannelList->setPalette(channelListPalette);
    collectionLayout->addWidget(collectionChannelList);
    collectionGroupBox->setVisible(false);
    layout->addRow(collectionGroupBox);

    // Spectrogram settings
    layout->addRow(new QLabel()); // TODO: find a better way to add an empty row?
    layout->addRow(new QLabel(tr("<b>Spectrogram</b>")));

    fftSizeSlider = new QSlider(Qt::Horizontal, widget);
    fftSizeSlider->setRange(4, 13);
    fftSizeSlider->setPageStep(1);

    layout->addRow(new QLabel(tr("FFT size:")), fftSizeSlider);

    zoomLevelSlider = new QSlider(Qt::Horizontal, widget);
    zoomLevelSlider->setRange(0,
                              SpectrogramDecimation::maximumZoomExponent);
    zoomLevelSlider->setPageStep(1);
    zoomLevelSlider->setTracking(false);
    zoomLevelSlider->setToolTip(
        tr("Native zoom updates while dragging; max-hold zoom applies on release. "
           "Double-click the spectrogram to fit the whole file."));
    auto zoomWidget = new QWidget(widget);
    auto zoomLayout = new QHBoxLayout(zoomWidget);
    zoomLayout->setContentsMargins(0, 0, 0, 0);
    zoomLayout->addWidget(zoomLevelSlider, 1);
    zoomLevelLabel = new QLabel(zoomWidget);
    zoomLevelLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    zoomLevelLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    zoomLayout->addWidget(zoomLevelLabel);
    layout->addRow(new QLabel(tr("Zoom:")), zoomWidget);

    powerMaxSlider = new QSlider(Qt::Horizontal, widget);
    powerMaxSlider->setRange(-140, 10);
    layout->addRow(new QLabel(tr("Power max:")), powerMaxSlider);

    powerMinSlider = new QSlider(Qt::Horizontal, widget);
    powerMinSlider->setRange(-140, 10);
    layout->addRow(new QLabel(tr("Power min:")), powerMinSlider);

    scalesCheckBox = new QCheckBox(widget);
    scalesCheckBox->setCheckState(Qt::Checked);
    layout->addRow(new QLabel(tr("Scales:")), scalesCheckBox);

    tuneFrequency = new QLineEdit(widget);
    auto frequencyValidator = new QDoubleValidator(0.0, 1.0e15, 6, tuneFrequency);
    frequencyValidator->setNotation(QDoubleValidator::ScientificNotation);
    tuneFrequency->setValidator(frequencyValidator);
    tuneFrequency->setPlaceholderText(tr("Enter frequency in Hz"));
    tuneFrequency->setToolTip(tr(
        "SigMF tune frequency. When metadata is unavailable, enter a center "
        "frequency in hertz to enable absolute frequency labels."));
    layout->addRow(new QLabel(tr("Tune frequency:")), tuneFrequency);

    absoluteFrequencyCheckBox = new QCheckBox(widget);
    absoluteFrequencyCheckBox->setObjectName(
        QStringLiteral("absoluteFrequencyCheckBox"));
    absoluteFrequencyCheckBox->setEnabled(false);
    absoluteFrequencyCheckBox->setToolTip(tr(
        "Show absolute RF frequency instead of offsets from the center frequency."));
    layout->addRow(new QLabel(tr("Absolute frequency:")),
                   absoluteFrequencyCheckBox);

    fixedFrequencyViewCheckBox = new QCheckBox(widget);
    fixedFrequencyViewCheckBox->setEnabled(false);
    fixedFrequencyViewCheckBox->setToolTip(tr(
        "Place every tuned passband on one shared absolute-frequency axis. "
        "Frequencies outside the instantaneous tuned bandwidth are left blank."));
    layout->addRow(new QLabel(tr("Fixed RF span:")),
                   fixedFrequencyViewCheckBox);

    hoverTimeLabel = new QLabel(tr("—"), widget);
    hoverTimeLabel->setObjectName(QStringLiteral("hoverTimeValue"));
    hoverTimeLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    hoverTimeLabel->setWordWrap(true);
    hoverTimeLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    hoverTimeLabel->setToolTip(tr(
        "Timeline time at the center of the spectrogram pixel under the pointer."));

    hoverUtcTimeLabel = new QLabel(tr("—"), widget);
    hoverUtcTimeLabel->setObjectName(QStringLiteral("hoverUtcTimeValue"));
    hoverUtcTimeLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    hoverUtcTimeLabel->setWordWrap(true);
    hoverUtcTimeLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    hoverUtcTimeLabel->setToolTip(tr(
        "UTC time calculated from the closest timestamped SigMF capture or annotation."));

    hoverFrequencyLabel = new QLabel(tr("—"), widget);
    hoverFrequencyLabel->setObjectName(QStringLiteral("hoverFrequencyValue"));
    hoverFrequencyLabel->setSizePolicy(
        QSizePolicy::Expanding, QSizePolicy::Preferred);
    hoverFrequencyLabel->setWordWrap(true);
    hoverFrequencyLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    hoverFrequencyLabel->setToolTip(tr(
        "Absolute frequency at the spectrogram row under the pointer."));
    hoverPowerLabel = new QLabel(tr("—"), widget);
    hoverPowerLabel->setObjectName(QStringLiteral("hoverPowerValue"));
    hoverPowerLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    hoverPowerLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    hoverPowerLabel->setToolTip(tr(
        "Power of the spectrogram pixel under the pointer, on the same dB scale "
        "as Power max and Power min."));

    // Keep readouts usable when the Controls dock is narrow. A normal two-
    // column QFormLayout may legally collapse its field column to zero when
    // the dock is resized; spanning rows give each value the full pane width.
    const auto addHoverReadout = [this](const QString &title, QLabel *value) {
        auto row = new QWidget(widget);
        auto rowLayout = new QVBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(1);
        rowLayout->addWidget(new QLabel(title, row));
        rowLayout->addWidget(value);
        layout->addRow(row);
    };
    addHoverReadout(tr("Hover time:"), hoverTimeLabel);
    addHoverReadout(tr("Hover UTC:"), hoverUtcTimeLabel);
    addHoverReadout(tr("Hover frequency:"), hoverFrequencyLabel);
    addHoverReadout(tr("Hover power:"), hoverPowerLabel);

    // Time selection settings
    layout->addRow(new QLabel()); // TODO: find a better way to add an empty row?
    layout->addRow(new QLabel(tr("<b>Time selection</b>")));

    cursorsCheckBox = new QCheckBox(widget);
    layout->addRow(new QLabel(tr("Enable cursors:")), cursorsCheckBox);

    cursorSymbolsSpinBox = new QSpinBox();
    cursorSymbolsSpinBox->setMinimum(1);
    cursorSymbolsSpinBox->setMaximum(99999);
    layout->addRow(new QLabel(tr("Symbols:")), cursorSymbolsSpinBox);

    rateLabel = new QLabel();
    layout->addRow(new QLabel(tr("Rate:")), rateLabel);

    periodLabel = new QLabel();
    layout->addRow(new QLabel(tr("Period:")), periodLabel);

    symbolRateLabel = new QLabel();
    layout->addRow(new QLabel(tr("Symbol rate:")), symbolRateLabel);

    symbolPeriodLabel = new QLabel();
    layout->addRow(new QLabel(tr("Symbol period:")), symbolPeriodLabel);

    // SigMF selection settings
    layout->addRow(new QLabel()); // TODO: find a better way to add an empty row?
    layout->addRow(new QLabel(tr("<b>SigMF Control</b>")));

    annosCheckBox = new QCheckBox(widget);
    layout->addRow(new QLabel(tr("Display Annotations:")), annosCheckBox);
    commentsCheckBox = new QCheckBox(widget);
    layout->addRow(new QLabel(tr("Display tooltips:")), commentsCheckBox);

    widget->setLayout(layout);
    auto scrollArea = new QScrollArea(this);
    scrollArea->setObjectName(QStringLiteral("controlsScrollArea"));
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scrollArea->setMinimumSize(0, 0);
    scrollArea->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    scrollArea->setWidget(widget);
    setWidget(scrollArea);

    connect(fftSizeSlider, &QSlider::valueChanged, this, &SpectrogramControls::fftSizeChanged);
    connect(zoomLevelSlider, &QSlider::valueChanged, this, &SpectrogramControls::zoomLevelChanged);
    connect(zoomLevelSlider, &QSlider::sliderMoved, this,
            [this](int exponent) {
                updateZoomLevelLabel(exponent, exponent < 0);
                if (exponent >= 0)
                    applyZoomExponent(exponent);
            });
    connect(fileOpenButton, &QPushButton::clicked, this, &SpectrogramControls::fileOpenButtonClicked);
    connect(cursorsCheckBox, &QCheckBox::stateChanged, this, &SpectrogramControls::cursorsStateChanged);
    connect(powerMinSlider, &QSlider::valueChanged, this, &SpectrogramControls::powerMinChanged);
    connect(powerMaxSlider, &QSlider::valueChanged, this, &SpectrogramControls::powerMaxChanged);
    connect(absoluteFrequencyCheckBox, &QCheckBox::toggled,
            this, [this](bool checked) {
                fixedFrequencyViewCheckBox->setEnabled(
                    checked && absoluteFrequencyCheckBox->isEnabled());
                if (!checked)
                    fixedFrequencyViewCheckBox->setChecked(false);
                emit absoluteFrequencyScaleChanged(checked);
            });
    connect(fixedFrequencyViewCheckBox, &QCheckBox::toggled,
            this, &SpectrogramControls::fixedFrequencyViewChanged);
    connect(tuneFrequency, &QLineEdit::textChanged,
            this, &SpectrogramControls::tuneFrequencyChanged);
    connect(collectionLayoutComboBox,
            static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
            this, [this](int index) {
                updateCollectionColorControls();
                updateCollectionChannelColors();
                emit collectionOverlayChanged(index == 1);
            });
    connect(collectionColorizeCheckBox, &QCheckBox::toggled, this,
            [this](bool checked) {
                updateCollectionColorControls();
                updateCollectionChannelColors();
                emit collectionOverlayColorizedChanged(checked);
            });
    connect(collectionOverlayColorModeComboBox,
            static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
            this, [this](int index) {
                updateCollectionChannelColors();
                emit collectionOverlayColorModeChanged(index);
            });
    connect(collectionChannelList, &QListWidget::itemChanged, this,
            [this](QListWidgetItem *item) {
                if (updatingCollectionChannelList)
                    return;
                emit collectionChannelVisibilityChanged(
                    item->data(Qt::UserRole).toInt(),
                    item->checkState() == Qt::Checked);
            });
    // Dragging needs a selected row, but a lasting one would hide its channel color.
    connect(collectionChannelList, &QListWidget::itemClicked,
            collectionChannelList, &QListWidget::clearSelection);
    // Depending on the Qt version a drop is reported as a move or as an
    // insert followed by a remove, so every row change is checked.
    const auto model = collectionChannelList->model();
    connect(model, &QAbstractItemModel::rowsMoved,
            this, [this] { collectionChannelListRowsChanged(); });
    connect(model, &QAbstractItemModel::rowsInserted,
            this, [this] { collectionChannelListRowsChanged(); });
    connect(model, &QAbstractItemModel::rowsRemoved,
            this, [this] { collectionChannelListRowsChanged(); });
}

void SpectrogramControls::setFrequencyInformation(
    bool available, double centerFrequencyHz, bool selectAbsoluteByDefault)
{
    {
        const QSignalBlocker blocker(tuneFrequency);
        tuneFrequency->setReadOnly(available);
        tuneFrequency->setText(
            available ? QString::number(centerFrequencyHz, 'g', 15) : QString());
    }
    absoluteFrequencyCheckBox->setEnabled(available);
    if (!available) {
        absoluteFrequencyCheckBox->setChecked(false);
        fixedFrequencyViewCheckBox->setChecked(false);
    } else if (selectAbsoluteByDefault) {
        absoluteFrequencyCheckBox->setChecked(true);
        fixedFrequencyViewCheckBox->setChecked(false);
    }
    fixedFrequencyViewCheckBox->setEnabled(
        available && absoluteFrequencyCheckBox->isChecked());
    emit frequencyOverrideChanged(0.0, false);
}

void SpectrogramControls::tuneFrequencyChanged(const QString &text)
{
    bool parsed = false;
    const double frequencyHz = text.toDouble(&parsed);
    const bool valid = parsed && !text.trimmed().isEmpty()
        && tuneFrequency->hasAcceptableInput();
    absoluteFrequencyCheckBox->setEnabled(valid);
    if (!valid) {
        absoluteFrequencyCheckBox->setChecked(false);
        fixedFrequencyViewCheckBox->setChecked(false);
    }
    fixedFrequencyViewCheckBox->setEnabled(
        valid && absoluteFrequencyCheckBox->isChecked());
    emit frequencyOverrideChanged(frequencyHz, valid);
}

void SpectrogramControls::setCollectionChannels(
    const QStringList &labels, bool preserveSettings)
{
    std::vector<bool> previousVisibility(
        static_cast<std::size_t>(collectionChannelList->count()), true);
    for (int row = 0; row < collectionChannelList->count(); ++row) {
        const auto item = collectionChannelList->item(row);
        previousVisibility[static_cast<std::size_t>(item->data(Qt::UserRole).toInt())]
            = item->checkState() == Qt::Checked;
    }
    const QList<int> previousOrder = collectionChannelOrder;
    clearCollectionChannels();

    if (!preserveSettings) {
        const QSignalBlocker blocker(collectionLayoutComboBox);
        collectionLayoutComboBox->setCurrentIndex(0);
        {
            const QSignalBlocker colorBlocker(collectionColorizeCheckBox);
            collectionColorizeCheckBox->setChecked(false);
        }
        {
            const QSignalBlocker modeBlocker(collectionOverlayColorModeComboBox);
            collectionOverlayColorModeComboBox->setCurrentIndex(
                static_cast<int>(CollectionOverlayColorMode::DominantChannel));
        }
    }
    collectionColorizeCheckBox->setEnabled(!labels.isEmpty());
    updateCollectionColorControls();

    // Added files keep the user's order and join at the bottom.
    QList<int> order;
    if (preserveSettings) {
        for (int channel : previousOrder) {
            if (channel < labels.size())
                order.append(channel);
        }
    }
    for (int channel = order.size(); channel < labels.size(); ++channel)
        order.append(channel);

    updatingCollectionChannelList = true;
    for (int channel : order) {
        auto item = new QListWidgetItem(labels[channel]);
        item->setData(Qt::UserRole, channel);
        item->setToolTip(labels[channel]);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable
                       | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled);
        item->setCheckState(
            channel >= static_cast<int>(previousVisibility.size())
                || previousVisibility[static_cast<std::size_t>(channel)]
            ? Qt::Checked : Qt::Unchecked);
        collectionChannelList->addItem(item);
    }
    collectionChannelOrder = order;
    updatingCollectionChannelList = false;
    resizeCollectionChannelList();
    collectionGroupBox->setVisible(!labels.isEmpty());
    updateCollectionChannelColors();
}

void SpectrogramControls::clearCollectionChannels()
{
    updatingCollectionChannelList = true;
    collectionChannelList->clear();
    updatingCollectionChannelList = false;
    collectionChannelOrder.clear();
    collectionGroupBox->setVisible(false);
}

QListWidgetItem *SpectrogramControls::collectionChannelItem(int channel) const
{
    for (int row = 0; row < collectionChannelList->count(); ++row) {
        if (collectionChannelList->item(row)->data(Qt::UserRole).toInt() == channel)
            return collectionChannelList->item(row);
    }
    return nullptr;
}

QList<int> SpectrogramControls::collectionChannelListOrder() const
{
    QList<int> order;
    for (int row = 0; row < collectionChannelList->count(); ++row)
        order.append(collectionChannelList->item(row)->data(Qt::UserRole).toInt());
    return order;
}

void SpectrogramControls::collectionChannelListRowsChanged()
{
    if (updatingCollectionChannelList
        || collectionChannelList->count() != collectionChannelOrder.size())
        return;
    const QList<int> order = collectionChannelListOrder();
    if (order == collectionChannelOrder)
        return;
    collectionChannelOrder = order;
    collectionChannelList->clearSelection();
    emit collectionChannelOrderChanged(order);
}

void SpectrogramControls::setCollectionChannelOrder(const QList<int> &order)
{
    if (order.size() != collectionChannelList->count() || order == collectionChannelOrder)
        return;
    std::vector<QListWidgetItem *> items;
    for (int channel : order) {
        const auto item = collectionChannelItem(channel);
        if (!item)
            return;
        items.push_back(item);
    }
    updatingCollectionChannelList = true;
    while (collectionChannelList->count() > 0)
        collectionChannelList->takeItem(0);
    for (auto item : items)
        collectionChannelList->addItem(item);
    collectionChannelOrder = order;
    updatingCollectionChannelList = false;
}

void SpectrogramControls::resizeCollectionChannelList()
{
    int height = 2 * collectionChannelList->frameWidth();
    for (int row = 0; row < collectionChannelList->count(); ++row)
        height += collectionChannelList->sizeHintForRow(row);
    collectionChannelList->setFixedHeight(height);
}

void SpectrogramControls::updateCollectionChannelColors()
{
    const bool colorized = collectionColorizeCheckBox->isChecked();
    const bool rgbMix = collectionLayoutComboBox->currentIndex() == 1
        && collectionOverlayColorModeComboBox->currentIndex()
            == static_cast<int>(CollectionOverlayColorMode::RgbMix);
    updatingCollectionChannelList = true;
    for (int row = 0; row < collectionChannelList->count(); ++row) {
        const auto item = collectionChannelList->item(row);
        const auto channel = static_cast<std::size_t>(item->data(Qt::UserRole).toInt());
        const char *color = rgbMix ? collectionRgbChannelColorName(channel)
                                   : collectionChannelColorName(channel);
        item->setData(Qt::ForegroundRole,
                      colorized ? QVariant(QColor(color)) : QVariant());
    }
    updatingCollectionChannelList = false;
}

void SpectrogramControls::updateCollectionColorControls()
{
    collectionOverlayColorModeComboBox->setEnabled(
        collectionLayoutComboBox->currentIndex() == 1
        && collectionColorizeCheckBox->isChecked());
}

void SpectrogramControls::clearCursorLabels()
{
    periodLabel->setText("");
    rateLabel->setText("");
    symbolPeriodLabel->setText("");
    symbolRateLabel->setText("");
}

void SpectrogramControls::cursorsStateChanged(int state)
{
    if (state == Qt::Unchecked) {
        clearCursorLabels();
    }
}

void SpectrogramControls::setDefaults()
{
    fftOrZoomChanged();

    cursorsCheckBox->setCheckState(Qt::Unchecked);
    cursorSymbolsSpinBox->setValue(1);

    annosCheckBox->setCheckState(Qt::Checked);
    commentsCheckBox->setCheckState(Qt::Checked);

    // Try to set the sample rate from the last-used value
    QSettings settings;
    int savedSampleRate = settings.value("SampleRate", 8000000).toInt();
    sampleRate->setText(QString::number(savedSampleRate));
    fftSizeSlider->setValue(settings.value("FFTSize", 9).toInt());
    powerMaxSlider->setValue(settings.value("PowerMax", 0).toInt());
    powerMinSlider->setValue(settings.value("PowerMin", -100).toInt());
    resetTimeZoom();
}

void SpectrogramControls::resetTimeZoom()
{
    QSettings settings;
    settings.setValue("ZoomLevel", 0);
    zoomLevelSlider->setValue(0);
    updateZoomLevelLabel(0);
}

void SpectrogramControls::fftOrZoomChanged(void)
{
    applyZoomExponent(zoomLevelSlider->value());
}

void SpectrogramControls::applyZoomExponent(int exponent)
{
    const int fftSize = pow(2, fftSizeSlider->value());
    const int zoomLevel = exponent >= 0 ? std::min(fftSize, 1 << exponent) : 1;
    const int timeDecimation = decimationForZoomExponent(exponent);
    updateZoomLevelLabel(exponent);
    emit fftOrZoomChanged(fftSize, zoomLevel, timeDecimation);
}

int SpectrogramControls::decimationForZoomExponent(int exponent) const
{
    if (exponent == fitZoomExponent)
        return fitTimeDecimation;
    return SpectrogramDecimation::timeDecimationForExponent(exponent);
}

void SpectrogramControls::updateZoomLevelLabel(int exponent, bool preview)
{
    const int fftSize = 1 << fftSizeSlider->value();
    const int zoomLevel = exponent >= 0 ? std::min(fftSize, 1 << exponent) : 1;
    const int timeDecimation = decimationForZoomExponent(exponent);
    const QString suffix = preview ? tr(" · release to apply") : QString();
    if (timeDecimation > 1) {
        const QString prefix = exponent == fitZoomExponent ? tr("Fit · ")
                                                           : QString();
        zoomLevelLabel->setText(
            prefix + tr("1:%1 max-hold").arg(timeDecimation) + suffix);
        zoomLevelLabel->setStyleSheet("QLabel { color: #ffb000; font-weight: bold; }");
    } else {
        const QString level = zoomLevel == 1 ? tr("1:1 native")
                                              : tr("%1x").arg(zoomLevel);
        zoomLevelLabel->setText(level + suffix);
        zoomLevelLabel->setStyleSheet(QString());
    }
}

void SpectrogramControls::fftSizeChanged(int value)
{
    QSettings settings;
    settings.setValue("FFTSize", value);
    fftOrZoomChanged();
}

void SpectrogramControls::zoomLevelChanged(int value)
{
    QSettings settings;
    settings.setValue("ZoomLevel", value);
    fftOrZoomChanged();
}

void SpectrogramControls::powerMinChanged(int value)
{
    QSettings settings;
    settings.setValue("PowerMin", value);
}

void SpectrogramControls::powerMaxChanged(int value)
{
    QSettings settings;
    settings.setValue("PowerMax", value);
}

void SpectrogramControls::fileOpenButtonClicked()
{
    QSettings settings;
    QStringList fileNames;
    QFileDialog fileSelect(this);
    fileSelect.setFileMode(QFileDialog::ExistingFiles);
    fileSelect.setNameFilter(tr("All files (*);;"
                "SigMF Collections (*.sigmf-collection);;"
                "SigMF Recordings (*.sigmf-meta *.sigmf-data);;"
                "complex<float> file (*.cfile *.cf32 *.fc32);;"
                "complex<int8> HackRF file (*.cs8 *.sc8 *.c8);;"
                "complex<int16> Fancy file (*.cs16 *.sc16 *.c16);;"
                "complex<uint8> RTL-SDR file (*.cu8 *.uc8)"));

    // Try and load a saved state
    {
        QByteArray savedState = settings.value("OpenFileState").toByteArray();
        fileSelect.restoreState(savedState);

        // Filter doesn't seem to be considered part of the saved state
        QString lastUsedFilter = settings.value("OpenFileFilter").toString();
        if(lastUsedFilter.size())
            fileSelect.selectNameFilter(lastUsedFilter);
    }

    if(fileSelect.exec())
    {
        fileNames = fileSelect.selectedFiles();

        // Remember the state of the dialog for the next time
        QByteArray dialogState = fileSelect.saveState();
        settings.setValue("OpenFileState", dialogState);
        settings.setValue("OpenFileFilter", fileSelect.selectedNameFilter());
    }

    if (!fileNames.isEmpty())
        emit openFiles(fileNames);
}

void SpectrogramControls::timeSelectionChanged(float time)
{
    if (cursorsCheckBox->checkState() == Qt::Checked) {
        periodLabel->setText(QString::fromStdString(formatSIValue(time)) + "s");
        rateLabel->setText(QString::fromStdString(formatSIValue(1 / time)) + "Hz");

        int symbols = cursorSymbolsSpinBox->value();
        symbolPeriodLabel->setText(QString::fromStdString(formatSIValue(time / symbols)) + "s");
        symbolRateLabel->setText(QString::fromStdString(formatSIValue(symbols / time)) + "Bd");
    }
}

void SpectrogramControls::zoomIn()
{
    zoomLevelSlider->setValue(zoomLevelSlider->value() + 1);
}

void SpectrogramControls::zoomOut()
{
    zoomLevelSlider->setValue(zoomLevelSlider->value() - 1);
}

void SpectrogramControls::setTimeZoomExponent(int exponent)
{
    zoomLevelSlider->setValue(clamp(
        exponent, zoomLevelSlider->minimum(), zoomLevelSlider->maximum()));
}

void SpectrogramControls::setMinimumTimeZoomExponent(int exponent,
                                                      int fitDecimation)
{
    const int boundedExponent = clamp(
        exponent, SpectrogramDecimation::minimumSupportedZoomExponent, 0);
    const int boundedDecimation = clamp(
        fitDecimation, 1, SpectrogramDecimation::maximumTimeDecimation);
    const bool fitChanged = boundedExponent != fitZoomExponent
        || boundedDecimation != fitTimeDecimation;
    const int previousValue = zoomLevelSlider->value();

    fitZoomExponent = boundedExponent;
    fitTimeDecimation = boundedDecimation;
    {
        const QSignalBlocker blocker(zoomLevelSlider);
        zoomLevelSlider->setMinimum(fitZoomExponent);
    }

    const bool valueWasClamped = zoomLevelSlider->value() != previousValue;
    const bool isAtFit = zoomLevelSlider->value() == fitZoomExponent;
    if (valueWasClamped || (isAtFit && fitChanged))
        applyZoomExponent(zoomLevelSlider->value());
    else
        updateZoomLevelLabel(zoomLevelSlider->value());
}

void SpectrogramControls::showCollectionChannel(int channel)
{
    if (const auto item = collectionChannelItem(channel))
        item->setCheckState(Qt::Checked);
}

void SpectrogramControls::setHoverPosition(
    quint64 sample, double timeSeconds, double frequencyHz, QString utcTime,
    bool valid, double powerDb)
{
    if (!valid) {
        hoverTimeLabel->setText(tr("—"));
        hoverUtcTimeLabel->setText(tr("—"));
        hoverFrequencyLabel->setText(tr("—"));
        hoverPowerLabel->setText(tr("—"));
        return;
    }
    hoverPowerLabel->setText(std::isfinite(powerDb)
        ? tr("%1 dB").arg(powerDb, 0, 'f', 1) : tr("—"));

    hoverTimeLabel->setText(
        tr("%1 s  (sample %2)")
            .arg(QString::number(timeSeconds, 'f', 12))
            .arg(sample));
    hoverUtcTimeLabel->setText(utcTime.isEmpty() ? tr("—") : utcTime);
    QString frequency = QString::number(frequencyHz / 1.0e6, 'f', 6);
    if (!absoluteFrequencyCheckBox->isChecked() && frequencyHz > 0.0)
        frequency.prepend(QLatin1Char('+'));
    hoverFrequencyLabel->setText(tr("%1 MHz").arg(frequency));
}

void SpectrogramControls::enableAnnotations(bool enabled) {
    // disable annotation comments checkbox when annotations are disabled
    commentsCheckBox->setEnabled(enabled);
}

void SpectrogramControls::setMetadataAction(QAction *action)
{
    metadataButton->setDefaultAction(action);
}
