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

#ifndef OVERLAYSETTINGSDIALOG_H
#define OVERLAYSETTINGSDIALOG_H

#include <QColor>
#include <QDialog>
#include <QRectF>

struct OverlayAppearance;
class QJsonObject;
class FontCatalog;

namespace Ui {
class OverlaySettingsDialog;
}

class OverlaySettingsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit OverlaySettingsDialog(QWidget *parent = nullptr);
    ~OverlaySettingsDialog() override;

    OverlayAppearance appearance() const;
    void setAppearance(const OverlayAppearance &appearance);
    void setFontCatalog(FontCatalog *catalog);
    void loadSettings(const QJsonObject &settings);
    int positionMode() const;
    QRectF position() const;
    void setCustomPosition(const QRectF &position);

    Ui::OverlaySettingsDialog *const ui;

signals:
    void previewRequested();
    void previewFinished();
    void styleChanged();
    void fontPathChanged();
    void showOptionsChanged();
    void appearanceEditFinished(int command);
    void positionEditFinished();

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void setupAppearanceControls();
    void populateFontCombo();
    void selectFontPath(const QString &path);
    void setTextColor(const QColor &color);
    void setBackgroundColor(const QColor &color);
    void onOverlayZoneModeChanged(int index);
    void pickOverlayTextColor();
    void pickOverlayBgColor();
    void onOverlayTransparencyChanged(int value);
    void syncOverlayTransparencySlider();
    static void updateOverlayColorButton(class QPushButton *button, const QColor &color);

    QColor m_textColor{255, 255, 255, 255};
    QColor m_backgroundColor{0, 0, 0, 255};
    FontCatalog *m_fontCatalog = nullptr;
    QString m_fontPath;
};

#endif // OVERLAYSETTINGSDIALOG_H
