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

#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "src/translations/web/browser/browsermode.h"
#include "src/translations/web/webtranslatorregistry.h"

#include <array>

class QCheckBox;
class QLabel;

#include <QPointer>
#include <QWidget>
#include <QNetworkProxy>
#include <QTableWidgetItem>

#include "src/controllers/pythoncontroller.h"
#include "src/utils/pluginloader.h"
#include "src/engines/opencv.h"
#include "src/engines/ttsengine.h"
#include "src/UI/engines/tesseractsettingsdialog.h"
#include "src/UI/engines/ollamasettingsdialog.h"
#include "src/UI/hook/hooksettingsdialog.h"
#include "textoutputwindow.h"
#include "regionselectorwindow.h"
#include "src/UI/overlay/overlaysettingsdialog.h"
#include "src/UI/overlay/overlaygameswitcherdialog.h"
#include "src/UI/widgets/previewwindow.h"

class QSystemTrayIcon;
class QCloseEvent;

class TranslationController;
class HotkeyController;
class CaptureController;
class OcrController;
class HookController;
class OverlayController;
class ClipboardController;
class AudioPlayer;
class NotificationSound;
class QMediaDevices;

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

class MainWindow : public QWidget
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

    void setTrayIcon(QSystemTrayIcon *icon) { m_trayIcon = icon; }

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    void showHistoryRequested();
    void screenCastFinished();
    void restartRequested();

private slots:
    void on_availableGeometryChanged();
    void on_buttonBox_clicked(QAbstractButton *button);

    void on_outputGeneralSelect_clicked();
    void on_outputChooseGameForText_clicked();
    void on_outputTextExternalWindowMode_currentIndexChanged(int index);
    void on_outputTextInGameOverlay_stateChanged(int arg1);
    void on_outputToggledOriginalScreencast_stateChanged(int arg1);
    void on_outputToggledProcessedScreencast_stateChanged(int arg1);
    void on_outputToggledScreencast_stateChanged(int arg1);
    void on_outputProcessedOtsu_stateChanged(int arg1);
    void showGoogleSettings();
    void on_textProcessingOCREngineToggled_stateChanged(int arg1);
    void on_textProcessingOCREngineTesseractSettingsButton_clicked();
    void on_textProcessingHookSettingsButton_clicked();
    void on_textProcessingAddRowButton_clicked();
    void on_textProcessingRemoveRowButton_clicked();

    // Configs (profiles)
    void on_configsNewButton_clicked();
    void on_configsLoadButton_clicked();
    void on_configsRenameButton_clicked();
    void on_configsDeleteButton_clicked();
    void on_pluginsReloadButton_clicked();
    void on_pluginsOpenDirectoryButton_clicked();

    // Speech
    void on_speechEngineCombo_currentIndexChanged(int arg1);
    void on_speechEngineSettingsButton_clicked();
    void on_speechTestButton_clicked();
    void on_speechStopButton_clicked();

    // Python
    void on_pythonRecheckButton_clicked();
    void on_pythonSetupButton_clicked();
#ifdef Q_OS_WIN
    void on_pythonInstallPythonButton_clicked();
#endif
    void on_pythonInterpreterBrowseButton_clicked();
    void on_pythonOpenDirectoryButton_clicked();
    void on_pythonShowLogButton_clicked();
    void on_pythonComponentInstallButton_clicked();
    void on_pythonComponentRemoveButton_clicked();

    void on_logsNewLogMessage(const QString& message);
    void on_logsCopyAllButton_clicked();
    void on_logsOpenDirectoryButton_clicked();
    void on_proxyEnabledCheckBox_stateChanged(int arg1);

    // OpenCV
    void setCurrentOriginalFrame(const QImage &frame);
    void setCurrentProcessedFrame(const QImage &frame);
    void setCurrentProcessedMat(const cv::Mat &frame);
    void forwardFrameToSwitcherPreview(const QImage &frame);

    // ScreenCast
    void startScreenCapture();
    void stopScreenCapture();
    void clearScreencastPreview();
    void clearPreviewFrames();
    void updateSwitcherPreviewMessage();
    void updateOutputGeneralSelectEnabled();

    bool overlayCaptureWantsGame() const;
    bool overlayGameManagementNeeded() const;
    void updateOverlayGameManagement();
    void openOverlayGameSwitcher();

    // Utility Actions
    void setCurrentOutput(const QString &source, const QString &output);
    void openOllamaSettings();
    void retranslateText();
    void manualInjectHook();
    void reapplyHookOutput();

    // Output Window
    void selectNewRegion();
    void selectNewInnerRegion();

private:
    Ui::MainWindow *ui;
    QNetworkAccessManager *m_manager;
    QScreen *m_screen;
    TextOutputWindow *m_outputWindow = nullptr;
    PluginManager *m_pluginManager;
    TranslationController *m_translationController = nullptr;

    // Startup
    void setupBaseUI();
    void showWebTranslatorSettings(std::size_t index);
    void initPlugins();
    void setupCoreConnections();
    void loadApplicationConfig();
    void initSubsystems();
    void initClipboardController();
    void setupSettingsConnections();
    void loadLogMessages();
    void setupFinalUI();
    void setupTextProcessingTable();

    // Clipboard
    ClipboardController *m_clipboardController = nullptr;

    // Python: shared by every optional feature that needs an interpreter
    PythonController *m_pythonController = nullptr;
    void initPythonController();
    void refreshPythonPage();
    void updatePythonButtons();
    QTableWidgetItem *selectedPythonRow() const;
    QString selectedPythonComponent() const;
    bool confirmPythonDownload(const PythonController::Component &component);

    // Speech
    QList<TtsEngine *> m_ttsEngines;
    TtsEngine *m_tts = nullptr;
    TtsEngine *m_speaking = nullptr;
    bool m_speechOn = false;
    AudioPlayer *m_audioPlayer = nullptr;
    NotificationSound *m_notificationSound = nullptr;
    QMediaDevices *m_mediaDevices = nullptr;
    QStringList m_speechOutputNames;

    void refreshSpeechDevices();
    void selectSpeechDevice(const QString &name);

    TtsEngine *ttsEngine(const QString &id) const;
    void setTtsEngine(TtsEngine *engine);
    void registerTtsEngine(TtsEngine *engine, const PythonController::Component &component);
    void populateSpeechEngines();
    void addSpeechEngineHeading(const QString &text);

    QString m_speechPending;
    QString m_speechLastText;
    QMap<QString, QString> m_speechSpokenOriginals;

    enum class VoiceToShow {
        Pending,
        Applied
    };

    void initSpeech();
    void refreshSpeechPage();
    void refreshSpeechVoices(VoiceToShow show = VoiceToShow::Pending);
    void refreshSpeechSpeed();
    void markSpeechChanged();
    void setSpeechVoice(const QString &key);
    void storeSpeechVoice(const QString &key);
    void startSpeech();
    void stopSpeech();
    void disableSpeech();
    void speak(const QString &text);
    void offerSpeech(const QString &text);
    void toggleSpeech(bool announce = true);
    void speakLastText();
    bool speechManual() const;
    bool speechBusy() const;
    bool speechAcceptsSource(const QString &source) const;

    // Unsaved changes
    QList<QObject*> m_changedWidgets;
    bool m_generalChanged = false;
    bool m_outputChanged = false;
    bool m_textProcessingChanged = false;
    bool m_translatorChanged = false;
    bool m_pluginChanged = false;
    bool m_proxyChanged = false;
    bool m_pythonChanged = false;
    bool m_speechChanged = false;

    bool widgetChanged(QWidget *widget);
    void setPropertyChanged(const bool &value);

    // Menus and previews
    QMenu* createMenu(const QString &title, void (MainWindow::*slot)());
    QMap<QLabel*, QMenu*> contextMenus;
    void showContextMenu(const QPoint &pos);
    PreviewWindow* createPreviewWindow(const QString &title, void (OpenCV::*frameSignal)(const QImage&));
    void openOriginalPreview();
    void openProcessedPreview();

    // Global Shortcuts
    HotkeyController *m_hotkeyController = nullptr;
    bool hotkeysBlocked() const;

    // Overlay
    RegionSelectorWindow *m_regionSelector = nullptr;
    OverlaySettingsDialog *m_overlaySettingsDialog = nullptr;
    OverlayGameSwitcherDialog *m_overlayGameSwitcherDialog = nullptr;
    bool m_vulkanSetupSuggestedThisRun = false;
    QImage m_lastFrame;
    QSize m_overlayFrameSize;
    bool m_overlayHasActiveGame = false;
    int m_lastVisibleOutputWindowMode = 0;
    bool m_applyingOverlaySettings = false;
    bool m_loadingOutputSettings = false;
    bool m_overlayEditing = false;
    class FontCatalog *m_fontCatalog = nullptr;
    class OverlayHookBridge *m_overlayHookBridge = nullptr;
    void applyOutputWindowMode(int index);
    void updateTranslatorSummaries();
    void loadTesseractSettings(const QJsonObject &tesseract);
    void saveTesseractSettings(QJsonObject &tesseract) const;
    void applyTesseractToController();
    bool tesseractDialogDiffers() const;
    void readTesseractDialogValues();
    void applyTesseractSettings();
    QString tesseractStatusText() const;
    void showHistory();
    void toggleOutputWindow();
    void setOutputWindowModeNow(int index);
    bool closeRegionSelector();
    void showRegionSelector();
    void setupOverlaySettingsConnections();
    void pushOverlayStyleToController();
    void toggleOverlayEdit();
    void updateOverlayEditUi(bool interacting = false, int reason = 0);
    void onOverlayZoneEdited(float zoneX, float zoneY, float zoneW, float zoneH);
    void onOverlayCommand(int command, float arg0, float arg1, float arg2, float arg3, quint32 pid, quint32 requestId, bool persistSettings);
    void saveOverlayAppearance(int command);
    void saveOverlayPosition();
    bool ocrChoosableInGame() const;
    void pushOverlayOcrZones();
    void pushOverlayUiState();
    void onOverlayInstallClicked();
    void installOverlaySupport();
    void onOverlayUninstallClicked();
#ifdef Q_OS_WIN
    void onOverlayGameAddRequested(const QString &exe);
    void onOverlayGameSwitchRequested(const QString &exe);
    bool confirmOverlayManagementAllowed(const QString &title);
#endif
    void maybeSuggestVulkanSupportSetup();
    void suggestVulkanSupportSetup();
    void showOverlayLaunchHelp(const QString &intro);
    void updateOverlayModeAvailability();

    // Screen Casting
    CaptureController *m_captureController = nullptr;
    OpenCV *m_opencv = nullptr;
    void initScreenCast();

    // Translator
    OcrController *m_ocrController = nullptr;
    OllamaSettingsDialog *m_ollamaSettingsDialog = nullptr;
    QString m_ollamaUrl = "http://localhost:11434/";
    QString m_ollamaCurrentModel;
    QString m_ollamaTranslationPrompt = "";
    QString m_ollamaVisionPrompt = "";
    QJsonArray m_ollamaModels;

    QString m_googleEndpointSourceLang;
    QString m_googleEndpointTargetLang;
    struct TranslatorRow {
        QCheckBox *enabled = nullptr;
        QLabel *summary = nullptr;
    };
    TranslatorRow m_googleRow;
    TranslatorRow m_ollamaRow;

    struct WebTranslatorSettings : TranslatorRow {
        QString source = QStringLiteral("auto");
        QString target = QStringLiteral("en");
    };
    std::array<WebTranslatorSettings, std::size(webTranslators)> m_webTranslatorSettings;
    QString m_webBrowser;
    QString m_browserProfileDirectory;
    BrowserMode m_browserMode = BrowserMode::Minimized;
    bool m_showOnCaptcha = true;

    // OCR Engine
    enum OcrEngine {
        Tesseract,
        OllamaVision
    };

    OcrEngine m_ocrEngine = OcrEngine::Tesseract;

    QPointer<TesseractSettingsDialog> m_tesseractSettingsDialog;
    TesseractConfig m_tesseract;
    QString m_tesseractActiveLang = "";

    enum ProcessingMode {
        Auto,
        Manual
    };


    int m_ollamaVisionMode = Manual;
    int m_ollamaVisionAutoInterval = 10;
    bool m_waitForOllamaResponse = true;

    // Hook
    HookSettingsDialog *m_hookSettingsDialog = nullptr;
    HookSettingsDialog::HookMode m_hookMode = HookSettingsDialog::HookMode::GameAppMode;
    QMap<QString, QString> m_hookGameAppPluginList;
    QMap<QString, QString> m_hookEnginePluginList;
    QString m_currentGameAppPlugin;
    QString m_currentEnginePlugin;
    QJsonObject m_gameProcesses;
    QString m_currentEngineProcess;
    HookController *m_hookController = nullptr;
    OverlayController *m_overlayController = nullptr;
    bool m_disableCaptureScreencast = false;
    bool m_disableCaptureOverlay = false;
    bool m_loadingOutputMode = false;
#ifdef Q_OS_WIN
    bool m_overlayGameManagementActive = false;
#endif
    bool m_overlaySubsystemsReady = false;
    QSystemTrayIcon *m_trayIcon = nullptr;
    bool m_quitting = false;
    QList<PluginManager::PluginInfo> m_registry;
    bool m_overlayPluginAvailable = false;
    QMap<QString, QString> m_currentHookTexts;
    QTimer *m_hookBurstTimer = nullptr;
    QMap<QString, QString> m_hookBurstBuffer;
    void flushHookBurst();

    // Replace Text
    enum TextProcessingColumn {
        ColRegex = 0,  // checkbox: treat the search string as a regular expression
        ColSource,     // which source the rule applies to (empty = all)
        ColFrom,       // string to search for
        ColTo          // string to replace with
    };

    struct ReplacementRule {
        bool regex = false;
        QString source;
        QString from;
        QString to;
        QString profile;
    };

    enum class ProfileHookState { Idle, AutoSwitched, ManualOverride };

    QList<ReplacementRule> m_replacementRules;
    QHash<QString, QSet<QString>> m_profileBindings;
    QStringList m_ruleProfiles;
    QString m_activeProfile;
    QString m_liveProfile;
    QString m_profileBeforeHook;
    ProfileHookState m_profileHookState = ProfileHookState::Idle;
    QString m_lastHookTarget;
    QSet<QString> m_offeredPresetLangs;
    bool m_suggestingPreset = false;

    // Presets for Text replacement
    QString presetsDirPath() const;
    void ensurePresetsSeed();
    void setupReplacementPresets();
    void rebuildPresetMenu();
    bool readPresetFile(const QString &path, QString &name, QJsonArray &rules, QString *lang = nullptr);
    void choosePresetTarget(const QString &path);
    void applyReplacementPresetFile(const QString &path, bool intoCurrentProfile = false, bool commitNow = false);
    void importPresetFile();
    void exportCurrentProfile();
    void openPresetsFolder();
    void persistOfferedPresetLangs();
    QString currentSpeechLang() const;
    void maybeSuggestLanguagePreset();

    // Text replacement
    QTableWidgetItem *makeRegexFlagItem(bool checked);
    QString replaceText(const QString &source, QString output);
    void markRulesChanged();

    // Profiles and per-game auto-select bindings
    void saveProfileBindings();
    QString activeHookTargetKey() const;
    QString currentGameLabel() const;
    QString hookTargetLabel(const QString &key) const;
    void refreshBindingBox();
    void activateProfileForHook();
    void discardPendingProfileOverride();
    void addProfileBinding();
    void removeProfileBinding();
    void refreshProfileBox();
    void persistProfilesMeta();
    void persistReplacementRules();
    void addRuleProfile();
    void renameRuleProfile();
    void deleteRuleProfile();
    void populateReplacementTable();
    void commitReplacementTable();

    // Proxy
    QNetworkProxy::ProxyType m_proxyType = QNetworkProxy::HttpProxy;

    // Config
    QString m_currentRestoreToken;
    bool m_isCaptureDesktop = true;
    int m_currentDisplay = 0;
#ifdef __linux__
    unsigned long m_currentWindow = 0;
#else
    HWND m_currentWindow;
#endif
    QString m_initLanguage = "en_US";
#ifdef __linux__
    QString m_initHotKeyMode = "x11";
#endif

    // Config
    void loadConfig();
    void loadGeneralSettings(const QJsonObject& general);
    void loadOutputSettings(const QJsonObject& output);
    void loadTranslatorSettings(const QJsonObject& translator);
    void loadTextProcessingSettings(const QJsonObject& textProcessing);
    void loadProxySettings(const QJsonObject& proxy);
    void loadPythonSettings(const QJsonObject& python);
    void loadSpeechSettings(const QJsonObject& speech);
    void loadScreencastSettings();

    void loadOcrSettings();
    void loadHookPluginSettings();
    void syncHookControllerTargets();

    QString currentHookTargetKey() const;
    void clearHookState();
    void syncPluginConfigs();
    QString buildPluginConfigJson(int flushMs, const QString &targetKey) const;
    void pushCurrentPluginConfig();

    void openSpeedSettings();
    void applyFlushMs(int flushMs);
    void updateSpeedButtonAvailability();
    void openPluginSettings();
    void addPluginHooks(const QStringList &sources);
    QStringList pluginHookEntries(const QStringList &sources, QString *listKey, QString *groups) const;
    void openOverlayPluginSettings(const QString &addKey = QString(), const QStringList &add = QStringList());
    void applyOverlayPluginSettings(const QByteArray &text);
    void overlayAddPluginHooks(const QStringList &sources);
    void onOverlayTextEvent(int kind, const QByteArray &text);
    void updatePluginSettingsAvailability();
    const PluginManager::PluginInfo *findPlugin(const QString &name) const;
    QJsonObject storedPluginSettings(const QString &targetKey) const;
    int storedFlushMs(const QString &targetKey) const;

    void reapplyProfileSections();
    void refreshConfigsPage();
    void saveConfig();
};
#endif // MAINWINDOW_H
