/******************************************************************************
    Copyright (C) 2025-2026 by Daniil Nabiulin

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

#ifndef TEXTOUTPUTWINDOW_H
#define TEXTOUTPUTWINDOW_H

#include <QWidget>
#include <QSlider>
#include <QFontComboBox>
#include <QSpinBox>
#include <QCheckBox>
#include <QPlainTextEdit>
#include <QPushButton>


namespace Ui {
class TextOutputWindow;
}

class HookTextModel;
class HookSelectorDialog;

class TextOutputWindow : public QWidget
{
    Q_OBJECT

public:
    explicit TextOutputWindow(QWidget *parent = nullptr);
    ~TextOutputWindow();

    void sethookState(bool isActive);
    void setSpeedAvailable(bool available);
    void setPluginSettingsAvailable(bool available);
    void setPluginHooksAvailable(bool available);
    void setSpeechEnabled(bool enabled);
    void setSpeechBusy(bool busy);

    static constexpr int kDefaultFlushMs = 350;

    int promptSpeed(int current);
    HookTextModel *hookModel() const { return m_hookModel; }

    void setTranslationResult(const QString &source, const QString &translatorName, const QString &original, const QString &result);
    void setOriginalText(const QString &source, const QString &original, bool translationPending);
    void setPanelOnlyMode(bool panelOnly);
    void clearInfoMessage();
    void clearResultsBySource(const QString &source);
    void clearResultsByTranslator(const QString &translatorName);
    void clearAllResultsByTranslator();
    void loadConfig();

    // What the controls drawn in the game show: the state of this window's buttons (AT_OVERLAY_UI_*)
    quint8 uiFlags() const;
    QStringList history() const;
    int historyLimit() const;
    void setHistoryLimit(int limit);

    void copyText();
    void clearTranslations();
    void retranslate();
    QStringList currentSources() const;

    // Hook
    void setHookTarget(const QString &targetKey);
    void noteHookSource(const QString &source, const QString &original);
    QStringList hookSourcesToOutput(const QStringList &pending) const;
    int hookBurstMs() const;
    bool hasHookTranslation(const QString &source, const QString &original) const;
    QString hookEffectiveSource(const QString &source) const;
    QString hookCombinedOriginal(const QString &groupId) const;
    QStringList hookDisplayOrder() const;
    QString hookLatestOriginal(const QString &source) const;
    void beginHookBatch(const QStringList &expected);

signals:
    void uiStateChanged();
    void translationsCleared();
    void historyChanged(const QStringList &entries);
    void selectNewRegionRequested();
    void selectNewInnerRegionRequested();
    void retranslateRequested();
    void manualInjectHookRequested();
    void internalClipboardWrite(const QString &text);
    void speedSettingsRequested();
    void hookOutputReapplyRequested();
    void hookClearRequested();
    void pluginSettingsRequested();
    void pluginHooksRequested(const QStringList &sources);
    void toggleSpeechRequested();
    void speakLastRequested();
    void stopSpeechRequested();

public slots:
    void setInfoMessage(const QString &message);
    void showHistory();

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private slots:
    void on_selectionZoneButton_clicked();
    void on_createIgnoreZoneButton_clicked();
    void on_copyButton_clicked();
    void on_clearTranslationsButton_clicked();
    void on_retranslateButton_clicked();
    void on_injectHookButton_clicked();
    void on_speedButton_clicked();
    void on_hookSelectButton_clicked();
    void on_speechToggleButton_clicked();
    void on_speakLastButton_clicked();
    void on_settingsButton_clicked();
    void on_minimizeButton_clicked();
    void on_exitButton_clicked();
    void updateMargin();
    void updateText();

private:
    Ui::TextOutputWindow *ui;
    QString m_initText = tr("Welcome!");
    QColor m_currentTextColor = Qt::white;
    QTimer *hideTimer;
    bool m_panelOnlyMode = false;
    int m_heightBeforePanelOnly = -1;
    bool m_toolbarDragCandidate = false;
    bool m_toolbarDragActive = false;
    QPoint m_toolbarPressGlobalPos;

    void updateCursorShape(const QPoint& pos);
    void applyResizeDelta(const QPoint &globalPos);
    void fitPanelHeight();

    QMenu *m_contextMenu;
    QSlider* m_opacitySlider;
    QFontComboBox *m_fontComboBox;
    QSpinBox *m_fontSizeSpinBox;
    QPushButton *m_textColorButton;
    QComboBox *m_alignmentComboBox;
    QSpinBox *m_marginTop;
    QSpinBox *m_marginBottom;
    QSpinBox *m_marginLeft;
    QSpinBox *m_marginRight;
    QCheckBox* m_showSource;
    QCheckBox *m_showOriginalText;
    QCheckBox* m_showTranslatorName;
    QWidget *m_historyWindow;
    QSpinBox *m_historyLimit;
    QPlainTextEdit *m_historyTextEdit;
    void createMenus();

    bool m_resizeLeft = false;
    bool m_resizeRight = false;
    bool m_resizeTop = false;
    bool m_resizeBottom = false;
    bool m_isResizing = false;
    bool m_isMoving = false;
    QPoint m_dragPosition;
    QRect m_dragStartGeometry;
    QPoint m_dragStartPosition;

    bool isOutOfBounds(const QJsonObject& overlay);
    void loadGeometry();
    void saveConfig();

    QList<QString> m_translationHistory;
    void trimHistory();
    void refreshHistoryText();

    struct TranslationEntry {
        QString source;
        QString translatorName;
        QString original;
        QString result;
    };

    QList<TranslationEntry> m_translationEntries;

    bool showOriginalText() const;
    static QString entryKey(const TranslationEntry &entry);

    bool m_hasInfoMessage = false;
    QString m_currentInfoMessage;

    bool m_hookActive = false;
    bool m_speedButtonEligible = false;
    bool m_speechEnabled = false;
    bool m_speechBusy = false;
    bool m_pluginSettingsAvailable = false;
    bool m_pluginHooksAvailable = false;
    void updateSpeakLastButton();

    // Multi-text hook
    HookTextModel *m_hookModel = nullptr;
    HookSelectorDialog *m_hookSelectorDialog = nullptr;

    QSet<QString> m_pendingHookBatch;
    QTimer *m_hookBatchTimer = nullptr;

    void removeHookEntries(const QString &source);
    void openHookSelector();

    // promptSpeed
    const int m_minFlushMs = 50;
    const int m_maxFlushMs = 2000;
};

#endif // TEXTOUTPUTWINDOW_H
