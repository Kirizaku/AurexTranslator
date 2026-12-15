/******************************************************************************
    Copyright (C) 2026 by Daniil Nabiulin

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
******************************************************************************/

#include "overlaysettingsdialog.h"
#include "ui_overlaysettingsdialog.h"

#include "src/controllers/overlayappearance.h"
#include "src/utils/fontcatalog.h"
#include "src/utils/overlay_protocol.h"

#include <QColorDialog>
#include <QCompleter>
#include <QFileDialog>
#include <QFileInfo>
#include <QHideEvent>
#include <QJsonObject>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QShowEvent>

OverlaySettingsDialog::OverlaySettingsDialog(QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::OverlaySettingsDialog)
{
    ui->setupUi(this);

    const QList<QPair<QSlider *, QSpinBox *>> pixelRows = {
        { ui->overlayCornerRadiusSlider, ui->overlayCornerRadiusSpin },
        { ui->overlayMarginTopSlider,    ui->overlayMarginTopSpin },
        { ui->overlayMarginBottomSlider, ui->overlayMarginBottomSpin },
        { ui->overlayMarginLeftSlider,   ui->overlayMarginLeftSpin },
        { ui->overlayMarginRightSlider,  ui->overlayMarginRightSpin },
    };
    for (const auto &[slider, spin] : pixelRows) {
        connect(slider, &QSlider::valueChanged, spin, &QSpinBox::setValue);
        connect(spin, &QSpinBox::valueChanged, slider, &QSlider::setValue);
    }

    const QList<QPair<QSlider *, QDoubleSpinBox *>> zoneRows = {
        { ui->overlayZoneXSlider, ui->overlayZoneXSpin },
        { ui->overlayZoneYSlider, ui->overlayZoneYSpin },
        { ui->overlayZoneWSlider, ui->overlayZoneWSpin },
        { ui->overlayZoneHSlider, ui->overlayZoneHSpin },
    };
    for (const auto &[slider, spin] : zoneRows) {
        connect(slider, &QSlider::valueChanged, spin, [spin](int v) {
            const double d = v / 100.0;
            if (qAbs(spin->value() - d) > 0.005) spin->setValue(d);
        });
        connect(spin, &QDoubleSpinBox::valueChanged, slider, [slider](double v) {
            slider->setValue(qRound(v * 100.0));
        });
    }
    setupAppearanceControls();
    updateOverlayColorButton(ui->overlayTextColorButton, m_textColor);
    updateOverlayColorButton(ui->overlayBgColorButton, m_backgroundColor);
    syncOverlayTransparencySlider();
}

OverlaySettingsDialog::~OverlaySettingsDialog()
{
    delete ui;
}

void OverlaySettingsDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    emit previewRequested();
}

void OverlaySettingsDialog::hideEvent(QHideEvent *event)
{
    QDialog::hideEvent(event);
    emit previewFinished();
}

void OverlaySettingsDialog::setupAppearanceControls()
{
    connect(ui->overlayTextColorButton, &QPushButton::clicked, this, &OverlaySettingsDialog::pickOverlayTextColor);
    connect(ui->overlayBgColorButton, &QPushButton::clicked, this, &OverlaySettingsDialog::pickOverlayBgColor);
    connect(ui->overlayTransparencySlider, &QSlider::valueChanged, this, &OverlaySettingsDialog::onOverlayTransparencyChanged);

    const auto saveAppearance = [this](int command) {
        return [this, command] {
            emit appearanceEditFinished(command);
        };
    };
    const auto saveOnSliderEdit = [this](QSlider *slider, const auto &save) {
        connect(slider, &QSlider::sliderReleased, this, save);
        connect(slider, &QSlider::valueChanged, this, [slider, save] {
            if (slider->hasFocus() && !slider->isSliderDown())
                save();
        });
    };

    saveOnSliderEdit(ui->overlayCornerRadiusSlider, saveAppearance(AT_OVERLAY_CMD_SET_CORNER_RADIUS));
    for (auto *slider : {ui->overlayMarginTopSlider, ui->overlayMarginBottomSlider,
                          ui->overlayMarginLeftSlider, ui->overlayMarginRightSlider}) {
        saveOnSliderEdit(slider, saveAppearance(AT_OVERLAY_CMD_SET_MARGINS));
    }

    const auto savePosition = [this] { emit positionEditFinished(); };
    connect(ui->overlayZoneModeCombo, &QComboBox::activated, this, savePosition);
    for (auto *spin : {ui->overlayZoneXSpin, ui->overlayZoneYSpin,
                       ui->overlayZoneWSpin, ui->overlayZoneHSpin}) {
        connect(spin, &QDoubleSpinBox::editingFinished, this, savePosition);
    }

    for (auto *slider : {ui->overlayZoneXSlider, ui->overlayZoneYSlider,
                          ui->overlayZoneWSlider, ui->overlayZoneHSlider}) {
        saveOnSliderEdit(slider, savePosition);
    }

    connect(ui->overlayTransparencySlider, &QSlider::sliderReleased, this,
            saveAppearance(AT_OVERLAY_CMD_SET_TRANSPARENCY));
    connect(ui->overlayTransparencySlider, &QSlider::valueChanged, this, [this] {
        if (!ui->overlayTransparencySlider->isSliderDown())
            emit appearanceEditFinished(AT_OVERLAY_CMD_SET_TRANSPARENCY);
    });

    connect(ui->overlayFontSizeSpin, &QSpinBox::editingFinished, this,
            saveAppearance(AT_OVERLAY_CMD_SET_FONT_SIZE));
    connect(ui->overlayFontSizeAutoRadio, &QRadioButton::clicked, this,
            saveAppearance(AT_OVERLAY_CMD_SET_FONT_SIZE));
    connect(ui->overlayFontSizeManualRadio, &QRadioButton::clicked, this,
            saveAppearance(AT_OVERLAY_CMD_SET_FONT_SIZE));

    connect(ui->overlayCornerRadiusSpin, &QSpinBox::editingFinished, this,
            saveAppearance(AT_OVERLAY_CMD_SET_CORNER_RADIUS));
    connect(ui->overlayAlignmentCombo, &QComboBox::activated, this,
            saveAppearance(AT_OVERLAY_CMD_SET_ALIGN));
    for (auto *margin : {ui->overlayMarginTopSpin, ui->overlayMarginBottomSpin,
                         ui->overlayMarginLeftSpin, ui->overlayMarginRightSpin}) {
        connect(margin, &QSpinBox::editingFinished, this, saveAppearance(AT_OVERLAY_CMD_SET_MARGINS));
    }

    for (auto *check : {ui->overlayShowOriginalCheck, ui->overlayShowSourceCheck,
                        ui->overlayShowTranslatorNameCheck}) {
        connect(check, &QCheckBox::clicked, this, saveAppearance(AT_OVERLAY_CMD_SET_SHOW));
    }
    for (auto *check : {ui->overlayShowSourceCheck, ui->overlayShowOriginalCheck,
                        ui->overlayShowTranslatorNameCheck}) {
        connect(check, &QCheckBox::toggled, this, &OverlaySettingsDialog::showOptionsChanged);
    }
    connect(ui->overlayZoneModeCombo, &QComboBox::currentIndexChanged, this, &OverlaySettingsDialog::onOverlayZoneModeChanged);
    connect(ui->overlayFontSizeSpin, &QSpinBox::valueChanged, this, [this] { emit styleChanged(); });
    connect(ui->overlayFontSizeAutoRadio, &QRadioButton::toggled, this, [this](bool checked) {
        ui->overlayFontSizeSpin->setEnabled(!checked);
        emit styleChanged();
    });
    connect(ui->overlayCornerRadiusSpin, &QSpinBox::valueChanged, this, [this] { emit styleChanged(); });
    connect(ui->overlayAlignmentCombo, &QComboBox::currentIndexChanged, this, [this] { emit styleChanged(); });
    connect(ui->overlayMarginTopSpin, &QSpinBox::valueChanged, this, [this] { emit styleChanged(); });
    connect(ui->overlayMarginBottomSpin, &QSpinBox::valueChanged, this, [this] { emit styleChanged(); });
    connect(ui->overlayMarginLeftSpin, &QSpinBox::valueChanged, this, [this] { emit styleChanged(); });
    connect(ui->overlayMarginRightSpin, &QSpinBox::valueChanged, this, [this] { emit styleChanged(); });
    connect(ui->overlayFontCombo, qOverload<int>(&QComboBox::activated), this, [this](int index) {
        if (index < 0)
            return;
        m_fontPath = ui->overlayFontCombo->itemData(index).toString();
        emit styleChanged();
        emit fontPathChanged();
        emit appearanceEditFinished(AT_OVERLAY_CMD_SET_FONT);
    });
    connect(ui->overlayFontFileBrowseButton, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Select a font file"),
                                                           m_fontPath,
                                                           tr("Font files (*.ttf *.otf *.ttc)"));
        if (!path.isEmpty()) {
            selectFontPath(path);
            emit styleChanged();
            emit fontPathChanged();
            emit appearanceEditFinished(AT_OVERLAY_CMD_SET_FONT);
        }
    });
    connect(ui->overlayZoneXSpin, &QDoubleSpinBox::valueChanged, this, [this] { emit styleChanged(); });
    connect(ui->overlayZoneYSpin, &QDoubleSpinBox::valueChanged, this, [this] { emit styleChanged(); });
    connect(ui->overlayZoneWSpin, &QDoubleSpinBox::valueChanged, this, [this] { emit styleChanged(); });
    connect(ui->overlayZoneHSpin, &QDoubleSpinBox::valueChanged, this, [this] { emit styleChanged(); });
}

void OverlaySettingsDialog::setFontCatalog(FontCatalog *catalog)
{
    m_fontCatalog = catalog;
    if (m_fontCatalog && m_fontCatalog->isReady())
        populateFontCombo();
}

void OverlaySettingsDialog::populateFontCombo()
{
    if (!m_fontCatalog || !m_fontCatalog->isReady())
        return;

    const QSignalBlocker blocker(ui->overlayFontCombo);
    ui->overlayFontCombo->clear();
    const QStringList names = m_fontCatalog->names();
    for (int i = 0; i < names.size(); ++i)
        ui->overlayFontCombo->addItem(names.at(i), m_fontCatalog->pathAt(i));

    auto *completer = new QCompleter(ui->overlayFontCombo->model(), ui->overlayFontCombo);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    ui->overlayFontCombo->setEditable(true);
    ui->overlayFontCombo->setInsertPolicy(QComboBox::NoInsert);
    ui->overlayFontCombo->setCompleter(completer);
    ui->overlayFontCombo->lineEdit()->setPlaceholderText(tr("Search fonts"));
    selectFontPath(m_fontPath);
}

void OverlaySettingsDialog::selectFontPath(const QString &path)
{
    m_fontPath = path;
    if (m_fontCatalog && m_fontCatalog->isReady()) {
        const int index = m_fontCatalog->indexOfPath(path);
        if (index >= 0) {
            ui->overlayFontCombo->setCurrentIndex(index);
            return;
        }
    }

    if (path.isEmpty()) {
        ui->overlayFontCombo->setCurrentIndex(0);
        return;
    }

    const int catalogSize = m_fontCatalog && m_fontCatalog->isReady()
                                ? m_fontCatalog->names().size()
                                : 0;
    while (ui->overlayFontCombo->count() > catalogSize)
        ui->overlayFontCombo->removeItem(ui->overlayFontCombo->count() - 1);

    const QString label = tr("Custom: %1").arg(QFileInfo(path).fileName());
    int customIndex = ui->overlayFontCombo->findData(path);
    if (customIndex < 0) {
        ui->overlayFontCombo->addItem(label, path);
        customIndex = ui->overlayFontCombo->count() - 1;
    }
    ui->overlayFontCombo->setCurrentIndex(customIndex);
}

void OverlaySettingsDialog::updateOverlayColorButton(QPushButton *button, const QColor &color)
{
    button->setStyleSheet(QString("background-color: %1;").arg(color.name(QColor::HexArgb)));
}

void OverlaySettingsDialog::pickOverlayTextColor()
{
    QColor c = QColorDialog::getColor(m_textColor, this, tr("Text color"), QColorDialog::ShowAlphaChannel);
    if (!c.isValid()) return;
    setTextColor(c);
    emit appearanceEditFinished(AT_OVERLAY_CMD_SET_TEXT_COLOR);
}

void OverlaySettingsDialog::setTextColor(const QColor &color)
{
    m_textColor = color;
    updateOverlayColorButton(ui->overlayTextColorButton, color);
    emit styleChanged();
}

void OverlaySettingsDialog::pickOverlayBgColor()
{
    QColor c = QColorDialog::getColor(m_backgroundColor, this, tr("Background color"), QColorDialog::ShowAlphaChannel);
    if (!c.isValid()) return;
    setBackgroundColor(c);
    emit appearanceEditFinished(AT_OVERLAY_CMD_SET_BG_COLOR);
}

void OverlaySettingsDialog::setBackgroundColor(const QColor &color)
{
    m_backgroundColor = color;
    updateOverlayColorButton(ui->overlayBgColorButton, color);
    syncOverlayTransparencySlider();
    emit styleChanged();
}

void OverlaySettingsDialog::onOverlayTransparencyChanged(int value)
{
    ui->overlayTransparencyValueLabel->setText(QStringLiteral("%1%").arg(value));
    m_backgroundColor.setAlpha(qRound(value * 255.0 / 100.0));
    updateOverlayColorButton(ui->overlayBgColorButton, m_backgroundColor);
    emit styleChanged();
}

void OverlaySettingsDialog::syncOverlayTransparencySlider()
{
    const int pct = qRound(m_backgroundColor.alpha() * 100.0 / 255.0);
    const QSignalBlocker blocker(ui->overlayTransparencySlider);
    ui->overlayTransparencySlider->setValue(pct);
    ui->overlayTransparencyValueLabel->setText(QStringLiteral("%1%").arg(pct));
}

void OverlaySettingsDialog::onOverlayZoneModeChanged(int index)
{
    const bool custom = (index != 0);
    ui->overlayZoneXSpin->setEnabled(custom);
    ui->overlayZoneXSlider->setEnabled(custom);
    ui->overlayZoneYSpin->setEnabled(custom);
    ui->overlayZoneYSlider->setEnabled(custom);
    ui->overlayZoneWSpin->setEnabled(custom);
    ui->overlayZoneWSlider->setEnabled(custom);
    ui->overlayZoneHSpin->setEnabled(custom);
    ui->overlayZoneHSlider->setEnabled(custom);
    emit styleChanged();
}


OverlayAppearance OverlaySettingsDialog::appearance() const
{
    OverlayAppearance appearance;
    appearance.textColor = m_textColor;
    appearance.backgroundColor = m_backgroundColor;
    appearance.fontPath = m_fontPath;
    appearance.margins = QMargins(ui->overlayMarginLeftSpin->value(), ui->overlayMarginTopSpin->value(),
                                  ui->overlayMarginRightSpin->value(), ui->overlayMarginBottomSpin->value());
    appearance.fontSize = ui->overlayFontSizeSpin->value();
    appearance.cornerRadius = ui->overlayCornerRadiusSpin->value();
    appearance.alignment = ui->overlayAlignmentCombo->currentIndex();
    appearance.fontSizeAuto = ui->overlayFontSizeAutoRadio->isChecked();
    appearance.showSource = ui->overlayShowSourceCheck->isChecked();
    appearance.showOriginal = ui->overlayShowOriginalCheck->isChecked();
    appearance.showTranslatorName = ui->overlayShowTranslatorNameCheck->isChecked();
    return appearance;
}

void OverlaySettingsDialog::setAppearance(const OverlayAppearance &appearance)
{
    const QSignalBlocker blockSignals(this);
    if (m_textColor != appearance.textColor)
        setTextColor(appearance.textColor);

    if (m_backgroundColor != appearance.backgroundColor)
        setBackgroundColor(appearance.backgroundColor);

    if (m_fontCatalog && m_fontCatalog->isReady() && ui->overlayFontCombo->count() == 0)
        populateFontCombo();
    selectFontPath(appearance.fontPath);
    ui->overlayFontSizeSpin->setValue(appearance.fontSize);
    (appearance.fontSizeAuto ? ui->overlayFontSizeAutoRadio : ui->overlayFontSizeManualRadio)->setChecked(true);
    ui->overlayCornerRadiusSpin->setValue(appearance.cornerRadius);
    ui->overlayAlignmentCombo->setCurrentIndex(appearance.alignment);

    ui->overlayMarginTopSpin->setValue(appearance.margins.top());
    ui->overlayMarginBottomSpin->setValue(appearance.margins.bottom());
    ui->overlayMarginLeftSpin->setValue(appearance.margins.left());
    ui->overlayMarginRightSpin->setValue(appearance.margins.right());

    ui->overlayShowSourceCheck->setChecked(appearance.showSource);
    ui->overlayShowOriginalCheck->setChecked(appearance.showOriginal);
    ui->overlayShowTranslatorNameCheck->setChecked(appearance.showTranslatorName);
}

int OverlaySettingsDialog::positionMode() const
{
    return ui->overlayZoneModeCombo->currentIndex();
}

QRectF OverlaySettingsDialog::position() const
{
    return {ui->overlayZoneXSpin->value(), ui->overlayZoneYSpin->value(),
            ui->overlayZoneWSpin->value(), ui->overlayZoneHSpin->value()};
}

void OverlaySettingsDialog::setCustomPosition(const QRectF &position)
{
    const QSignalBlocker blocked(this);
    ui->overlayZoneModeCombo->setCurrentIndex(1);
    ui->overlayZoneXSpin->setValue(position.x());
    ui->overlayZoneYSpin->setValue(position.y());
    ui->overlayZoneWSpin->setValue(position.width());
    ui->overlayZoneHSpin->setValue(position.height());
}


void OverlaySettingsDialog::loadSettings(const QJsonObject &settings)
{
    OverlayAppearance appearance;
    appearance.textColor = QColor(settings.value("text_color").toString(QStringLiteral("#ffffffff")));
    appearance.backgroundColor = QColor(settings.value("bg_color").toString(QStringLiteral("#ff000000")));
    appearance.fontPath = settings.value("font_file").toString();
    appearance.fontSize = settings.value("font_size").toInt(appearance.fontSize);
    appearance.fontSizeAuto = settings.value("font_size_auto").toBool();
    appearance.cornerRadius = settings.value("corner_radius").toInt(appearance.cornerRadius);
    appearance.alignment = settings.value("text_alignment").toInt(appearance.alignment);
    appearance.margins = QMargins(settings.value("margin_left").toInt(appearance.margins.left()),
                                  settings.value("margin_top").toInt(appearance.margins.top()),
                                  settings.value("margin_right").toInt(appearance.margins.right()),
                                  settings.value("margin_bottom").toInt(appearance.margins.bottom()));
    appearance.showSource = settings.value("show_source").toBool();
    appearance.showOriginal = settings.value("show_original").toBool();
    appearance.showTranslatorName = settings.value("show_translator_name").toBool();
    setAppearance(appearance);

    const QSignalBlocker blocked(this);
    ui->overlayZoneModeCombo->setCurrentIndex(settings.value("position_mode").toInt(1));
    ui->overlayZoneXSpin->setValue(settings.value("zone_x").toDouble(0.5));
    ui->overlayZoneYSpin->setValue(settings.value("zone_y").toDouble(0.88));
    ui->overlayZoneWSpin->setValue(settings.value("zone_w").toDouble(0.8));
    ui->overlayZoneHSpin->setValue(settings.value("zone_h").toDouble(0.5));
}
