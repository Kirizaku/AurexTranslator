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

#include <QCheckBox>
#include <QCompleter>
#include <QClipboard>
#include <QDesktopServices>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMediaDevices>
#include <QMenu>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QSystemTrayIcon>
#include <QTimer>

#ifdef Q_OS_WIN
#include <Windows.h>
#include <TlHelp32.h>
#endif

#include "src/utils/overlay_protocol.h"
#include "src/controllers/clipboardcontroller.h"

#include "mainwindow.h"
#include "ui_overlaysettingsdialog.h"
#include "textprocessingdelegates.h"
#include "ui_mainwindow.h"
#include "src/UI/engines/googlesettingsdialog.h"
#include "src/UI/engines/webtranslatorsettingsdialog.h"

#include "src/UI/hook/hooktextmodel.h"
#include "src/UI/hook/pluginsettingsdialog.h"
#include "screencastwindow.h"
#include "src/controllers/translationcontroller.h"
#include "src/controllers/hotkeycontroller.h"
#include "src/controllers/capturecontroller.h"
#include "src/controllers/ocrcontroller.h"
#include "src/controllers/hookcontroller.h"
#include "src/controllers/overlaycontroller.h"
#include "src/controllers/pythoncontroller.h"
#include "src/audio/audioplayer.h"
#include "src/audio/notificationsound.h"
#include "src/engines/pipertts.h"
#include "src/engines/edgetts.h"
#include "src/engines/customtts.h"
#include "src/utils/plugininterface.h"
#include "src/utils/logger.h"
#include "src/utils/fontcatalog.h"
#include "src/controllers/overlayhookbridge.h"
#include "src/controllers/overlayicons.h"
#include "src/utils/config.h"
#include "src/utils/dialogutils.h"
#include "src/data.h"

MainWindow::MainWindow(QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::MainWindow)
    , m_screen(QGuiApplication::primaryScreen())
    , m_regionSelector(new RegionSelectorWindow())
    , m_overlaySettingsDialog(new OverlaySettingsDialog(this))
    , m_overlayGameSwitcherDialog(new OverlayGameSwitcherDialog(this))
    , m_outputWindow(new TextOutputWindow())
    , m_manager(new QNetworkAccessManager(this))
    , m_opencv(new OpenCV(this))
    , m_pluginManager(new PluginManager(this))
    , m_translationController(new TranslationController(m_manager, this))
    , m_hotkeyController(new HotkeyController(this))
    , m_captureController(new CaptureController(this))
    , m_ocrController(new OcrController(m_manager, this))
    , m_hookController(new HookController(this))
    , m_overlayController(new OverlayController(this))
{
    qApp->installEventFilter(this);
    setupBaseUI();
    initPlugins();
    initPythonController();
    initSpeech();
    setupCoreConnections();
    loadApplicationConfig();
    initSubsystems();
    initClipboardController();
    setupSettingsConnections();

    m_overlaySubsystemsReady = true;
    m_overlayController->ensureKnownGamesLoaded();
    updateOverlayGameManagement();

    connect(m_translationController, &TranslationController::translationReady,
            m_outputWindow, &TextOutputWindow::setTranslationResult);
    connect(m_translationController, &TranslationController::verificationRequired,
            m_outputWindow, &TextOutputWindow::setTranslationResult);
    connect(m_translationController, &TranslationController::translationFailed,
            m_outputWindow, &TextOutputWindow::setTranslationResult);
    connect(m_translationController, &TranslationController::originalReady,
            m_outputWindow, &TextOutputWindow::setOriginalText);
    connect(m_translationController, &TranslationController::translationReady,
            m_overlayController, &OverlayController::setTranslationResult);
    connect(m_translationController, &TranslationController::translationFailed,
            m_overlayController, &OverlayController::setTranslationResult);
    connect(m_translationController, &TranslationController::originalReady,
            m_overlayController, &OverlayController::setOriginalText);

    m_hookBurstTimer = new QTimer(this);
    m_hookBurstTimer->setSingleShot(true);
    connect(m_hookBurstTimer, &QTimer::timeout, this, [this] { flushHookBurst(); });

    loadLogMessages();
    setupFinalUI();
    activateProfileForHook();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_quitting) {
        event->accept();
        return;
    }

    event->ignore();
    hide();

    if (m_trayIcon && ui->generalShowTrayCloseNotification->isChecked() && !m_outputWindow->isVisible()) {
        m_trayIcon->showMessage(tr("%1 is closed to tray").arg(APP_NAME),
                                tr("This behavior can be changed in the settings. You won't be reminded again."),
                                QSystemTrayIcon::Information, 5000);

        ui->generalShowTrayCloseNotification->blockSignals(true);
        ui->generalShowTrayCloseNotification->setChecked(false);
        ui->generalShowTrayCloseNotification->blockSignals(false);

        QJsonObject general = Config::getValue("general").toJsonObject();
        general["show_tray_close_notification"] = false;
        Config::setValue("general", general);
        Config::save();
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == qApp && event->type() == QEvent::Quit)
        m_quitting = true;

    return QWidget::eventFilter(watched, event);
}

MainWindow::~MainWindow()
{
    if (m_opencv) {
        m_opencv->setIsStopped(true);
    }

    if (m_captureController) {
        m_captureController->stop();
    }

    if (m_hookController) {
        m_hookController->stop();
    }

    if (m_overlayController) {
        m_overlayController->unloadAllGames();
    }

    if (m_hookController) {
        m_hookController->pluginCommand(QStringLiteral("wait-stopped"));
    }

    if (m_audioPlayer) { m_audioPlayer->stop(); }
    for (TtsEngine *engine : m_ttsEngines) { engine->stop(); }

    if (m_regionSelector) { delete m_regionSelector; }
    if (m_outputWindow) { delete m_outputWindow; }

    delete ui;
}

// ===============================================================
// ui slots: general
// ===============================================================

void MainWindow::on_availableGeometryChanged()
{
    if (!m_lastFrame.isNull()) {
        const QRect newScreenGeometry = m_screen->geometry();
        QPixmap newPixmap = QPixmap::fromImage(m_lastFrame.copy().scaled(
            newScreenGeometry.width() * this->devicePixelRatio(),
            newScreenGeometry.height() * this->devicePixelRatio(),
            Qt::KeepAspectRatio, Qt::SmoothTransformation));
        m_regionSelector->setPixmap(newPixmap);

        qreal pixelRatio = m_regionSelector->devicePixelRatio();
        int scaledPixmapWidth = newPixmap.width() / pixelRatio;
        int scaledPixmapHeight = newPixmap.height() / pixelRatio;
        int imageX = (newScreenGeometry.width() - scaledPixmapWidth) / 2;
        int imageY = (newScreenGeometry.height() - scaledPixmapHeight) / 2;
        m_regionSelector->rescaleToImageRect(QRect(imageX, imageY, scaledPixmapWidth, scaledPixmapHeight));
    }

    m_outputWindow->move(m_screen->geometry().x() + 50, m_screen->geometry().y() + 50);
    m_regionSelector->move(m_screen->geometry().x(), m_screen->geometry().y());

    closeRegionSelector();
}

void MainWindow::on_buttonBox_clicked(QAbstractButton *button)
{
    QDialogButtonBox::ButtonRole role = ui->buttonBox->buttonRole(button);

    if (role == QDialogButtonBox::ApplyRole) {
        saveConfig();
    } else {
        discardPendingProfileOverride();
    }

    loadConfig();
}

void MainWindow::on_outputGeneralSelect_clicked()
{
    if (ui->outputModeOverlayRadio->isChecked()) {
        openOverlayGameSwitcher();
        return;
    }

    m_captureController->openSourceSelector();

    ui->outputOriginalScreencast->clear();
    ui->outputProcessedScreencast->clear();
}

void MainWindow::on_outputChooseGameForText_clicked()
{
    openOverlayGameSwitcher();
}

void MainWindow::openOverlayGameSwitcher()
{
    m_overlayGameSwitcherDialog->show();
    m_overlayGameSwitcherDialog->raise();
    m_overlayGameSwitcherDialog->activateWindow();
}

void MainWindow::on_outputToggledOriginalScreencast_stateChanged(int arg1)
{
    ui->outputOriginalScreencast->setVisible(arg1 == Qt::Checked);
    ui->outputOriginalScreencastLabel->setVisible(arg1 == Qt::Checked);
}

void MainWindow::on_outputToggledProcessedScreencast_stateChanged(int arg1)
{
    ui->outputProcessedScreencast->setVisible(arg1 == Qt::Checked);
    ui->outputProcessedScreencastLabel->setVisible(arg1 == Qt::Checked);
}

void MainWindow::updateOutputGeneralSelectEnabled()
{
    ui->outputGeneralSelect->setEnabled(!ui->outputToggledScreencast->isChecked());
}

bool MainWindow::overlayCaptureWantsGame() const
{
    return ui->outputModeOverlayRadio->isChecked() && !ui->outputToggledScreencast->isChecked();
}

bool MainWindow::overlayGameManagementNeeded() const
{
    return overlayCaptureWantsGame() || ui->outputTextInGameOverlay->isChecked();
}

void MainWindow::updateOverlayGameManagement()
{
    if (!m_overlaySubsystemsReady) return;

    const bool needed = overlayGameManagementNeeded();
    ui->outputChooseGameForText->setEnabled(ui->outputTextInGameOverlay->isChecked());
    m_overlayController->setFrameCaptureAllowed(overlayCaptureWantsGame());

#ifdef Q_OS_WIN
    if (needed == m_overlayGameManagementActive) return;
    m_overlayGameManagementActive = needed;
    if (needed) {
        m_overlayController->restorePersistedGames();
        maybeSuggestVulkanSupportSetup();
    } else {
        m_overlayController->unloadAllGames();
    }
#elif defined(Q_OS_LINUX)
    if (needed == m_overlayController->isRunning()) return; 
    if (needed) {
        maybeSuggestVulkanSupportSetup();
        pushOverlayStyleToController();
        m_overlayController->start();
    } else {
        m_overlayController->stop();
    }
#endif
}

void MainWindow::on_outputToggledScreencast_stateChanged(int arg1)
{
    bool enabled = (arg1 == Qt::Checked);
    updateOutputGeneralSelectEnabled();

    if (enabled) {
        stopScreenCapture();
    } else {
        startScreenCapture();
    }

    updateSwitcherPreviewMessage();
    updateOverlayGameManagement();
}

void MainWindow::on_outputTextExternalWindowMode_currentIndexChanged(int index)
{
    applyOutputWindowMode(index);
}

void MainWindow::applyOutputWindowMode(int index)
{
    const bool hidden = (index == 2);
    m_outputWindow->setVisible(!hidden);
    m_outputWindow->setPanelOnlyMode(index == 1);
    if (!hidden) m_lastVisibleOutputWindowMode = index;
}

void MainWindow::on_outputTextInGameOverlay_stateChanged(int arg1)
{
    const bool enabled = (arg1 == Qt::Checked);
    updateOverlayGameManagement();
    m_overlayController->setTextDisplayEnabled(enabled);
    if (!enabled && m_overlayEditing) {
        m_overlayEditing = false;
        m_overlayController->setInteractive(false);
    }
}

void MainWindow::on_outputProcessedOtsu_stateChanged(int arg1)
{
    ui->outputProcessedThreshValue->setEnabled(!arg1);
}

void MainWindow::showGoogleSettings()
{
    GoogleSettingsDialog *dialog = new GoogleSettingsDialog(m_googleEndpointSourceLang, m_googleEndpointTargetLang, this);
    dialog->setWindowModality(Qt::WindowModal);
    dialog->setAttribute(Qt::WA_DeleteOnClose);

    connect(dialog, &QDialog::finished, this, [this, dialog](int result) {
        if (result == QDialog::Accepted) {
            m_googleEndpointSourceLang = dialog->getSourceLang();
            m_googleEndpointTargetLang = dialog->getTargetLang();
            m_translationController->setGoogleEndpointSourceLang(m_googleEndpointSourceLang);
            m_translationController->setGoogleEndpointTargetLang(m_googleEndpointTargetLang);
            updateTranslatorSummaries();

            m_translatorChanged = true;
            ui->buttonBox->button(QDialogButtonBox::Apply)->setEnabled(true);
        }
    });

    dialog->show();
}

void MainWindow::showWebTranslatorSettings(std::size_t index)
{
    auto *settings = &m_webTranslatorSettings[index];
    auto *dialog = new WebTranslatorSettingsDialog(
        webTranslators[index], m_webBrowser, m_browserProfileDirectory, m_browserMode, m_showOnCaptcha,
        settings->source, settings->target, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this, [this, dialog, settings] {
        m_webBrowser = dialog->browser();
        m_browserProfileDirectory = dialog->profileDirectory();
        m_browserMode = dialog->browserMode();
        m_showOnCaptcha = dialog->showOnCaptcha();
        settings->source = dialog->sourceLanguage();
        settings->target = dialog->targetLanguage();
        updateTranslatorSummaries();
        m_translatorChanged = true;
        ui->buttonBox->button(QDialogButtonBox::Apply)->setEnabled(true);
    });
    dialog->show();
}

void MainWindow::on_textProcessingOCREngineToggled_stateChanged(int arg1)
{
    ui->textProcessingOCREngineTesseractRadio->setEnabled(arg1);
    ui->textProcessingOCREngineOllamaVisionRadio->setEnabled(arg1);
}

void MainWindow::updateTranslatorSummaries()
{
    m_googleRow.summary->setText(m_googleEndpointSourceLang.isEmpty() && m_googleEndpointTargetLang.isEmpty()
                                          ? tr("Not configured") : QStringLiteral("%1 → %2").
                                           arg(m_googleEndpointSourceLang, m_googleEndpointTargetLang));

    for (const auto &web : m_webTranslatorSettings)
        web.summary->setText(QStringLiteral("%1 → %2").arg(web.source, web.target));

    m_ollamaRow.summary->setText(m_ollamaCurrentModel.isEmpty() ? tr("No model selected") : m_ollamaCurrentModel);
}

void MainWindow::loadTesseractSettings(const QJsonObject &tesseract)
{
    const TesseractTuning defaults;
    TesseractTuning &tuning = m_tesseract.tuning;

    m_tesseract.language = tesseract.value("lang").toString();
    m_tesseractActiveLang = m_tesseract.language;
    m_tesseract.useSystemTessdata = tesseract["is_systemdata"].toBool();
    m_tesseract.tessdataPath = tesseract["path_tessdata"].toString(QStringLiteral("./tessdata"));
    m_tesseract.mode = tesseract["mode"].toInt();
    m_tesseract.autoInterval = tesseract["delay"].toInt(1);
    tuning.skipUnchanged = tesseract["skip_unchanged"].toBool(defaults.skipUnchanged);
    tuning.filterNoise = tesseract["filter_noise"].toBool(defaults.filterNoise);
    tuning.changeSensitivity = qBound(0, tesseract["change_sensitivity"].toInt(defaults.changeSensitivity), 100);
    tuning.textTolerance = qBound(0, tesseract["text_tolerance"].toInt(defaults.textTolerance), 10);
    tuning.minConfidence = qBound(0, tesseract["min_confidence"].toInt(defaults.minConfidence), 80);
    tuning.psm = qBound(0, tesseract["psm"].toInt(defaults.psm), int(TesseractTuning::PsmSparse));

    m_ocrController->setTesseractMode(m_tesseract.mode);
    m_ocrController->setTesseractAutoInterval(m_tesseract.autoInterval);
    m_ocrController->setTesseractTuning(tuning);
}

void MainWindow::saveTesseractSettings(QJsonObject &tesseract) const
{
    const TesseractTuning &tuning = m_tesseract.tuning;

    tesseract["lang"] = m_tesseract.language;
    tesseract["is_systemdata"] = m_tesseract.useSystemTessdata;
    tesseract["path_tessdata"] = m_tesseract.tessdataPath;
    tesseract["mode"] = m_tesseract.mode;
    tesseract["delay"] = m_tesseract.autoInterval;
    tesseract["skip_unchanged"] = tuning.skipUnchanged;
    tesseract["filter_noise"] = tuning.filterNoise;
    tesseract["change_sensitivity"] = tuning.changeSensitivity;
    tesseract["text_tolerance"] = tuning.textTolerance;
    tesseract["min_confidence"] = tuning.minConfidence;
    tesseract["psm"] = tuning.psm;
}

void MainWindow::applyTesseractToController()
{
    m_ocrController->setTesseractTessdataPath(m_tesseract.tessdataPath);
    m_ocrController->setTesseractUseSystemTessdata(m_tesseract.useSystemTessdata);
    m_ocrController->setTesseractLanguage(m_tesseractActiveLang);
    m_ocrController->setTesseractMode(m_tesseract.mode);
    m_ocrController->setTesseractAutoInterval(m_tesseract.autoInterval);
    m_ocrController->setTesseractTuning(m_tesseract.tuning);
}

bool MainWindow::tesseractDialogDiffers() const
{
    return !m_tesseract.sameSettings(m_tesseractSettingsDialog->getConfig());
}

void MainWindow::readTesseractDialogValues()
{
    m_tesseract = m_tesseractSettingsDialog->getConfig();
}

void MainWindow::applyTesseractSettings()
{
    readTesseractDialogValues();

    QJsonObject textProcessing = Config::getValue("text_processing").toJsonObject();
    QJsonObject tesseract = textProcessing.value("tesseract").toObject();
    saveTesseractSettings(tesseract);
    textProcessing["tesseract"] = tesseract;
    Config::setValue("text_processing", textProcessing);
    Config::save();

    m_tesseractActiveLang = m_tesseract.language;
    applyTesseractToController();
    if (m_ocrController->applyTesseractConfiguration()) {
        m_tesseract.languages = m_ocrController->availableTesseractLanguages();
    }

    m_tesseractSettingsDialog->setValues(tesseractStatusText(), m_tesseract);
}

QString MainWindow::tesseractStatusText() const
{
    return QStringLiteral("<b>%1%2</b>").arg(
        m_ocrController->isTesseractRunning() ? tr("Active") : tr("Inactive"),
        m_tesseractActiveLang.isEmpty() ? QString() : QStringLiteral(" [%1]").arg(m_tesseractActiveLang)
    );
}

void MainWindow::on_textProcessingOCREngineTesseractSettingsButton_clicked()
{
    if (m_tesseractSettingsDialog) {
        m_tesseractSettingsDialog->raise();
        m_tesseractSettingsDialog->activateWindow();
        return;
    }

    m_tesseractSettingsDialog = new TesseractSettingsDialog(tesseractStatusText(), m_tesseract, m_ocrController->tesseract(), this);

    m_tesseractSettingsDialog->setAttribute(Qt::WA_DeleteOnClose);

    connect(m_tesseractSettingsDialog, &QDialog::finished, this, [this](int result) {
        if (result != QDialog::Accepted) return;

        const bool changed = tesseractDialogDiffers();
        readTesseractDialogValues();
        if (!changed) return;

        m_textProcessingChanged = true;
        ui->textProcessingOCREngineTesseractRadio->setProperty("changed", true);
        ui->buttonBox->button(QDialogButtonBox::Apply)->setEnabled(true);
    });
    connect(m_tesseractSettingsDialog, &TesseractSettingsDialog::applyRequested, this, &MainWindow::applyTesseractSettings);

    m_tesseractSettingsDialog->show();
}

void MainWindow::on_textProcessingHookSettingsButton_clicked()
{
    m_hookSettingsDialog = new HookSettingsDialog(m_hookMode, m_hookGameAppPluginList, m_hookEnginePluginList, m_currentGameAppPlugin, m_currentEnginePlugin, m_currentEngineProcess, m_gameProcesses, this);
    m_hookSettingsDialog->setWindowModality(Qt::WindowModal);
    m_hookSettingsDialog->setAttribute(Qt::WA_DeleteOnClose);

#ifdef Q_OS_LINUX
    m_hookSettingsDialog->setPtraceStatus(m_hookController->pluginCommand(QStringLiteral("ptrace-status")));
    connect(m_hookSettingsDialog, &HookSettingsDialog::ptraceGrantRequested, this, [this]() {
        const QString question = tr("The injector will get the CAP_SYS_PTRACE capability, so it no longer "
                                    "asks for a password. This is close to root-level access: any program "
                                    "running as your user will be able to use it to attach to other processes.\n\n"
                                    "The permission is removed whenever the plugin is updated and can be "
                                    "granted again here. Continue?");
        if (QMessageBox::question(m_hookSettingsDialog, tr("Allow without password"), question,
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;

        const QString result = m_hookController->pluginCommand(QStringLiteral("ptrace-grant"));
        if (result != QLatin1String("ok"))
            QMessageBox::warning(m_hookSettingsDialog, tr("Allow without password"), result);
        
        m_hookSettingsDialog->setPtraceStatus(m_hookController->pluginCommand(QStringLiteral("ptrace-status")));
    });
#endif

    connect(m_hookSettingsDialog, &QDialog::finished, this, [this](int result) {
        if (result == QDialog::Accepted) {
            m_hookMode = m_hookSettingsDialog->getCurrentMode();
            m_currentGameAppPlugin = m_hookSettingsDialog->getCurrentGameAppPlugin();
            m_currentEnginePlugin = m_hookSettingsDialog->getSelectedEngine();
            m_gameProcesses = m_hookSettingsDialog->gameProcesses();
            m_currentEngineProcess = m_hookSettingsDialog->getSelectedProcessName();

            m_textProcessingChanged = true;
            ui->textProcessingHookCheckBox->setProperty("changed", true);
            ui->buttonBox->button(QDialogButtonBox::Apply)->setEnabled(true);
        }
    });

    m_hookSettingsDialog->show();
}

void MainWindow::on_textProcessingAddRowButton_clicked()
{
    int row = ui->textProcessingTableWidget->rowCount();
    ui->textProcessingTableWidget->insertRow(row);
    ui->textProcessingTableWidget->setItem(row, ColRegex, makeRegexFlagItem(false));
    ui->textProcessingTableWidget->setItem(row, ColSource, new QTableWidgetItem(QString()));
    commitReplacementTable();
    markRulesChanged();
}

void MainWindow::on_textProcessingRemoveRowButton_clicked()
{
    int row = ui->textProcessingTableWidget->currentRow();

    if (row >= 0) {
        ui->textProcessingTableWidget->removeRow(row);
        commitReplacementTable();
        markRulesChanged();
    }
}

// ===============================================================
// configs
// ===============================================================

void MainWindow::on_configsNewButton_clicked()
{
    bool ok = false;
    const QString name = DialogUtils::getText(this,
                                              tr("New profile"),
                                              tr("Profile name (snapshots the current settings):"),
                                              QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || name.isEmpty()) return;

    if (Config::availableProfiles().contains(name)) {
        DialogUtils::warning(this,
                             tr("New profile"),
                             tr("A profile named '%1' already exists.").arg(name));
        return;
    }

    Config::saveCurrentAsProfile(name); // writes configs/<name>.json + switches active
    refreshConfigsPage();
}

void MainWindow::on_configsLoadButton_clicked()
{
    QListWidgetItem *item = ui->configsListWidget->currentItem();
    if (!item) return;

    const QString name = item->data(Qt::UserRole).toString();
    if (name == Config::activeProfile()) return;

    if (!Config::loadProfile(name)) {
        DialogUtils::warning(this,
                             tr("Load profile"),
                             tr("Could not load profile '%1'.").arg(name));
        return;
    }
    reapplyProfileSections();
    refreshConfigsPage();
}

void MainWindow::on_configsRenameButton_clicked()
{
    QListWidgetItem *item = ui->configsListWidget->currentItem();
    if (!item) return;

    const QString oldName = item->data(Qt::UserRole).toString();

    bool ok = false;

    const QString newName = DialogUtils::getText(this,
                                                 tr("Rename profile"),
                                                 tr("New name:"), QLineEdit::Normal, oldName, &ok).trimmed();

    if (!ok || newName.isEmpty() || newName == oldName)
        return;

    if (Config::availableProfiles().contains(newName)) {
        DialogUtils::warning(this,
                             tr("Rename profile"),
                             tr("A profile named '%1' already exists.").arg(newName));
        return;
    }

    if (!Config::renameProfile(oldName, newName))
        DialogUtils::warning(this, tr("Rename profile"), tr("Rename failed."));

    refreshConfigsPage();
}

void MainWindow::on_configsDeleteButton_clicked()
{
    QListWidgetItem *item = ui->configsListWidget->currentItem();
    if (!item) return;

    const QString name = item->data(Qt::UserRole).toString();
    if (name == Config::activeProfile()) {
        DialogUtils::information(this,
                                 tr("Delete profile"),
                                 tr("The active profile can't be deleted. Load another profile first."));
        return;
    }

    if (DialogUtils::question(this,
                              tr("Delete profile"),
                              tr("Delete profile '%1'? This cannot be undone.").arg(name)) != QMessageBox::Yes) {
        return;
    }

    Config::deleteProfile(name);
    refreshConfigsPage();
}

void MainWindow::on_pluginsReloadButton_clicked()
{
    if (m_pluginManager) {
        if (m_hookController->isPluginLoaded()) {
            m_hookController->clearPlugins();
        }
        m_overlayController->unloadAllGames();
        m_overlayController->setPlugin(nullptr);
        m_pluginManager->unloadPlugins();
        m_hookGameAppPluginList.clear();
        ui->textProcessingHookCheckBox->setProperty("changed", true);

        initPlugins();
        loadHookPluginSettings();
        updateOverlayModeAvailability();

#ifdef Q_OS_WIN
        if (m_overlayGameManagementActive)
            m_overlayController->restorePersistedGames();
#endif
        updateOverlayGameManagement();
    }
}

void MainWindow::on_pluginsOpenDirectoryButton_clicked()
{
    QDir dir(Config::getConfigDirPath() + "plugins/");
    if (dir.exists()) {
        QString path = dir.path();
        QUrl url = QUrl::fromLocalFile(path);
        QDesktopServices::openUrl(url);
    }
}

// ===============================================================
// speech
// ===============================================================

void MainWindow::on_speechEngineCombo_currentIndexChanged(int arg1)
{
    Q_UNUSED(arg1)

    TtsEngine *chosen = ttsEngine(ui->speechEngineCombo->currentData().toString());
    if (!chosen || chosen == m_tts)
        return;

    setTtsEngine(chosen);
    markSpeechChanged();
}

void MainWindow::on_speechEngineSettingsButton_clicked()
{
    QDialog *dialog = m_tts->createSettingsDialog(this);

    if (!dialog)
        return;

    dialog->setWindowModality(Qt::WindowModal);
    dialog->setAttribute(Qt::WA_DeleteOnClose);

    TtsEngine *engine = m_tts;
    const QJsonObject before = engine->saveSettings();

    connect(dialog, &QDialog::finished, this, [this, engine, before](int) {
        const QJsonObject after = engine->saveSettings();
        const bool changed = after != before;

        refreshSpeechVoices();

        if (changed) {
            markSpeechChanged();

            if (m_speaking == engine && engine->settingsChangeNeedsRestart(before, after))
                startSpeech();
        }

        if (!m_speechOn && engine != m_speaking)
            engine->stop();

        refreshSpeechPage();
    });

    dialog->show();
}

void MainWindow::on_speechTestButton_clicked()
{
    const QString text = ui->speechTestEdit->text().trimmed();

    if (text.isEmpty())
        return;

    m_speechPending.clear();
    m_audioPlayer->stop();
    m_tts->synthesize(replaceText(QStringLiteral("Speech"), text));

    refreshSpeechPage();
}

void MainWindow::on_speechStopButton_clicked()
{
    m_speechPending.clear();

    if (m_speaking)
        m_speaking->cancelSynthesis();

    if (m_tts && m_tts != m_speaking)
        m_tts->cancelSynthesis();

    m_audioPlayer->stop();
    refreshSpeechPage();
}

// ===============================================================
// python
// ===============================================================

void MainWindow::on_pythonRecheckButton_clicked()
{
    m_pythonController->setPreferredInterpreter(ui->pythonInterpreterEdit->text());
    m_pythonController->detect();
}

void MainWindow::on_pythonSetupButton_clicked()
{
    m_pythonController->setupEnvironment();
    updatePythonButtons();
}

#ifdef Q_OS_WIN
void MainWindow::on_pythonInstallPythonButton_clicked()
{
    QMessageBox box(QMessageBox::Question,
                    tr("Install Python"),
                    tr("Python %1 will be downloaded from python.org (about 30 MB).").arg(PythonEnv::windowsPythonVersion()),
                    QMessageBox::NoButton,
                    this);
    box.setWindowFlag(Qt::WindowStaysOnTopHint, true);
    box.setInformativeText(
        tr("For this program only — installed into its own folder, adds nothing to PATH "
           "and leaves the rest of the system alone.\n\n"
           "System-wide — an ordinary installation, available to other programs as well."));

    QPushButton *privateButton = box.addButton(tr("For this program only"), QMessageBox::AcceptRole);
    QPushButton *systemButton = box.addButton(tr("System-wide"), QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(privateButton);
    box.exec();

    QAbstractButton *chosen = box.clickedButton();
    if (chosen != privateButton && chosen != systemButton)
        return;

    m_pythonController->installPython(chosen == systemButton);
    updatePythonButtons();
}
#endif

void MainWindow::on_pythonInterpreterBrowseButton_clicked()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Select a Python interpreter"),
                                                      ui->pythonInterpreterEdit->text());
    if (path.isEmpty())
        return;

    ui->pythonInterpreterEdit->setText(path);
}

void MainWindow::on_pythonOpenDirectoryButton_clicked()
{
    QDir dir(PythonEnv::rootDir());
    if (!dir.exists())
        dir.mkpath(QStringLiteral("."));

    QDesktopServices::openUrl(QUrl::fromLocalFile(dir.path()));
}

void MainWindow::on_pythonShowLogButton_clicked()
{
    m_pythonController->showLog();
}

void MainWindow::on_pythonComponentInstallButton_clicked()
{
    const QTableWidgetItem *row = selectedPythonRow();

    if (!row)
        return;

    m_pythonController->installComponent(row->data(Qt::UserRole).toString(), row->data(Qt::UserRole + 1).toBool());
    updatePythonButtons();
}

void MainWindow::on_pythonComponentRemoveButton_clicked()
{
    const QString id = selectedPythonComponent();
    if (id.isEmpty())
        return;

    const PythonController::Component *component = m_pythonController->component(id);
    if (!component)
        return;

    const QStringList packages = m_pythonController->removablePackages(id);

    if (packages.isEmpty()) {
        DialogUtils::information(this, tr("Remove component"),
                                 tr("Everything %1 installed is also being used by another "
                                    "component, so there is nothing here to remove.")
                                     .arg(component->name));
        return;
    }

    if (DialogUtils::question(
            this, tr("Remove component"),
            tr("Remove %1?\n\nThese packages go: %2\n\nAnything they pulled in with them "
               "stays, and so does anything downloaded separately - voices and language "
               "packs live in the engine's own folder and are left alone.").arg(component->name, packages.join(QStringLiteral(", "))))
        != QMessageBox::Yes)
        return;

    m_pythonController->uninstallComponent(id);
    updatePythonButtons();
}

// ===============================================================
// logs and proxy
// ===============================================================

void MainWindow::on_logsNewLogMessage(const QString& message)
{
    ui->logsPlainText->appendPlainText(message);
}

void MainWindow::on_logsCopyAllButton_clicked()
{
    const QString text = ui->logsPlainText->toPlainText();
    if (m_clipboardController)
        m_clipboardController->suppress(text);

    QApplication::clipboard()->setText(text);
}

void MainWindow::on_logsOpenDirectoryButton_clicked()
{
    QDir dir(Logger::getLogDirPath());
    if (dir.exists()) {
        QString path = dir.path();
        QUrl url = QUrl::fromLocalFile(path);
        QDesktopServices::openUrl(url);
    }
}

void MainWindow::on_proxyEnabledCheckBox_stateChanged(int arg1)
{
    bool enabled = (arg1 == Qt::Unchecked);

    ui->proxyIPLabel->setEnabled(enabled);
    ui->proxyPortLabel->setEnabled(enabled);
    ui->proxyUserLabel->setEnabled(enabled);
    ui->proxyPasswordLabel->setEnabled(enabled);
    ui->proxyAddressEdit->setEnabled(enabled);
    ui->proxyPortEdit->setEnabled(enabled);
    ui->proxyUserEdit->setEnabled(enabled);
    ui->proxyPasswordEdit->setEnabled(enabled);
    ui->proxyTypeHttp->setEnabled(enabled);
    ui->proxyTypeSocks->setEnabled(enabled);
}

// ===============================================================
// opencv
// ===============================================================

void MainWindow::setCurrentOriginalFrame(const QImage &frame)
{
    const bool stale = ui->outputModeOverlayRadio->isChecked() && !m_overlayHasActiveGame;

    if (!stale) {
        m_lastFrame = frame.copy();
        m_lastFrame.setDevicePixelRatio(this->devicePixelRatio());

        if (m_lastFrame.size() != m_overlayFrameSize) {
            m_overlayFrameSize = m_lastFrame.size();
            pushOverlayUiState();
            pushOverlayOcrZones();
        }

        if (ui->listSettingsWidget->currentRow() == 1 && !frame.isNull()) {
            ui->outputOriginalScreencast->setPixmap(QPixmap::fromImage(m_lastFrame).scaled(ui->outputOriginalScreencast->size() * this->devicePixelRatio(), Qt::KeepAspectRatio));
        }
    }

    m_captureController->notifyFrameProcessed();
}

void MainWindow::forwardFrameToSwitcherPreview(const QImage &frame)
{
    if (ui->outputModeOverlayRadio->isChecked())
        m_overlayGameSwitcherDialog->setPreviewFrame(frame);
}

void MainWindow::setCurrentProcessedFrame(const QImage &frame)
{
    if (ui->outputModeOverlayRadio->isChecked() && !m_overlayHasActiveGame) return;

    QImage image = frame;
    image.setDevicePixelRatio(this->devicePixelRatio());

    if (ui->listSettingsWidget->currentRow() == 1 && !frame.isNull()) {
        ui->outputProcessedScreencast->setPixmap(QPixmap::fromImage(image).scaled(ui->outputProcessedScreencast->size() * this->devicePixelRatio(), Qt::KeepAspectRatio));
    }
}

void MainWindow::setCurrentProcessedMat(const cv::Mat &frame)
{
    if (frame.empty()) return;
    m_ocrController->processFrame(frame);
}

// ===============================================================
// screen capture
// ===============================================================

void MainWindow::startScreenCapture()
{
    if (m_opencv) {
        m_opencv->setIsStopped(false);
    }
    m_captureController->start();
}

void MainWindow::stopScreenCapture()
{
    clearScreencastPreview();
    m_captureController->stop();

    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);

    closeRegionSelector();
}

void MainWindow::clearScreencastPreview()
{
    if (!m_opencv) return;

    m_opencv->setIsStopped(true);
    clearPreviewFrames();
    emit screenCastFinished();
}

void MainWindow::clearPreviewFrames()
{
    ui->outputOriginalScreencast->clear();
    ui->outputProcessedScreencast->clear();
    m_regionSelector->clearFrame();
    m_lastFrame = QImage();
    updateSwitcherPreviewMessage();
}

void MainWindow::updateSwitcherPreviewMessage()
{
    if (!m_overlayHasActiveGame)
        m_overlayGameSwitcherDialog->clearPreview();
    else if (!ui->outputModeOverlayRadio->isChecked())
        m_overlayGameSwitcherDialog->setPreviewMessage(tr("Select the Overlay capture source to see a preview"));
    else if (ui->outputToggledScreencast->isChecked())
        m_overlayGameSwitcherDialog->setPreviewMessage(tr("Preview is off: capture is disabled"));
    else
        m_overlayGameSwitcherDialog->setPreviewMessage(tr("Waiting for a frame..."));
}

// ===============================================================
// utility actions
// ===============================================================

void MainWindow::setCurrentOutput(const QString &source, const QString &output)
{
    QString outputFilt = replaceText(source, output);

    if (source.startsWith(QStringLiteral("Hook"))) {
        m_currentHookTexts.insert(source, output);
        m_outputWindow->noteHookSource(source, output);

        const QString effSource = m_outputWindow->hookEffectiveSource(source);
        const QString effText = (effSource == source)
            ? outputFilt
            : replaceText(effSource, m_outputWindow->hookCombinedOriginal(effSource));

        m_hookBurstBuffer.insert(effSource, effText);

        if (!m_hookBurstTimer->isActive())
            m_hookBurstTimer->start(m_outputWindow->hookBurstMs());
        return;
    }

    m_translationController->translate(source, outputFilt);
}

void MainWindow::openOllamaSettings()
{
    m_ollamaSettingsDialog->setCurrentSettings(m_ollamaUrl, m_ollamaCurrentModel, m_ollamaTranslationPrompt, m_ollamaVisionPrompt, m_ollamaVisionMode, m_ollamaVisionAutoInterval, m_waitForOllamaResponse);
    m_ollamaSettingsDialog->setWindowModality(Qt::WindowModal);

    connect(m_ollamaSettingsDialog, &QDialog::finished, this, [this](int result) {
        if (result == QDialog::Accepted) {
            m_ollamaUrl = m_ollamaSettingsDialog->getUrl();
            m_ollamaCurrentModel = m_ollamaSettingsDialog->getCurrentModel();
            m_ollamaModels = m_ollamaSettingsDialog->getModels();
            m_ollamaTranslationPrompt = m_ollamaSettingsDialog->getTranslationPrompt();
            m_ollamaVisionPrompt = m_ollamaSettingsDialog->getVisionPrompt();
            m_ollamaVisionMode = m_ollamaSettingsDialog->getMode();
            m_ollamaVisionAutoInterval = m_ollamaSettingsDialog->getAutoInterval();
            m_waitForOllamaResponse = m_ollamaSettingsDialog->getIsWaitForResponse();

            m_translationController->setOllamaUrl(m_ollamaUrl);
            m_translationController->setOllamaModel(m_ollamaCurrentModel);
            m_translationController->setOllamaPrompt(m_ollamaTranslationPrompt);
            updateTranslatorSummaries();

            m_ocrController->setOllamaUrl(m_ollamaUrl);
            m_ocrController->setOllamaModel(m_ollamaCurrentModel);
            m_ocrController->setOllamaVisionPrompt(m_ollamaVisionPrompt);
            m_ocrController->setOllamaVisionMode(m_ollamaVisionMode);
            m_ocrController->setOllamaVisionAutoInterval(m_ollamaVisionAutoInterval);
            m_ocrController->setOllamaWaitForResponse(m_waitForOllamaResponse);

            m_translatorChanged = true; m_textProcessingChanged = true;
            ui->textProcessingOCREngineOllamaVisionRadio->setProperty("changed", true);
            ui->buttonBox->button(QDialogButtonBox::Apply)->setEnabled(true);
        }
    });

    m_ollamaSettingsDialog->show();
}

void MainWindow::retranslateText()
{
    const auto sources = m_outputWindow->currentSources();
    const bool capture = ui->textProcessingOCREngineToggled->isChecked()
                         && !m_regionSelector->getIsRectBrushEmpty();
    if (capture)
        m_ocrController->triggerManual();

    for (const auto &source : sources) {
        if (capture && (source == QStringLiteral("Tesseract") || source == QStringLiteral("Ollama Vision")))
            continue;
        m_translationController->repeat(source);
    }
}

void MainWindow::manualInjectHook()
{
    m_hookController->manualInject();
}

void MainWindow::reapplyHookOutput()
{
    QHash<QString, QString> effTexts;
    const QStringList displayed = m_outputWindow->hookDisplayOrder();
    for (const QString &src : displayed) {
        const QString orig = m_outputWindow->hookLatestOriginal(src);
        if (!orig.isEmpty())
            effTexts.insert(src, orig);
    }
    if (effTexts.isEmpty())
        return;

    const QStringList winners = m_outputWindow->hookSourcesToOutput(effTexts.keys());
    QHash<QString, QString> toSend;
    QStringList sendOrder;
    for (const QString &src : winners) {
        auto it = effTexts.constFind(src);
        if (it == effTexts.constEnd() || it.value().isEmpty())
            continue;
        const QString filtered = replaceText(src, it.value());
        if (m_outputWindow->hasHookTranslation(src, filtered))
            continue;
        toSend.insert(src, filtered);
        sendOrder << src;
    }

    m_outputWindow->beginHookBatch(sendOrder);
    for (const QString &src : sendOrder)
        m_translationController->translate(src, toSend.value(src));
}

// ===============================================================
// output window
// ===============================================================

void MainWindow::selectNewRegion()
{
    if (m_regionSelector->isHidden()) {
        if (m_lastFrame.isNull()) {
            DialogUtils::warning(this, tr("Warning"), tr("No screencast selected for OCR"));
            return;
        }
        m_regionSelector->setInnerBrushActive(false);
        showRegionSelector();
    }
}

void MainWindow::selectNewInnerRegion()
{
    if (m_regionSelector->isHidden()) {
        if (m_lastFrame.isNull() || m_regionSelector->getIsRectBrushEmpty()) {
            DialogUtils::warning(this, tr("Warning"), tr("Select an OCR region first"));
            return;
        }
        m_regionSelector->setInnerBrushActive(true);
        showRegionSelector();
    }
}

// ===============================================================
// startup
// ===============================================================

void MainWindow::setupBaseUI()
{
    ui->setupUi(this);
    auto *grid = ui->translatorsListLayout;
    auto *parent = grid->parentWidget();
    int row = 0;
    const auto addTranslator = [&](TranslatorRow &widgets, const QString &name, const QString &type) {
        widgets.enabled = new QCheckBox(name, parent);
        auto *settings = new QPushButton(QStringLiteral("..."), parent);
        settings->setMaximumWidth(30);
        auto *typeLabel = new QLabel(type, parent);
        widgets.summary = new QLabel(parent);
        typeLabel->setForegroundRole(QPalette::PlaceholderText);
        widgets.summary->setForegroundRole(QPalette::PlaceholderText);

        grid->addWidget(widgets.enabled, row, 0);
        grid->addWidget(settings, row, 1);
        grid->addWidget(typeLabel, row, 2);
        grid->addWidget(widgets.summary, row, 3);
        ++row;
        return settings;
    };

    const QString online = tr("Online");
    auto *googleSettings = addTranslator(m_googleRow, QStringLiteral("Google"), online);
    connect(googleSettings, &QPushButton::clicked, this, &MainWindow::showGoogleSettings);

    for (std::size_t index = 0; index < m_webTranslatorSettings.size(); ++index) {
        auto *settings = addTranslator(m_webTranslatorSettings[index], QString::fromLatin1(webTranslators[index].name), online);
        connect(settings, &QPushButton::clicked, this, [this, index] {
            showWebTranslatorSettings(index);
        });
    }

    auto *separator = new QFrame(parent);
    separator->setFrameStyle(QFrame::HLine | QFrame::Sunken);
    grid->addWidget(separator, row++, 0, 1, -1);

    auto *ollamaSettings = addTranslator(m_ollamaRow, QStringLiteral("Ollama (AI)"), tr("Offline"));
    connect(ollamaSettings, &QPushButton::clicked, this, &MainWindow::openOllamaSettings);
    ui->translatorProtectionHint->setForegroundRole(QPalette::PlaceholderText);

    auto *outputModeGroup = new QButtonGroup(this);
    outputModeGroup->addButton(ui->outputModeScreencastRadio);
    outputModeGroup->addButton(ui->outputModeOverlayRadio);
    ui->outputModeScreencastRadio->setChecked(true);

    auto *thresholdMethodGroup = new QButtonGroup(this);
    thresholdMethodGroup->addButton(ui->outputProcessedSimpleThresh);
    thresholdMethodGroup->addButton(ui->outputProcessedAdaptiveThresh);

    ui->aboutLabel->setText("<span style=\"font-size: 18pt; font-weight: 700;\">" + QString::fromStdString(APP_NAME) + "</span>");
    ui->aboutVersion->setText(QString("v%1").arg(APP_VERSION));
    ui->aboutCopyrightLabel->setText(QString::fromStdString("Copyright (c) ") + QString::fromStdString(COPYRIGHT_YEARS) + QString::fromStdString(" Daniil Nabiulin"));

    ui->generalBoxLanguage->addItem("English", "en_US");
    ui->generalBoxLanguage->addItem("Русский", "ru_RU");

#ifdef Q_OS_WIN
    ui->generalLabelHotKey->hide();
    ui->generalRadioHotKey->hide();
    ui->generalRadioHotKeyPortal->hide();
    ui->generalPortalHotkeysHint->hide();
#endif

    m_changedWidgets = {
        ui->generalBoxLanguage,
        ui->generalToggledStartup,
        ui->generalShowTrayCloseNotification,
        ui->generalHotkeySelectNewRegionEdit,
        ui->generalHotkeyInnerRegionEdit,
        ui->generalHotkeyHistoryTranslationEdit,
        ui->generalHotkeyManualTranslateEdit,
        ui->generalHotkeySpeakTextEdit,
        ui->generalHotkeyStopSpeechEdit,
        ui->generalHotkeyToggleSpeechEdit,
        ui->generalHotkeyToggleOutputEdit,
        ui->generalHotkeyToggleOverlayEdit,
        ui->generalHotkeyEditOverlayEdit,
        ui->generalRadioHotKey,
        ui->generalRadioHotKeyPortal,
        ui->outputToggledOriginalScreencast,
        ui->outputToggledProcessedScreencast,
        ui->outputToggledScreencast,
        ui->outputGeneralBoxFramerate,
        ui->outputProcessedToggledBlur,
        ui->outputProcessedBlurType,
        ui->outputProcessedBlurValue,
        ui->outputProcessedBlurSubtract,
        ui->outputProcessedBlurNormalize,
        ui->outputProcessedSimpleThresh,
        ui->outputProcessedAdaptiveThresh,
        ui->outputProcessedOtsu,
        ui->outputProcessedSimpleThresholdingType,
        ui->outputProcessedThreshValue,
        ui->outputProcessedAdaptiveThresholdingType,
        ui->outputModeScreencastRadio,
        ui->outputModeOverlayRadio,
        ui->outputTextExternalWindowMode,
        ui->outputTextInGameOverlay,
        ui->overlayMouseControlCheck,
        m_overlaySettingsDialog->ui->overlayTextColorButton,
        m_overlaySettingsDialog->ui->overlayBgColorButton,
        m_overlaySettingsDialog->ui->overlayFontSizeManualRadio,
        m_overlaySettingsDialog->ui->overlayFontSizeAutoRadio,
        m_overlaySettingsDialog->ui->overlayFontSizeSpin,
        m_overlaySettingsDialog->ui->overlayCornerRadiusSpin,
        m_overlaySettingsDialog->ui->overlayAlignmentCombo,
        m_overlaySettingsDialog->ui->overlayMarginTopSpin,
        m_overlaySettingsDialog->ui->overlayMarginBottomSpin,
        m_overlaySettingsDialog->ui->overlayMarginLeftSpin,
        m_overlaySettingsDialog->ui->overlayMarginRightSpin,
        m_overlaySettingsDialog->ui->overlayFontCombo,
        m_overlaySettingsDialog->ui->overlayFontFileBrowseButton,
        m_overlaySettingsDialog->ui->overlayZoneModeCombo,
        m_overlaySettingsDialog->ui->overlayZoneXSpin,
        m_overlaySettingsDialog->ui->overlayZoneYSpin,
        m_overlaySettingsDialog->ui->overlayZoneWSpin,
        m_overlaySettingsDialog->ui->overlayZoneHSpin,
        m_overlaySettingsDialog->ui->overlayShowOriginalCheck,
        m_overlaySettingsDialog->ui->overlayShowSourceCheck,
        m_overlaySettingsDialog->ui->overlayShowTranslatorNameCheck,
        m_googleRow.enabled,
        m_ollamaRow.enabled,
        ui->translatorProtectionCheckBox,
        ui->textProcessingOCREngineToggled,
        ui->textProcessingOCREngineTesseractRadio,
        ui->textProcessingOCREngineOllamaVisionRadio,
        ui->textProcessingHookCheckBox,
        ui->textProcessingClipboardCheckBox,
        ui->textProcessingTableWidget,
        ui->proxyEnabledCheckBox,
        ui->proxyAddressEdit,
        ui->proxyPortEdit,
        ui->proxyUserEdit,
        ui->proxyPasswordEdit,
        ui->proxyTypeHttp,
        ui->proxyTypeSocks,
        ui->pythonInterpreterEdit,
        ui->speechEnabled,
        ui->speechToggleSoundCheckBox,
        ui->speechOfferPresetsCheckBox,
        ui->speechTextCombo,
        ui->speechSourceCombo,
        ui->speechTranslatorCombo,
        ui->speechModeCombo,
        ui->speechOnNewTranslationCombo,
        ui->speechDeviceCombo,
        ui->speechVolumeSlider
    };
    for (const auto &web : m_webTranslatorSettings)
        m_changedWidgets.append(web.enabled);
}

void MainWindow::initPlugins()
{
    m_registry = m_pluginManager->scanPlugins();
    auto dependencyErrors = m_pluginManager->resolveDependencies(m_registry);
    m_pluginManager->loadPlugins(dependencyErrors);

    ui->textProcessingHookRow->setVisible(false);
    ui->textProcessingHookCheckBox->setEnabled(false);

    m_hookGameAppPluginList.clear();
    m_hookEnginePluginList.clear();

    bool hookPluginReady = false;
    for (const auto &info : m_registry) {
        if (info.provider == info.name && info.type == "hook" && !dependencyErrors.contains(info.name)) {
            auto *provider = qobject_cast<PluginInterface *>(m_pluginManager->getPlugin(info.name));
            if (provider) {
                m_hookController->registerProvider(info.name, provider);
                hookPluginReady = true;
            }
        }
    }
    const auto injectorIt = std::find_if(m_registry.begin(), m_registry.end(),
                                         [](const PluginManager::PluginInfo &i) { return i.name == "libat-injector"; });

    if (injectorIt != m_registry.end() && !dependencyErrors.contains("libat-injector")) {
        QObject* pluginObj = m_pluginManager->getPlugin("libat-injector");
        PluginInterface *hookPlugin = qobject_cast<PluginInterface*>(pluginObj);

        if (hookPlugin) {
            m_hookController->registerProvider({}, hookPlugin);
            m_overlayController->setPlugin(hookPlugin);
            hookPluginReady = true;
        } else {
            Log(Logger::Level::Warning, "[Hook] Failed to load plugin 'libat-injector'");
            m_registry.erase(injectorIt);
            dependencyErrors = m_pluginManager->resolveDependencies(m_registry);
        }
    }

    m_hookController->setRegistry(m_registry);
    m_overlayController->setRegistry(m_registry);

    ui->pluginsTableWidget->setRowCount(m_registry.size());
    int row = 0;
    for (const auto &p : m_registry) {
        bool hasErrors = dependencyErrors.contains(p.name);
        QStringList missingList = hasErrors ? dependencyErrors[p.name] : QStringList();

        QString depsText = p.dependencies.join(", ");

        QStringList archs = p.archPaths.keys();
        archs.sort();
        QTableWidgetItem* archItem = new QTableWidgetItem(archs.join(" | "));

        QTableWidgetItem *depsItem = new QTableWidgetItem(depsText);
        if (hasErrors) depsItem->setForeground(QBrush(Qt::red));

        QTableWidgetItem *descItem = new QTableWidgetItem(p.description);
        descItem->setToolTip(p.description);

        ui->pluginsTableWidget->setItem(row, 0, new QTableWidgetItem(p.name));
        ui->pluginsTableWidget->setItem(row, 1, new QTableWidgetItem(p.version));
        ui->pluginsTableWidget->setItem(row, 2, archItem);
        ui->pluginsTableWidget->setItem(row, 3, depsItem);
        ui->pluginsTableWidget->setItem(row, 4, descItem);
        ++row;

        const bool available = p.type == "hook" && !hasErrors && m_hookController->hasProvider(p.provider);
        if (available && (p.category == "game" || p.category == "application")) {
            m_hookGameAppPluginList.insert(p.name, p.targetTitle);
        }

        if (available && p.category == "engine") {
            m_hookEnginePluginList.insert(p.name, p.targetTitle);
        }

        if (hasErrors) {
            Log(Logger::Level::Warning, QString("[plugin-loader] Plugin '%1' is invalid. Missing dependencies: %2")
                                            .arg(p.name, missingList.join(", ")));
        }
    }

    ui->textProcessingHookRow->setVisible(hookPluginReady);
    ui->textProcessingHookCheckBox->setEnabled(hookPluginReady);

    // Auto select for games
    ui->textProcessingBindingRow->setVisible(hookPluginReady);
    ui->textProcessingBindingHelp->setVisible(hookPluginReady);

    const bool overlayBackendReady = std::any_of(m_registry.cbegin(), m_registry.cend(),
        [&dependencyErrors](const PluginManager::PluginInfo &i) {
            return (i.name == "libat-overlay" || i.name == "libat-overlay-vulkan") && !dependencyErrors.contains(i.name);
        });
#ifdef Q_OS_WIN
    m_overlayPluginAvailable = m_hookController->hasInjector() && overlayBackendReady;
#else
    m_overlayPluginAvailable = overlayBackendReady;
#endif

    // Push the current target's plugin config again: a reload dropped whatever
    // the plugin had been told before
    syncPluginConfigs();
}

void MainWindow::setupCoreConnections()
{
    // UI base
    connect(m_screen, &QScreen::geometryChanged, this, &MainWindow::on_availableGeometryChanged);
    connect(ui->listSettingsWidget, &QListWidget::currentRowChanged, ui->settingsPages, &QStackedWidget::setCurrentIndex);

    // Blur
    connect(ui->outputProcessedToggledBlur, &QCheckBox::stateChanged, m_opencv, &OpenCV::setBlurEnabled);
    connect(ui->outputProcessedBlurType, &QComboBox::currentIndexChanged, m_opencv, &OpenCV::setBlurType);
    connect(ui->outputProcessedBlurValue, &QSlider::valueChanged, m_opencv, &OpenCV::setBlurSize);
    connect(ui->outputProcessedBlurSubtract, &QCheckBox::stateChanged, m_opencv, &OpenCV::setSubtractBlur);
    connect(ui->outputProcessedBlurNormalize, &QCheckBox::stateChanged, m_opencv, &OpenCV::setNormalizeBlur);

    // Threshold
    connect(ui->outputProcessedSimpleThresh, &QRadioButton::toggled, m_opencv, &OpenCV::setThresholdMethod);
    connect(ui->outputProcessedSimpleThresholdingType, &QComboBox::currentIndexChanged, m_opencv, &OpenCV::setSimpleThresholdType);
    connect(ui->outputProcessedThreshValue, &QSlider::valueChanged, m_opencv, &OpenCV::setThresholdValue);
    connect(ui->outputProcessedOtsu, &QCheckBox::stateChanged, m_opencv, &OpenCV::setOtsuEnabled);
    connect(ui->outputProcessedAdaptiveThresholdingType, &QComboBox::currentIndexChanged, m_opencv, &OpenCV::setAdaptiveThresholdType);
}

void MainWindow::loadApplicationConfig()
{
    setPropertyChanged(true);
    if (Config::isLoaded()) {
        loadConfig();
    } else {
        show();
        saveConfig();
    }
}

void MainWindow::initSubsystems()
{
    // Overlay Window
    m_regionSelector->raise();
    connect(m_regionSelector, &RegionSelectorWindow::hideRequested, this, &MainWindow::closeRegionSelector);

    // Output Window
    applyOutputWindowMode(ui->outputTextExternalWindowMode->currentIndex());
    connect(this, &MainWindow::showHistoryRequested, m_outputWindow, &TextOutputWindow::showHistory);
    connect(m_outputWindow, &TextOutputWindow::retranslateRequested, this, &MainWindow::retranslateText);
    connect(m_outputWindow, &TextOutputWindow::selectNewRegionRequested, this, &MainWindow::selectNewRegion);
    connect(m_outputWindow, &TextOutputWindow::selectNewInnerRegionRequested, this, &MainWindow::selectNewInnerRegion);
    connect(m_outputWindow, &TextOutputWindow::manualInjectHookRequested, this, &MainWindow::manualInjectHook);
    connect(m_outputWindow, &TextOutputWindow::hookOutputReapplyRequested, this, &MainWindow::reapplyHookOutput);
    connect(m_outputWindow, &TextOutputWindow::toggleSpeechRequested, this, [this] { toggleSpeech(false); });
    connect(m_outputWindow, &TextOutputWindow::speakLastRequested, this, &MainWindow::speakLastText);
    connect(m_outputWindow, &TextOutputWindow::stopSpeechRequested, this, &MainWindow::on_speechStopButton_clicked);
    m_outputWindow->setSpeechEnabled(m_speechOn);
    m_outputWindow->setSpeechBusy(speechBusy());

    // Ollama Settings
    m_ollamaSettingsDialog = new OllamaSettingsDialog(m_ocrController->ollama(), m_ollamaCurrentModel, m_ollamaModels, this);

#ifdef Q_OS_LINUX
    m_initHotKeyMode = ui->generalRadioHotKey->isChecked() ? "x11" : "portal";

    const bool x11Hotkeys = (m_initHotKeyMode == "x11");
    const HotkeyController::Mode hkMode = x11Hotkeys ? HotkeyController::X11 : HotkeyController::Portal;

    ui->generalHotkeySelectNewRegionCaption->setVisible(x11Hotkeys);
    ui->generalHotkeySelectNewRegionEdit->setVisible(x11Hotkeys);
    ui->generalHotkeyInnerRegionCaption->setVisible(x11Hotkeys);
    ui->generalHotkeyInnerRegionEdit->setVisible(x11Hotkeys);
    ui->generalHotkeyHistoryTranslationCaption->setVisible(x11Hotkeys);
    ui->generalHotkeyHistoryTranslationEdit->setVisible(x11Hotkeys);
    ui->generalHotkeyManualTranslateCaption->setVisible(x11Hotkeys);
    ui->generalHotkeyManualTranslateEdit->setVisible(x11Hotkeys);
    ui->generalHotkeySpeakTextCaption->setVisible(x11Hotkeys);
    ui->generalHotkeySpeakTextEdit->setVisible(x11Hotkeys);
    ui->generalHotkeyStopSpeechCaption->setVisible(x11Hotkeys);
    ui->generalHotkeyStopSpeechEdit->setVisible(x11Hotkeys);
    ui->generalHotkeyToggleSpeechCaption->setVisible(x11Hotkeys);
    ui->generalHotkeyToggleSpeechEdit->setVisible(x11Hotkeys);
    ui->generalHotkeyToggleOutputCaption->setVisible(x11Hotkeys);
    ui->generalHotkeyToggleOutputEdit->setVisible(x11Hotkeys);
    ui->generalHotkeyToggleOverlayCaption->setVisible(x11Hotkeys);
    ui->generalHotkeyToggleOverlayEdit->setVisible(x11Hotkeys);
    ui->generalHotkeyEditOverlayCaption->setVisible(x11Hotkeys);
    ui->generalHotkeyEditOverlayEdit->setVisible(x11Hotkeys);
    ui->generalPortalHotkeysHint->setVisible(!x11Hotkeys);
#else
    const HotkeyController::Mode hkMode = HotkeyController::X11;
#endif
    m_hotkeyController->initialize(hkMode);

    if (hkMode == HotkeyController::X11) {
        m_hotkeyController->setCaptureRegionShortcut(ui->generalHotkeySelectNewRegionEdit->keySequence());
        m_hotkeyController->setCaptureInnerRegionShortcut(ui->generalHotkeyInnerRegionEdit->keySequence());
        m_hotkeyController->setShowHistoryShortcut(ui->generalHotkeyHistoryTranslationEdit->keySequence());
        m_hotkeyController->setRetranslateShortcut(ui->generalHotkeyManualTranslateEdit->keySequence());
        m_hotkeyController->setToggleSpeechShortcut(ui->generalHotkeyToggleSpeechEdit->keySequence());
        m_hotkeyController->setSpeakTextShortcut(ui->generalHotkeySpeakTextEdit->keySequence());
        m_hotkeyController->setStopSpeechShortcut(ui->generalHotkeyStopSpeechEdit->keySequence());
        m_hotkeyController->setToggleOutputWindowShortcut(ui->generalHotkeyToggleOutputEdit->keySequence());
        m_hotkeyController->setToggleOverlayShortcut(ui->generalHotkeyToggleOverlayEdit->keySequence());
        m_hotkeyController->setEditOverlayShortcut(ui->generalHotkeyEditOverlayEdit->keySequence());

        connect(ui->generalHotkeySelectNewRegionEdit, &QKeySequenceEdit::keySequenceChanged,
                m_hotkeyController, &HotkeyController::setCaptureRegionShortcut);
        connect(ui->generalHotkeyInnerRegionEdit, &QKeySequenceEdit::keySequenceChanged,
                m_hotkeyController, &HotkeyController::setCaptureInnerRegionShortcut);
        connect(ui->generalHotkeyHistoryTranslationEdit, &QKeySequenceEdit::keySequenceChanged,
                m_hotkeyController, &HotkeyController::setShowHistoryShortcut);
        connect(ui->generalHotkeyManualTranslateEdit, &QKeySequenceEdit::keySequenceChanged,
                m_hotkeyController, &HotkeyController::setRetranslateShortcut);
        connect(ui->generalHotkeyToggleSpeechEdit, &QKeySequenceEdit::keySequenceChanged,
                m_hotkeyController, &HotkeyController::setToggleSpeechShortcut);
        connect(ui->generalHotkeySpeakTextEdit, &QKeySequenceEdit::keySequenceChanged,
                m_hotkeyController, &HotkeyController::setSpeakTextShortcut);
        connect(ui->generalHotkeyStopSpeechEdit, &QKeySequenceEdit::keySequenceChanged,
                m_hotkeyController, &HotkeyController::setStopSpeechShortcut);
        connect(ui->generalHotkeyToggleOutputEdit, &QKeySequenceEdit::keySequenceChanged,
                m_hotkeyController, &HotkeyController::setToggleOutputWindowShortcut);
        connect(ui->generalHotkeyToggleOverlayEdit, &QKeySequenceEdit::keySequenceChanged,
                m_hotkeyController, &HotkeyController::setToggleOverlayShortcut);
        connect(ui->generalHotkeyEditOverlayEdit, &QKeySequenceEdit::keySequenceChanged,
                m_hotkeyController, &HotkeyController::setEditOverlayShortcut);
        connect(ui->generalHotkeyEditOverlayEdit, &QKeySequenceEdit::keySequenceChanged,
                this, [this] { pushOverlayUiState(); });

        connect(ui->generalHotkeySelectNewRegionEdit, &QKeySequenceEdit::editingFinished, this,
                [this] { ui->generalHotkeySelectNewRegionEdit->clearFocus(); });
        connect(ui->generalHotkeyInnerRegionEdit, &QKeySequenceEdit::editingFinished, this,
                [this] { ui->generalHotkeyInnerRegionEdit->clearFocus(); });
        connect(ui->generalHotkeyHistoryTranslationEdit, &QKeySequenceEdit::editingFinished, this,
                [this] { ui->generalHotkeyHistoryTranslationEdit->clearFocus(); });
        connect(ui->generalHotkeyManualTranslateEdit, &QKeySequenceEdit::editingFinished, this,
                [this] { ui->generalHotkeyManualTranslateEdit->clearFocus(); });
        connect(ui->generalHotkeyToggleSpeechEdit, &QKeySequenceEdit::editingFinished, this,
                [this] { ui->generalHotkeyToggleSpeechEdit->clearFocus(); });
        connect(ui->generalHotkeySpeakTextEdit, &QKeySequenceEdit::editingFinished, this,
                [this] { ui->generalHotkeySpeakTextEdit->clearFocus(); });
        connect(ui->generalHotkeyStopSpeechEdit, &QKeySequenceEdit::editingFinished, this,
                [this] { ui->generalHotkeyStopSpeechEdit->clearFocus(); });
        connect(ui->generalHotkeyToggleOutputEdit, &QKeySequenceEdit::editingFinished, this,
                [this] { ui->generalHotkeyToggleOutputEdit->clearFocus(); });
        connect(ui->generalHotkeyToggleOverlayEdit, &QKeySequenceEdit::editingFinished, this,
                [this] { ui->generalHotkeyToggleOverlayEdit->clearFocus(); });
        connect(ui->generalHotkeyEditOverlayEdit, &QKeySequenceEdit::editingFinished, this,
                [this] { ui->generalHotkeyEditOverlayEdit->clearFocus(); });
    }

    connect(m_hotkeyController, &HotkeyController::captureRegionTriggered, this, [this] {
        if (!hotkeysBlocked()) selectNewRegion();
    });
    connect(m_hotkeyController, &HotkeyController::captureInnerRegionTriggered, this, [this] {
        if (!hotkeysBlocked()) selectNewInnerRegion();
    });
    connect(m_hotkeyController, &HotkeyController::showHistoryTriggered,
            this, &MainWindow::showHistory);
    connect(m_hotkeyController, &HotkeyController::retranslateTriggered,
            this, &MainWindow::retranslateText);
    connect(m_hotkeyController, &HotkeyController::toggleSpeechTriggered,
            this, [this] { toggleSpeech(true); });
    connect(m_hotkeyController, &HotkeyController::speakTextTriggered,
            this, &MainWindow::speakLastText);
    connect(m_hotkeyController, &HotkeyController::stopSpeechTriggered,
            this, &MainWindow::on_speechStopButton_clicked);
    connect(m_hotkeyController, &HotkeyController::toggleOutputWindowTriggered,
            this, &MainWindow::toggleOutputWindow);
    connect(m_hotkeyController, &HotkeyController::toggleOverlayTriggered, this, [this] {
        m_overlayController->setHiddenByHotkey(!m_overlayController->isHiddenByHotkey());
    });

    connect(m_hotkeyController, &HotkeyController::editOverlayTriggered, this, &MainWindow::toggleOverlayEdit);
    connect(m_overlayController, &OverlayController::interactSupportedChanged, this, [this](bool supported) {
        if (!supported)
            m_overlayEditing = false;   // the game went away
    });
    connect(m_overlayController, &OverlayController::interactiveChanged, this, &MainWindow::updateOverlayEditUi);
    connect(m_overlayController, &OverlayController::zoneEdited, this, &MainWindow::onOverlayZoneEdited);

    m_overlayHookBridge = new OverlayHookBridge(m_outputWindow->hookModel(), m_overlayController, this);
    connect(m_overlayHookBridge, &OverlayHookBridge::infoMessage, this, [](const QString &message) {
        Log(Logger::Level::Info, message);
    });
    m_overlayController->setIcons(overlayIconMasks(64), 64);
    m_fontCatalog = new FontCatalog(this);
    m_overlaySettingsDialog->setFontCatalog(m_fontCatalog);
    connect(m_fontCatalog, &FontCatalog::ready, this, [this] {
        m_overlaySettingsDialog->setFontCatalog(m_fontCatalog);
        m_overlayController->setFonts(m_fontCatalog->names());
        pushOverlayUiState();
    });
    connect(m_overlaySettingsDialog, &OverlaySettingsDialog::fontPathChanged,
            this, &MainWindow::pushOverlayUiState);

    connect(m_outputWindow, &TextOutputWindow::uiStateChanged, this, [this] {
        pushOverlayUiState();
    });
    connect(m_outputWindow, &TextOutputWindow::translationsCleared,
            m_overlayController, &OverlayController::clearTranslations);
    connect(m_outputWindow, &TextOutputWindow::historyChanged, m_overlayController, &OverlayController::setHistory);
    pushOverlayUiState();
    m_overlayController->setHistory(m_outputWindow->history());
    m_fontCatalog->start();
    connect(m_overlayController, &OverlayController::commandReceived, this, &MainWindow::onOverlayCommand);
    connect(m_overlayController, &OverlayController::textEventReceived, this, &MainWindow::onOverlayTextEvent);
    connect(m_overlayHookBridge, &OverlayHookBridge::pluginHooksRequested, this, &MainWindow::overlayAddPluginHooks);

    connect(m_overlaySettingsDialog->ui->overlayVisibleCheck, &QCheckBox::toggled, this, [this](bool checked) {
        m_overlayController->setHiddenByHotkey(checked);
    });
    connect(m_overlayController, &OverlayController::hiddenChanged, this, [this](bool hidden) {
        const QSignalBlocker blocker(m_overlaySettingsDialog->ui->overlayVisibleCheck);
        m_overlaySettingsDialog->ui->overlayVisibleCheck->setChecked(hidden);
        pushOverlayUiState();
    });

    initScreenCast();

    connect(m_ocrController, &OcrController::textRecognized,
            this, &MainWindow::setCurrentOutput);

    connect(m_ocrController, &OcrController::engineDeactivated, m_outputWindow,
            [this](const QString &source) {
                m_outputWindow->clearResultsBySource(source);
                m_overlayController->clearResultsBySource(source);
            });

    connect(m_hookController, &HookController::textReceived,
            this, &MainWindow::setCurrentOutput);
    connect(m_hookController, &HookController::infoMessage,
            m_outputWindow, &TextOutputWindow::setInfoMessage);
    connect(m_hookController, &HookController::hookStateChanged,
            m_outputWindow, &TextOutputWindow::sethookState);
    connect(m_hookController, &HookController::hookStateChanged,
            this, &MainWindow::updateSpeedButtonAvailability);
    connect(m_hookController, &HookController::hookStateChanged,
            this, [this] { activateProfileForHook(); });
    connect(m_hookController, &HookController::hookStateChanged, this, [this](bool active) {
        if (active)
            pushCurrentPluginConfig();
    });
    connect(m_outputWindow, &TextOutputWindow::speedSettingsRequested,
            this, &MainWindow::openSpeedSettings);
    connect(m_hookController, &HookController::shouldClearResults,
            this, &MainWindow::clearHookState);
    connect(m_outputWindow, &TextOutputWindow::hookClearRequested,
            this, &MainWindow::clearHookState);
    connect(m_outputWindow, &TextOutputWindow::pluginSettingsRequested,
            this, &MainWindow::openPluginSettings);
    connect(m_outputWindow, &TextOutputWindow::pluginHooksRequested,
            this, &MainWindow::addPluginHooks);
    connect(m_hookController, &HookController::hookStateChanged,
            this, &MainWindow::updatePluginSettingsAvailability);
    connect(m_hookController, &HookController::shouldClearInfoMessage,
            m_outputWindow, &TextOutputWindow::clearInfoMessage);

    connect(m_overlayController, &OverlayController::infoMessage, this, [](const QString &message) {
        Log(Logger::Level::Info, message);
    });
    connect(m_overlayController, &OverlayController::sourceDisconnected, this, [this] {
        if (ui->outputModeOverlayRadio->isChecked()) clearPreviewFrames();
    });

    connect(ui->outputModeOverlayRadio, &QRadioButton::toggled, this, [this](bool checked) {
        pushOverlayUiState();
        if (!m_loadingOutputMode) {
            if (checked)
                m_disableCaptureScreencast = ui->outputToggledScreencast->isChecked();
            else
                m_disableCaptureOverlay = ui->outputToggledScreencast->isChecked();
        }

        clearPreviewFrames();
        m_captureController->setOverlayMode(checked);

        const bool disable = checked ? m_disableCaptureOverlay : m_disableCaptureScreencast;
        {
            const QSignalBlocker blocker(ui->outputToggledScreencast);
            ui->outputToggledScreencast->setChecked(disable);
        }
        on_outputToggledScreencast_stateChanged(disable ? Qt::Checked : Qt::Unchecked);
    });
    setupOverlaySettingsConnections();
    connect(ui->overlayInstallButton, &QPushButton::clicked, this, &MainWindow::onOverlayInstallClicked);
    connect(ui->overlayUninstallButton, &QPushButton::clicked, this, &MainWindow::onOverlayUninstallClicked);
    connect(ui->overlayConfigureStyleButton, &QPushButton::clicked, this, [this] {
        m_overlaySettingsDialog->show();
        m_overlaySettingsDialog->raise();
        m_overlaySettingsDialog->activateWindow();
    });
    connect(m_overlayController, &OverlayController::gameListChanged,
            m_overlayGameSwitcherDialog, &OverlayGameSwitcherDialog::setGameList);
    connect(m_overlayController, &OverlayController::activeGameChanged,
            m_overlayGameSwitcherDialog, &OverlayGameSwitcherDialog::setActiveGame);
    connect(m_overlayController, &OverlayController::activeGameChanged, this, [this](const QString &exe, quint32) {
        m_overlayHasActiveGame = !exe.isEmpty();
        if (exe.isEmpty()) {
            ui->outputOriginalScreencast->clear();
            ui->outputProcessedScreencast->clear();
            m_lastFrame = QImage();
            m_overlayFrameSize = QSize();
        }
        pushOverlayUiState();
        updateSwitcherPreviewMessage();
    });
    connect(m_overlayController, &OverlayController::selectedGameChanged, m_overlayGameSwitcherDialog, &OverlayGameSwitcherDialog::setSelectedGame);
    m_overlayController->replayGameState();

    connect(m_overlayGameSwitcherDialog, &OverlayGameSwitcherDialog::gameSelected,
            m_overlayController, &OverlayController::setActiveGame);
    connect(m_overlayGameSwitcherDialog, &OverlayGameSwitcherDialog::launchHelpRequested, this, [this] {
        showOverlayLaunchHelp(tr("Launch the game through the at-overlay wrapper so its hook connects here automatically:"));
    });
#ifdef Q_OS_WIN
    connect(m_overlayGameSwitcherDialog, &OverlayGameSwitcherDialog::gameAddRequested,
            this, &MainWindow::onOverlayGameAddRequested);
    connect(m_overlayGameSwitcherDialog, &OverlayGameSwitcherDialog::gameRemoveRequested,
            m_overlayController, &OverlayController::removeGame);
    connect(m_overlayController, &OverlayController::managedGamesChanged,
            m_overlayGameSwitcherDialog, &OverlayGameSwitcherDialog::setManagedGames);
    connect(m_overlayGameSwitcherDialog, &OverlayGameSwitcherDialog::gameSwitchRequested,
            this, &MainWindow::onOverlayGameSwitchRequested, Qt::QueuedConnection);
    connect(m_overlayController, &OverlayController::knownGamesChanged,
            m_overlayGameSwitcherDialog, &OverlayGameSwitcherDialog::setKnownGames);
#endif

    ui->overlayUninstallButton->setEnabled(m_overlayController->isVulkanLayerRegistered());

    updateOverlayModeAvailability();

#ifdef Q_OS_WIN
    ui->overlayInstallLabel->setText(tr("Vulkan layer"));
#endif

    connect(ui->configsListWidget, &QListWidget::itemSelectionChanged, this, [this] {
        QListWidgetItem *sel = ui->configsListWidget->currentItem();
        const QString name = sel ? sel->data(Qt::UserRole).toString() : QString();
        const bool hasSel = sel != nullptr;
        const bool isActive = hasSel && name == Config::activeProfile();
        ui->configsLoadButton->setEnabled(hasSel && !isActive);
        ui->configsRenameButton->setEnabled(hasSel);
        ui->configsDeleteButton->setEnabled(hasSel && !isActive);
    });
    refreshConfigsPage();

    m_outputWindow->sethookState(m_hookController->isRunning());
    updatePluginSettingsAvailability();
    updateSpeedButtonAvailability();
}

void MainWindow::initClipboardController()
{
    m_clipboardController = ClipboardController::create(this);

    if (!m_clipboardController) {
        Log(Logger::Level::Warning, "[Clipboard] No supported clipboard backend found"
                                    "Clipboard input mode is unavailable on this compositor");
        return;
    }

    connect(m_clipboardController, &ClipboardController::textChanged, this, [this](const QString &text) {
        setCurrentOutput(QStringLiteral("Clipboard"), text);
    });

    connect(m_clipboardController, &ClipboardController::failed, this, [this]() {
        m_clipboardController->stop();
        ui->textProcessingClipboardCheckBox->blockSignals(true);
        ui->textProcessingClipboardCheckBox->setChecked(false);
        ui->textProcessingClipboardCheckBox->blockSignals(false);
    });

    connect(m_outputWindow, &TextOutputWindow::internalClipboardWrite,
            m_clipboardController, &ClipboardController::suppress);

    if (ui->textProcessingClipboardCheckBox->isChecked())
        m_clipboardController->start();
}

void MainWindow::setupSettingsConnections()
{
    auto bind = [this](bool& flag, QWidget* w) {
        return [this, &flag, w]() {
            if (m_applyingOverlaySettings)
                return;
            flag = true;
            w->setProperty("changed", true);
            ui->buttonBox->button(QDialogButtonBox::Apply)->setEnabled(true);
        };
    };

    // General
    connect(ui->generalBoxLanguage, &QComboBox::currentIndexChanged, this, bind(m_generalChanged, ui->generalBoxLanguage));
    connect(ui->generalToggledStartup, &QCheckBox::stateChanged, this, bind(m_generalChanged, ui->generalToggledStartup));
    connect(ui->generalShowTrayCloseNotification, &QCheckBox::stateChanged, this, bind(m_generalChanged, ui->generalShowTrayCloseNotification));
    connect(ui->generalHotkeySelectNewRegionEdit, &QKeySequenceEdit::keySequenceChanged, this, bind(m_generalChanged, ui->generalHotkeySelectNewRegionEdit));
    connect(ui->generalHotkeyInnerRegionEdit, &QKeySequenceEdit::keySequenceChanged, this, bind(m_generalChanged, ui->generalHotkeyInnerRegionEdit));
    connect(ui->generalHotkeyHistoryTranslationEdit, &QKeySequenceEdit::keySequenceChanged, this, bind(m_generalChanged, ui->generalHotkeyHistoryTranslationEdit));
    connect(ui->generalHotkeyManualTranslateEdit, &QKeySequenceEdit::keySequenceChanged, this, bind(m_generalChanged, ui->generalHotkeyManualTranslateEdit));
    connect(ui->generalHotkeyToggleSpeechEdit, &QKeySequenceEdit::keySequenceChanged, this, bind(m_generalChanged, ui->generalHotkeyToggleSpeechEdit));
    connect(ui->generalHotkeySpeakTextEdit, &QKeySequenceEdit::keySequenceChanged, this, bind(m_generalChanged, ui->generalHotkeySpeakTextEdit));
    connect(ui->generalHotkeyStopSpeechEdit, &QKeySequenceEdit::keySequenceChanged, this, bind(m_generalChanged, ui->generalHotkeyStopSpeechEdit));
    connect(ui->generalHotkeyToggleOutputEdit, &QKeySequenceEdit::keySequenceChanged, this, bind(m_generalChanged, ui->generalHotkeyToggleOutputEdit));
    connect(ui->generalHotkeyToggleOverlayEdit, &QKeySequenceEdit::keySequenceChanged, this, bind(m_generalChanged, ui->generalHotkeyToggleOverlayEdit));
    connect(ui->generalHotkeyEditOverlayEdit, &QKeySequenceEdit::keySequenceChanged, this, bind(m_generalChanged, ui->generalHotkeyEditOverlayEdit));
    connect(ui->generalRadioHotKey, &QRadioButton::toggled, this, bind(m_generalChanged, ui->generalRadioHotKey));
    connect(ui->generalRadioHotKeyPortal, &QRadioButton::toggled, this, bind(m_generalChanged, ui->generalRadioHotKeyPortal));

    // Output
    connect(ui->outputToggledOriginalScreencast, &QCheckBox::stateChanged, this, bind(m_outputChanged, ui->outputToggledOriginalScreencast));
    connect(ui->outputToggledProcessedScreencast, &QCheckBox::stateChanged, this, bind(m_outputChanged, ui->outputToggledProcessedScreencast));
    connect(ui->outputToggledScreencast, &QCheckBox::stateChanged, this, bind(m_outputChanged, ui->outputToggledScreencast));
    connect(ui->outputTextExternalWindowMode, &QComboBox::currentIndexChanged, this, bind(m_outputChanged, ui->outputTextExternalWindowMode));
    connect(ui->outputTextInGameOverlay, &QCheckBox::stateChanged, this, bind(m_outputChanged, ui->outputTextInGameOverlay));
    connect(ui->overlayMouseControlCheck, &QCheckBox::stateChanged, this, bind(m_outputChanged, ui->overlayMouseControlCheck));
    connect(ui->overlayMouseControlCheck, &QCheckBox::toggled, this, [this](bool enabled) {
        if (!enabled && m_overlayEditing) {
            m_overlayEditing = false;
            m_overlayController->setInteractive(false);
        }
    });
    connect(ui->outputGeneralBoxFramerate, &QComboBox::currentIndexChanged, this, bind(m_outputChanged, ui->outputGeneralBoxFramerate));
    connect(ui->outputProcessedToggledBlur, &QCheckBox::stateChanged, this, bind(m_outputChanged, ui->outputProcessedToggledBlur));
    connect(ui->outputProcessedBlurType, &QComboBox::currentIndexChanged, this, bind(m_outputChanged, ui->outputProcessedBlurType));
    connect(ui->outputProcessedBlurValue, &QSlider::valueChanged, this, bind(m_outputChanged, ui->outputProcessedBlurValue));
    connect(ui->outputProcessedBlurSubtract, &QCheckBox::stateChanged, this, bind(m_outputChanged, ui->outputProcessedBlurSubtract));
    connect(ui->outputProcessedBlurNormalize, &QCheckBox::stateChanged, this, bind(m_outputChanged, ui->outputProcessedBlurNormalize));
    connect(ui->outputProcessedSimpleThresh, &QRadioButton::toggled, this, bind(m_outputChanged, ui->outputProcessedSimpleThresh));
    connect(ui->outputProcessedAdaptiveThresh, &QRadioButton::toggled, this, bind(m_outputChanged, ui->outputProcessedAdaptiveThresh));
    connect(ui->outputProcessedOtsu, &QCheckBox::stateChanged, this, bind(m_outputChanged, ui->outputProcessedOtsu));
    connect(ui->outputProcessedSimpleThresholdingType, &QComboBox::currentIndexChanged, this, bind(m_outputChanged, ui->outputProcessedSimpleThresholdingType));
    connect(ui->outputProcessedThreshValue, &QSlider::valueChanged, this, bind(m_outputChanged, ui->outputProcessedThreshValue));
    connect(ui->outputProcessedAdaptiveThresholdingType, &QComboBox::currentIndexChanged, this, bind(m_outputChanged, ui->outputProcessedAdaptiveThresholdingType));

    // Output - Overlay
    connect(ui->outputModeScreencastRadio, &QRadioButton::toggled, this, bind(m_outputChanged, ui->outputModeScreencastRadio));
    connect(ui->outputModeOverlayRadio, &QRadioButton::toggled, this, bind(m_outputChanged, ui->outputModeOverlayRadio));

    // Translator
    connect(m_googleRow.enabled, &QCheckBox::stateChanged, this, bind(m_translatorChanged, m_googleRow.enabled));
    for (const auto &web : m_webTranslatorSettings)
        connect(web.enabled, &QCheckBox::stateChanged, this, bind(m_translatorChanged, web.enabled));
    connect(m_ollamaRow.enabled, &QCheckBox::stateChanged, this, bind(m_translatorChanged, m_ollamaRow.enabled));
    connect(ui->translatorProtectionCheckBox, &QCheckBox::stateChanged, this, bind(m_translatorChanged, ui->translatorProtectionCheckBox));

    // Text Processing
    connect(ui->textProcessingOCREngineToggled, &QCheckBox::stateChanged, this, bind(m_textProcessingChanged, ui->textProcessingOCREngineToggled));
    connect(ui->textProcessingOCREngineTesseractRadio, &QRadioButton::toggled, this, bind(m_textProcessingChanged, ui->textProcessingOCREngineTesseractRadio));
    connect(ui->textProcessingOCREngineOllamaVisionRadio, &QRadioButton::toggled, this, bind(m_textProcessingChanged, ui->textProcessingOCREngineOllamaVisionRadio));
    connect(ui->textProcessingHookCheckBox, &QCheckBox::stateChanged, this, bind(m_textProcessingChanged, ui->textProcessingHookCheckBox));
    connect(ui->textProcessingClipboardCheckBox, &QCheckBox::stateChanged, this, bind(m_textProcessingChanged, ui->textProcessingClipboardCheckBox));
    connect(ui->textProcessingTableWidget, &QTableWidget::currentItemChanged, this, bind(m_textProcessingChanged, ui->textProcessingTableWidget));
    connect(ui->textProcessingTableWidget, &QTableWidget::itemChanged, this, bind(m_textProcessingChanged, ui->textProcessingTableWidget));
    connect(ui->textProcessingTableWidget, &QTableWidget::itemChanged, this, [this] { commitReplacementTable(); });

    connect(ui->textProcessingBindingBox, &QComboBox::currentIndexChanged, this, [this](int) {
        ui->textProcessingBindingRemoveButton->setEnabled(!ui->textProcessingBindingBox->currentData().toString().isEmpty());
    });

    connect(ui->textProcessingBindingAddButton, &QPushButton::clicked, this, &MainWindow::addProfileBinding);
    connect(ui->textProcessingBindingRemoveButton, &QPushButton::clicked, this, &MainWindow::removeProfileBinding);

    connect(ui->textProcessingProfileBox, &QComboBox::currentIndexChanged, this, [this](int) {
        commitReplacementTable();

        m_activeProfile = ui->textProcessingProfileBox->currentData().toString();
        m_profileHookState = ProfileHookState::ManualOverride;

        const bool custom = !m_activeProfile.isEmpty();

        ui->textProcessingProfileRenameButton->setEnabled(custom);
        ui->textProcessingProfileDeleteButton->setEnabled(custom);

        markRulesChanged();
        refreshBindingBox();
        populateReplacementTable();
    });
    connect(ui->textProcessingProfileNewButton, &QPushButton::clicked, this, &MainWindow::addRuleProfile);
    connect(ui->textProcessingProfileRenameButton, &QPushButton::clicked, this, &MainWindow::renameRuleProfile);
    connect(ui->textProcessingProfileDeleteButton, &QPushButton::clicked, this, &MainWindow::deleteRuleProfile);

    // Proxy
    connect(ui->proxyEnabledCheckBox, &QCheckBox::stateChanged, this, bind(m_proxyChanged, ui->proxyEnabledCheckBox));
    connect(ui->proxyAddressEdit, &QLineEdit::textChanged, this, bind(m_proxyChanged, ui->proxyAddressEdit));
    connect(ui->proxyPortEdit, &QLineEdit::textChanged, this, bind(m_proxyChanged, ui->proxyPortEdit));
    connect(ui->proxyUserEdit, &QLineEdit::textChanged, this, bind(m_proxyChanged, ui->proxyUserEdit));
    connect(ui->proxyPasswordEdit, &QLineEdit::textChanged, this, bind(m_proxyChanged, ui->proxyPasswordEdit));
    connect(ui->proxyTypeHttp, &QRadioButton::toggled, this, bind(m_proxyChanged, ui->proxyTypeHttp));
    connect(ui->proxyTypeSocks, &QRadioButton::toggled, this, bind(m_proxyChanged, ui->proxyTypeSocks));

    // Python
    connect(ui->pythonInterpreterEdit, &QLineEdit::textChanged, this, bind(m_pythonChanged, ui->pythonInterpreterEdit));

    // Speech
    connect(ui->speechEnabled, &QCheckBox::stateChanged, this, bind(m_speechChanged, ui->speechEnabled));
    connect(ui->speechToggleSoundCheckBox, &QCheckBox::stateChanged, this, bind(m_speechChanged, ui->speechToggleSoundCheckBox));
    connect(ui->speechOfferPresetsCheckBox, &QCheckBox::stateChanged, this, bind(m_speechChanged, ui->speechOfferPresetsCheckBox));
    connect(ui->speechTextCombo, &QComboBox::currentIndexChanged, this, bind(m_speechChanged, ui->speechTextCombo));
    connect(ui->speechSourceCombo, &QComboBox::currentIndexChanged, this, bind(m_speechChanged, ui->speechSourceCombo));
    connect(ui->speechTranslatorCombo, &QComboBox::currentIndexChanged, this, bind(m_speechChanged, ui->speechTranslatorCombo));
    connect(ui->speechOnNewTranslationCombo, &QComboBox::currentIndexChanged, this, bind(m_speechChanged, ui->speechOnNewTranslationCombo));
    connect(ui->speechModeCombo, &QComboBox::currentIndexChanged, this, bind(m_speechChanged, ui->speechModeCombo));
    connect(ui->speechDeviceCombo, &QComboBox::currentIndexChanged, this, bind(m_speechChanged, ui->speechDeviceCombo));
    connect(ui->speechDeviceCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        m_audioPlayer->setDeviceName(ui->speechDeviceCombo->currentData().toString());
    });
    connect(ui->speechVolumeSlider, &QSlider::valueChanged, this, bind(m_speechChanged, ui->speechVolumeSlider));
    connect(ui->speechModeCombo, &QComboBox::currentIndexChanged, this,
            [this](int) { refreshSpeechPage(); });
    connect(ui->speechTextCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        m_speechSpokenOriginals.clear();
        refreshSpeechPage();
    });
    connect(ui->speechTranslatorCombo, &QComboBox::currentIndexChanged, this,
            [this](int) { m_speechSpokenOriginals.clear(); });
}

void MainWindow::loadLogMessages()
{
    QFile file(Logger::getLogFilePath());
    if (file.open(QFile::ReadOnly | QFile::Text)) {
        QTextStream in(&file);
        QString line;
        while (in.readLineInto(&line)) {
            ui->logsPlainText->appendPlainText(line);
        }
        file.close();
    }

    connect(Logger::instance(), &Logger::newLogMessage, this, &MainWindow::on_logsNewLogMessage);
}

void MainWindow::setupFinalUI()
{
    setupTextProcessingTable();

    contextMenus[ui->outputOriginalScreencast] =
        createMenu(tr("Open Original Screencast in New Window"), &MainWindow::openOriginalPreview);

    contextMenus[ui->outputProcessedScreencast] =
        createMenu(tr("Open Processed Screencast in New Window"), &MainWindow::openProcessedPreview);

    for (QLabel *label : contextMenus.keys()) {
        label->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(label, &QLabel::customContextMenuRequested,
                this, &MainWindow::showContextMenu);
    }
}

void MainWindow::setupTextProcessingTable()
{
    QTableWidget *table = ui->textProcessingTableWidget;

    QHeaderView *header = table->horizontalHeader();
    header->setSectionResizeMode(ColRegex, QHeaderView::Interactive);
    header->setSectionResizeMode(ColSource, QHeaderView::Interactive);
    header->resizeSection(ColSource, 100);
    header->setSectionResizeMode(ColFrom, QHeaderView::Stretch);
    header->setSectionResizeMode(ColTo, QHeaderView::Stretch);

    table->setItemDelegateForColumn(ColRegex, new CheckBoxDelegate(table));
    table->setItemDelegateForColumn(ColSource, new SourceComboDelegate([this] {
        QStringList sources{
            QStringLiteral("Hook"),
            QStringLiteral("Clipboard"),
            QStringLiteral("Tesseract"),
            QStringLiteral("Ollama Vision"),
            QStringLiteral("Speech")
        };
        const QStringList hookSources = m_outputWindow->hookDisplayOrder();
        for (const QString &src : hookSources) {
            if (!sources.contains(src))
                sources << src;
        }
        return sources;
    }, table));

    setupReplacementPresets();
    refreshProfileBox();
}

// ===============================================================
// python
// ===============================================================

void MainWindow::initPythonController()
{
    m_pythonController = new PythonController(this);

    connect(m_pythonController, &PythonController::statusChanged,
            this, &MainWindow::refreshPythonPage);
    connect(m_pythonController, &PythonController::jobFinished, this,
            [this](const QString &, bool ok, const QString &error) {
                if (!ok && !error.isEmpty())
                    DialogUtils::warning(this, "Python", error);
            });

    connect(ui->pythonComponentsTable, &QTableWidget::itemSelectionChanged,
            this, &MainWindow::updatePythonButtons);

    m_pythonController->setConfirmHandler([this](const PythonController::Component &component) {
        return confirmPythonDownload(component);
    });

#ifndef Q_OS_WIN
    ui->pythonInstallPythonButton->hide();
#endif

    m_pythonController->setPreferredInterpreter(
        Config::getValue("python").toJsonObject()["interpreter"].toString());

    connect(ui->settingsPages, &QStackedWidget::currentChanged, this, [this](int) {
        if (ui->settingsPages->currentWidget() == ui->pythonPage)
            m_pythonController->ensureDetected();
    });

    refreshPythonPage();
}

void MainWindow::refreshPythonPage()
{
    const QString interpreter = m_pythonController->interpreterDescription();

    ui->pythonInterpreterLabel->setText(interpreter.isEmpty() ? tr("Not found") : interpreter);
    ui->pythonEnvironmentLabel->setText(PythonController::environmentReady()
                                            ? tr("Ready")
                                            : tr("Not created yet"));

    ui->pythonInterpreterLabel->setToolTip(interpreter);
    ui->pythonEnvironmentLabel->setToolTip(QDir::toNativeSeparators(PythonEnv::venvDir()));

    const QList<PythonController::Component> components = m_pythonController->components();
    const QSignalBlocker blocker(ui->pythonComponentsTable);
    ui->pythonComponentsTable->setRowCount(components.size());

    for (int row = 0; row < components.size(); ++row) {
        const PythonController::Component &component = components.at(row);
        const bool ready = m_pythonController->componentReady(component.id);

        QTableWidgetItem *name = new QTableWidgetItem(component.name);
        name->setData(Qt::UserRole, component.id);
        name->setData(Qt::UserRole + 1, ready);

        ui->pythonComponentsTable->setItem(row, 0, name);
        ui->pythonComponentsTable->setItem(row, 1,
            new QTableWidgetItem(ready ? tr("Installed") : tr("Not installed")));
        ui->pythonComponentsTable->setItem(row, 2,
            new QTableWidgetItem(component.packages.join(", ")));
    }

    updatePythonButtons();
}

void MainWindow::updatePythonButtons()
{
    const bool interpreterFound = m_pythonController->interpreterReady();
    const bool busy = m_pythonController->busy();

    ui->pythonSetupButton->setText(PythonController::environmentReady()
                                       ? tr("Update environment")
                                       : tr("Create environment"));

    ui->pythonSetupButton->setEnabled(!busy && interpreterFound);
    ui->pythonRecheckButton->setEnabled(!busy);
    ui->pythonInstallPythonButton->setEnabled(!busy);

    const QTableWidgetItem *row = selectedPythonRow();
    const bool installed = row && row->data(Qt::UserRole + 1).toBool();

    ui->pythonComponentInstallButton->setText(installed ? tr("Reinstall") : tr("Install"));
    ui->pythonComponentInstallButton->setEnabled(!busy && interpreterFound && row);
    ui->pythonComponentRemoveButton->setEnabled(!busy && installed);
}

QTableWidgetItem *MainWindow::selectedPythonRow() const
{
    return ui->pythonComponentsTable->item(ui->pythonComponentsTable->currentRow(), 0);
}

QString MainWindow::selectedPythonComponent() const
{
    const QTableWidgetItem *row = selectedPythonRow();
    return row ? row->data(Qt::UserRole).toString() : QString();
}

bool MainWindow::confirmPythonDownload(const PythonController::Component &component)
{
    QMessageBox box(QMessageBox::Question,
                    tr("Install %1").arg(component.name),
                    tr("These packages will be installed from PyPI:\n\n%1").arg(component.packages.join(QStringLiteral("\n"))),
                    QMessageBox::Ok | QMessageBox::Cancel,
                    this);

    box.setWindowFlag(Qt::WindowStaysOnTopHint, true);

    QString informative = tr("They are third-party code under their own licenses.\n"
                             "Destination: %1").arg(QDir::toNativeSeparators(PythonEnv::venvDir()));

    if (!component.note.isEmpty())
        informative.prepend(component.note + QStringLiteral("\n\n"));

    box.setInformativeText(informative);
    box.button(QMessageBox::Ok)->setText(tr("Install"));
    box.setDefaultButton(QMessageBox::Ok);

    return box.exec() == QMessageBox::Ok;
}

// ===============================================================
// speech
// ===============================================================

TtsEngine *MainWindow::ttsEngine(const QString &id) const
{
    for (TtsEngine *engine : m_ttsEngines) {
        if (engine->id() == id)
            return engine;
    }

    return nullptr;
}

void MainWindow::setTtsEngine(TtsEngine *engine)
{
    if (m_tts == engine)
        return;

    m_tts = engine;

    {
        const QSignalBlocker blocker(ui->speechVoiceCombo);
        ui->speechVoiceCombo->clear();
    }

    {
        const QSignalBlocker blocker(ui->speechEngineCombo);
        const int index = ui->speechEngineCombo->findData(engine->id());
        if (index >= 0)
            ui->speechEngineCombo->setCurrentIndex(index);
    }

    ui->speechTestEdit->setText(m_tts->sampleText());

    refreshSpeechSpeed();
    refreshSpeechVoices();
    refreshSpeechPage();

    QTimer::singleShot(0, this, &MainWindow::maybeSuggestLanguagePreset);
}

void MainWindow::registerTtsEngine(TtsEngine *engine, const PythonController::Component &component)
{
    m_ttsEngines.append(engine);

    if (!component.id.isEmpty())
        m_pythonController->registerComponent(component);

    const QString prefix = QStringLiteral("[%1] ").arg(engine->id());

    connect(engine, &TtsEngine::logLine, this, [prefix](const QString &line) {
        Log(Logger::Level::Info, prefix + line);
    });

    connect(engine, &TtsEngine::errorOccurred, this, [this, engine](const QString &error) {
        if (engine == m_speaking)
            m_speechPending.clear();

        if (engine == m_tts || engine == m_speaking)
            refreshSpeechPage();

        if (engine == m_tts)
            ui->speechStatusLabel->setText(error);
    });

    connect(engine, &TtsEngine::audioReady, this, [this, engine](const QByteArray &wav) {
        if (engine == m_speaking || engine == m_tts)
            m_audioPlayer->play(wav);
    });

    connect(engine, &TtsEngine::stateChanged, this, [this, engine](TtsEngine::State) {
        if (engine == m_tts || engine == m_speaking)
            refreshSpeechPage();
    });

    connect(engine, &TtsEngine::voicesAvailable, this, [this, engine](const QStringList &) {
        if (engine != m_tts)
            return;

        const QString before = ui->speechVoiceCombo->currentData().toString();
        refreshSpeechVoices();

        if (ui->speechVoiceCombo->currentData().toString() != before)
            ui->speechTestEdit->setText(m_tts->sampleText());
    });
}

void MainWindow::populateSpeechEngines()
{
    const QSignalBlocker blocker(ui->speechEngineCombo);
    ui->speechEngineCombo->clear();

    const QList<QPair<TtsEngine::Kind, QString>> groups{
        {TtsEngine::Kind::Offline, tr("On this machine")},
        {TtsEngine::Kind::Online, tr("Over the internet")},
        {TtsEngine::Kind::Custom, tr("Your own server")}};

        for (const QPair<TtsEngine::Kind, QString> &group : groups) {
            bool headed = false;

            for (TtsEngine *engine : std::as_const(m_ttsEngines)) {
                if (engine->kind() != group.first)
                    continue;

                if (!headed) {
                    addSpeechEngineHeading(group.second);
                    headed = true;
                }

                ui->speechEngineCombo->addItem(engine->name(), engine->id());
            }
        }
}

void MainWindow::addSpeechEngineHeading(const QString &text)
{
    ui->speechEngineCombo->addItem(text);

    QStandardItemModel *model =
    qobject_cast<QStandardItemModel *>(ui->speechEngineCombo->model());
    if (!model)
        return;

    QStandardItem *item = model->item(ui->speechEngineCombo->count() - 1);
    if (!item)
        return;

    item->setFlags(item->flags() & ~(Qt::ItemIsSelectable | Qt::ItemIsEnabled));

    QFont font = ui->speechEngineCombo->font();
    font.setBold(true);
    item->setFont(font);
}

void MainWindow::initSpeech()
{
    m_audioPlayer = new AudioPlayer(this);
    m_notificationSound = new NotificationSound(this);

    ui->speechTextCombo->addItem(tr("Translation"), false);
    ui->speechTextCombo->addItem(tr("Original"), true);

    ui->speechSourceCombo->addItem(tr("Any source"), QString());
    ui->speechSourceCombo->addItem(tr("Screen (Tesseract)"), QStringLiteral("Tesseract"));
    ui->speechSourceCombo->addItem(tr("Screen (Ollama Vision)"), QStringLiteral("Ollama Vision"));
    ui->speechSourceCombo->addItem(tr("Clipboard"), QStringLiteral("Clipboard"));
    ui->speechSourceCombo->addItem(QStringLiteral("Hook"), QStringLiteral("Hook"));

    ui->speechTranslatorCombo->addItem(tr("Whichever answers first"), QString());
    ui->speechTranslatorCombo->addItem(QStringLiteral("Google"), QStringLiteral("Google"));
    for (const auto &info : webTranslators) {
        const QString name = QString::fromLatin1(info.name);
        ui->speechTranslatorCombo->addItem(name, name);
    }
    ui->speechTranslatorCombo->addItem(QStringLiteral("Ollama"), QStringLiteral("Ollama"));

    ui->speechModeCombo->addItem(tr("Automatic"), false);
    ui->speechModeCombo->addItem(tr("Manual (hotkey or button)"), true);

    ui->speechOnNewTranslationCombo->addItem(tr("Interrupt the current phrase"), true);
    ui->speechOnNewTranslationCombo->addItem(tr("Let the current phrase finish"), false);

    m_mediaDevices = new QMediaDevices(this);
    connect(m_mediaDevices, &QMediaDevices::audioOutputsChanged, this, &MainWindow::refreshSpeechDevices);
    refreshSpeechDevices();

    ui->speechTestButton->setToolTip(tr("Speaks with the settings as applied. Press Apply first to hear a change."));

    ui->speechEngineSettingsButton->setToolTip(tr("Settings for the chosen engine"));
    ui->speechEngineSettingsButton->setAccessibleName(tr("Engine settings"));

    PiperTts *piper = new PiperTts(this);
    registerTtsEngine(piper, {piper->id(), piper->name(),
        {QStringLiteral("piper-tts[http]")},
                      {QStringLiteral("piper"), QStringLiteral("flask")},
                      {}});

    EdgeTts *edge = new EdgeTts(this);
    registerTtsEngine(edge, {edge->id(), edge->name(),
                             {QStringLiteral("edge-tts"), QStringLiteral("flask")},
                             {QStringLiteral("edge_tts"), QStringLiteral("flask")},
                             tr("Edge TTS speaks through a Microsoft service rather than on "
                                "this machine, so every phrase - translated or original - is "
                                "sent over the internet, and nothing is spoken without a "
                                "connection. The download itself is a small one.")});

    CustomTts *custom = new CustomTts(this);
    registerTtsEngine(custom, {});

    populateSpeechEngines();
    setTtsEngine(piper);

    connect(m_audioPlayer, &AudioPlayer::errorOccurred, this, [this](const QString &error) {
        ui->speechStatusLabel->setText(error);
        refreshSpeechPage();
    });
    connect(m_audioPlayer, &AudioPlayer::playingChanged, this, [this](bool playing) {
        refreshSpeechPage();

        if (playing || m_speechPending.isEmpty())
            return;

        const QString text = m_speechPending;
        m_speechPending.clear();

        if (m_speaking)
            m_speaking->synthesize(replaceText(QStringLiteral("Speech"), text));
    });

    connect(ui->speechVoiceCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        const QString key = ui->speechVoiceCombo->currentData().toString();
        if (!key.isEmpty() && key != m_tts->voice())
            markSpeechChanged();
    });

    connect(ui->speechSpeedSpin, &QDoubleSpinBox::valueChanged, this, [this](double multiplier) {
        const int percent = qRound(multiplier * 100.0);
        if (percent == m_tts->speed())
            return;

        m_tts->setSpeed(percent);
        markSpeechChanged();
    });

    connect(ui->speechVolumeSlider, &QSlider::valueChanged, this, [this](int percent) {
        ui->speechVolumeValueLabel->setText(QStringLiteral("%1 %").arg(percent));
        m_audioPlayer->setVolume(percent);
    });

    connect(m_pythonController, &PythonController::jobFinished, this,
            [this](const QString &id, bool ok, const QString &) {
                if (id != m_tts->id())
                    return;

                if (!ok || !m_pythonController->componentReady(id)) {
                    stopSpeech();
                    disableSpeech();
                    return;
                }

                if (m_speechOn)
                    startSpeech();
            });

    connect(m_translationController, &TranslationController::translationReady, this,
            [this](const QString &source, const QString &translatorName,
                   const QString &original, const QString &translated) {
                if (translated.isEmpty())
                    return;

                if (ui->speechTextCombo->currentData().toBool())
                    return;

                if (!speechAcceptsSource(source))
                    return;

                const QString wanted = ui->speechTranslatorCombo->currentData().toString();
                if (wanted.isEmpty()) {
                    if (m_speechSpokenOriginals.value(source) == original)
                        return;

                    m_speechSpokenOriginals.insert(source, original);
                } else if (translatorName != wanted) {
                    return;
                }
            offerSpeech(translated);
        });

    connect(m_translationController, &TranslationController::originalReady, this,
            [this](const QString &source, const QString &original, bool) {
                if (original.isEmpty())
                    return;

                if (!ui->speechTextCombo->currentData().toBool())
                    return;

                if (!speechAcceptsSource(source))
                    return;

                offerSpeech(original);
            });
}

void MainWindow::refreshSpeechPage()
{
    QString status;
    switch (m_tts->state()) {
        case TtsEngine::State::Stopped:
            status = tr("Not running");
            break;
        case TtsEngine::State::Starting:
            status = tr("Starting...");
            break;
        case TtsEngine::State::Ready:
            status = m_tts->voice().isEmpty()
            ? tr("Ready at %1, no voice chosen yet").arg(m_tts->baseUrl())
            : tr("Ready at %1, voice %2")
            .arg(m_tts->baseUrl(), m_tts->voiceLabel(m_tts->voice()));
            break;
        case TtsEngine::State::Failed:
            status = tr("Failed");
            break;
    }

    if (m_speaking && m_speaking != m_tts)
        status = tr("Not applied yet — %1 is still in use").arg(m_speaking->name());

    ui->speechStatusLabel->setText(status);
    ui->speechEngineNote->setText(m_tts->summary());
    ui->speechEngineSettingsButton->setEnabled(m_tts->hasSettings());
    ui->speechTestButton->setEnabled(m_tts->state() == TtsEngine::State::Ready);
    ui->speechStopButton->setEnabled(speechBusy());
    ui->speechTranslatorCombo->setEnabled(!ui->speechTextCombo->currentData().toBool());
    ui->speechOnNewTranslationCombo->setEnabled(!speechManual());

    if (m_outputWindow)
        m_outputWindow->setSpeechBusy(speechBusy());
}

void MainWindow::refreshSpeechVoices(VoiceToShow show)
{
    const QSignalBlocker blocker(ui->speechVoiceCombo);
    const QStringList voices = m_tts->availableVoices();

    const QString shownNow = show == VoiceToShow::Pending
    ? ui->speechVoiceCombo->currentData().toString()
    : QString();

    const QString wanted = shownNow.isEmpty() ? m_tts->voice() : shownNow;

    QList<QPair<QString, QString>> shown;
    shown.reserve(voices.size());

    for (const QString &key : voices)
        shown.append({m_tts->voiceLabel(key), key});

    std::sort(shown.begin(), shown.end(),
              [](const QPair<QString, QString> &a, const QPair<QString, QString> &b) {
                  return a.first.localeAwareCompare(b.first) < 0;
              });

    ui->speechVoiceCombo->clear();
    for (const QPair<QString, QString> &voice : std::as_const(shown))
        ui->speechVoiceCombo->addItem(voice.first, voice.second);

    int index = ui->speechVoiceCombo->findData(wanted);

    if (index < 0 && wanted != m_tts->voice())
        index = ui->speechVoiceCombo->findData(m_tts->voice());

    if (index >= 0) {
        ui->speechVoiceCombo->setCurrentIndex(index);
    } else if (!shown.isEmpty()) {
        const QString had = m_tts->voice();
        const QString replacement = shown.first().second;

        ui->speechVoiceCombo->setCurrentIndex(0);
        setSpeechVoice(replacement);

        if (!had.isEmpty())
            storeSpeechVoice(replacement);
    }

    ui->speechVoiceCombo->setEnabled(!voices.isEmpty());
    ui->speechVoiceCombo->setToolTip(
        !voices.isEmpty()               ? QString()
        : !m_tts->needsVoiceToStart()   ? tr("The list comes from the service; switch speech on "
                                             "and apply once to read it.")
        : m_tts->useExternalServer()    ? tr("The server has not reported its voices yet.")
        : tr("Open the engine settings to download a voice."));
}

void MainWindow::refreshSpeechSpeed()
{
    const QSignalBlocker blocker(ui->speechSpeedSpin);
    ui->speechSpeedSpin->setValue(m_tts->speed() / 100.0);
}

void MainWindow::markSpeechChanged()
{
    m_speechChanged = true;
    ui->buttonBox->button(QDialogButtonBox::Apply)->setEnabled(true);
}

void MainWindow::setSpeechVoice(const QString &key)
{
    if (key == m_tts->voice())
        return;

    m_tts->setVoice(key);

    ui->speechTestEdit->setText(m_tts->sampleText());
}

void MainWindow::storeSpeechVoice(const QString &key)
{
    QJsonObject speech = Config::getValue("speech").toJsonObject();
    QJsonObject settings = speech.value(m_tts->id()).toObject();

    if (settings.value(QStringLiteral("voice")).toString() == key)
        return;

    settings["voice"] = key;
    speech[m_tts->id()] = settings;

    Config::setValue("speech", speech);
    Config::save();
}

void MainWindow::startSpeech()
{
    if (m_speaking && m_speaking != m_tts)
        stopSpeech();

    if (m_tts->useExternalServer()) {
        m_speaking = m_tts;
        m_tts->start();
        return;
    }

    if (!m_pythonController->componentReady(m_tts->id())) {
        m_pythonController->installComponent(m_tts->id());
        return;
    }

    if (m_tts->needsVoiceToStart() && m_tts->availableVoices().isEmpty()) {
        DialogUtils::information(this, m_tts->name(),
                                 tr("Open the engine settings and download a voice first."));
        disableSpeech();
        return;
    }

    m_speaking = m_tts;
    m_tts->start();
}

void MainWindow::stopSpeech()
{
    m_speechPending.clear();
    m_speechSpokenOriginals.clear();
    m_audioPlayer->stop();

    if (!m_speaking)
        return;

    m_speaking->stop();
    m_speaking = nullptr;
}

void MainWindow::disableSpeech()
{
    {
        const QSignalBlocker blocker(ui->speechEnabled);
        ui->speechEnabled->setChecked(false);
    }

    m_speechOn = false;

    if (m_outputWindow)
        m_outputWindow->setSpeechEnabled(false);

    QJsonObject speech = Config::getValue("speech").toJsonObject();
    if (!speech["is_speech"].toBool())
        return;

    speech["is_speech"] = false;
    Config::setValue("speech", speech);
    Config::save();
}

void MainWindow::speak(const QString &text)
{
    if (!m_speaking)
        return;

    const bool interrupt = ui->speechOnNewTranslationCombo->currentData().toBool();

    if (!interrupt && speechBusy()) {
        m_speechPending = text;
        return;
    }

    m_speechPending.clear();
    m_audioPlayer->stop();
    m_speaking->synthesize(replaceText(QStringLiteral("Speech"), text));

    refreshSpeechPage();
}

void MainWindow::offerSpeech(const QString &text)
{
    m_speechLastText = text;

    if (!m_speechOn || speechManual())
        return;

    speak(text);
}

void MainWindow::toggleSpeech(bool announce)
{
    if (m_speechOn) {
        stopSpeech();
        disableSpeech();
        refreshSpeechPage();

        if (announce && ui->speechToggleSoundCheckBox->isChecked())
            m_notificationSound->playDisabled();
        return;
    }

    {
        const QSignalBlocker blocker(ui->speechEnabled);
        ui->speechEnabled->setChecked(true);
    }

    m_speechOn = true;

    if (m_outputWindow)
        m_outputWindow->setSpeechEnabled(true);

    QJsonObject speech = Config::getValue("speech").toJsonObject();
    if (!speech["is_speech"].toBool()) {
        speech["is_speech"] = true;
        Config::setValue("speech", speech);
        Config::save();
    }

    const bool current = m_speaking == m_tts && (m_tts->state() == TtsEngine::State::Ready
                                              || m_tts->state() == TtsEngine::State::Starting);

    if (!current)
        startSpeech();

    refreshSpeechPage();

    if (announce && ui->speechToggleSoundCheckBox->isChecked())
        m_notificationSound->playEnabled();

    maybeSuggestLanguagePreset();
}

void MainWindow::speakLastText()
{
    if (!m_speaking || m_speechLastText.isEmpty())
        return;

    m_speechPending.clear();
    m_audioPlayer->stop();
    m_speaking->synthesize(replaceText(QStringLiteral("Speech"), m_speechLastText));

    refreshSpeechPage();
}

bool MainWindow::speechManual() const
{
    return ui->speechModeCombo->currentData().toBool();
}

bool MainWindow::speechBusy() const
{
    return (m_speaking && m_speaking->synthesizing())
    || (m_tts && m_tts->synthesizing())
    || m_audioPlayer->isPlaying();
}

void MainWindow::refreshSpeechDevices()
{
    QStringList names;
    for (const QAudioDevice &device : QMediaDevices::audioOutputs()) {
        const QString name = device.description();

        if (!name.isEmpty() && !names.contains(name))
            names << name;
    }

    if (names == m_speechOutputNames && ui->speechDeviceCombo->count() > 0)
        return;

    m_speechOutputNames = names;
    Log(Logger::Level::Info, QStringLiteral("[speech] audio outputs: %1").arg(names.join(QStringLiteral(", "))));

    const QString selected = ui->speechDeviceCombo->currentData().toString();
    const QSignalBlocker blocker(ui->speechDeviceCombo);

    ui->speechDeviceCombo->clear();
    ui->speechDeviceCombo->addItem(tr("System default"), QString());

    for (const QString &name : names)
        ui->speechDeviceCombo->addItem(name, name);

    selectSpeechDevice(selected);
}

void MainWindow::selectSpeechDevice(const QString &name)
{
    const int index = ui->speechDeviceCombo->findData(name);
    if (index < 0 && !name.isEmpty())
        Log(Logger::Level::Warning, QStringLiteral("[speech] saved audio device \"%1\" not found, using system default").arg(name));
    ui->speechDeviceCombo->setCurrentIndex(index >= 0 ? index : 0);
}

bool MainWindow::speechAcceptsSource(const QString &source) const
{
    const QString wanted = ui->speechSourceCombo->currentData().toString();
    if (wanted.isEmpty())
        return true;

    if (wanted == QLatin1String("Hook"))
        return source.startsWith(QLatin1String("Hook"));

    return source == wanted;
}

// ===============================================================
// unsaved changes
// ===============================================================

bool MainWindow::widgetChanged(QWidget *widget)
{
    return widget->property("changed").toBool();
}

void MainWindow::setPropertyChanged(const bool &value)
{
    m_generalChanged = value;
    m_outputChanged = value;
    m_textProcessingChanged = value;
    m_translatorChanged = value;
    m_proxyChanged = value;
    m_pythonChanged = value;
    m_speechChanged = value;

    for (QObject *w : m_changedWidgets) {
        if (w) w->setProperty("changed", QVariant(value));
    }
}

// ===============================================================
// menus and previews
// ===============================================================

QMenu* MainWindow::createMenu(const QString &title, void (MainWindow::*slot)())
{
    QMenu *menu = new QMenu(this);
    menu->addAction(title, this, slot);
    return menu;
}

void MainWindow::showContextMenu(const QPoint &pos)
{
    if (HoverLabel *label = qobject_cast<HoverLabel*>(sender())) {
        if (QMenu *menu = contextMenus.value(label)) {
            label->setHoverState(false);
            menu->exec(label->mapToGlobal(pos));
        }
    }
}

PreviewWindow* MainWindow::createPreviewWindow(const QString &title, void (OpenCV::*frameSignal)(const QImage&))
{
    auto *preview = new PreviewWindow();
    preview->setWindowTitle(title);
    preview->resize(640, 480);
    preview->setMinimumSize(320, 240);
    preview->setAttribute(Qt::WA_DeleteOnClose);
    preview->show();

    connect(m_opencv, frameSignal, preview, &PreviewWindow::setCurrentFrame);
    connect(this, &MainWindow::screenCastFinished, preview, &PreviewWindow::clearFrame);

    return preview;
}

void MainWindow::openOriginalPreview()
{
    createPreviewWindow(tr("Original Screencast Preview"), &OpenCV::currentOriginalFrame);
}

void MainWindow::openProcessedPreview()
{
    createPreviewWindow(tr("Processed Screencast Preview"), &OpenCV::currentProcessedFrame);
}

// ===============================================================
// global shortcuts
// ===============================================================

bool MainWindow::hotkeysBlocked() const
{
    return QApplication::activeModalWidget() != nullptr;
}

// ===============================================================
// overlay
// ===============================================================

void MainWindow::showHistory()
{
    closeRegionSelector();

    emit showHistoryRequested();
}

void MainWindow::toggleOutputWindow()
{
    const int mode = ui->outputTextExternalWindowMode->currentIndex();
    const bool selectorClosed = closeRegionSelector();

    if (mode != 2 && !selectorClosed && !m_outputWindow->isMinimized()) {
        setOutputWindowModeNow(2);
        return;
    }

    if (mode == 2) setOutputWindowModeNow(m_lastVisibleOutputWindowMode);
    m_outputWindow->showNormal();
}

void MainWindow::setOutputWindowModeNow(int index)
{
    {
        QSignalBlocker blocker(ui->outputTextExternalWindowMode);
        ui->outputTextExternalWindowMode->setCurrentIndex(index);
    }

    applyOutputWindowMode(index);

    QJsonObject output = Config::getValue("output").toJsonObject();
    output["text_external_window_mode"] = index;
    Config::setValue("output", output);
    Config::save();
}

bool MainWindow::closeRegionSelector()
{
    if (m_regionSelector->isHidden()) return false;

    m_regionSelector->hide();
    if (ui->outputTextExternalWindowMode->currentIndex() != 2) m_outputWindow->show();
    return true;
}

void MainWindow::showRegionSelector()
{
    QRect primaryScreenGeometry = QApplication::primaryScreen()->geometry();
    m_regionSelector->setPixmap(QPixmap::fromImage(m_lastFrame.copy().scaled(primaryScreenGeometry.width() * this->devicePixelRatio(), primaryScreenGeometry.height() * this->devicePixelRatio(), Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    m_regionSelector->move(m_screen->geometry().x(), m_screen->geometry().y());

    if (ui->outputTextExternalWindowMode->currentIndex() != 2)
        m_outputWindow->hide();

    m_regionSelector->showFullScreen();
}

// ===============================================================
// screen casting
// ===============================================================

void MainWindow::initScreenCast()
{
    connect(m_captureController, &CaptureController::frameBufferReady,
            m_opencv, &OpenCV::setCurrentFrameBuffer);

    // Persist restore token from Portal session
    connect(m_captureController, &CaptureController::restoreTokenChanged, this,
            [](const QString &token) {
                QJsonObject screencast;
                screencast["restore_token"] = token;
                Config::setValue("screencast_portal", screencast);
                Config::save();
            });

    // When the controller is about to tear down its backend, stop OpenCV first
    connect(m_captureController, &CaptureController::aboutToReconfigure, this, &MainWindow::clearScreencastPreview);

    // After a new backend is producing frames, re-enable OpenCV
    connect(m_captureController, &CaptureController::captureRestarted, this, [this] {
        if (m_opencv) m_opencv->setIsStopped(false);
    });

    // Framerate
    m_captureController->setFramerate(ui->outputGeneralBoxFramerate->currentText());
    connect(ui->outputGeneralBoxFramerate, &QComboBox::currentTextChanged,
            m_captureController, &CaptureController::setFramerate);

    // OpenCV
    connect(m_opencv, &OpenCV::currentOriginalFrame, this, &MainWindow::setCurrentOriginalFrame);
    connect(m_opencv, &OpenCV::currentProcessedFrame, this, &MainWindow::setCurrentProcessedFrame);
    connect(m_opencv, &OpenCV::currentProcessedMat, this, &MainWindow::setCurrentProcessedMat);
    connect(m_regionSelector, &RegionSelectorWindow::currentRoi, m_opencv, &OpenCV::setCurrentRoi);
    connect(m_regionSelector, &RegionSelectorWindow::currentRoi, this, [this] {
        // In "Follow OCR zone" mode the panel follows the new zone
        if (m_overlaySettingsDialog->ui->overlayZoneModeCombo->currentIndex() == 0) pushOverlayStyleToController();
        pushOverlayOcrZones();
    });
    connect(m_regionSelector, &RegionSelectorWindow::currentInnerRoi, m_opencv, &OpenCV::setCurrentIgnoreRoi);
    connect(m_regionSelector, &RegionSelectorWindow::currentInnerRoi, this, [this] { pushOverlayOcrZones(); });

    // Target config (loaded earlier into m_isCaptureDesktop / m_currentDisplay / m_currentWindow)
    m_captureController->setCaptureDesktop(m_isCaptureDesktop);
    if (m_isCaptureDesktop) {
        m_captureController->setDisplayIndex(m_currentDisplay);
    } else {
        m_captureController->setCurrentWindow(m_currentWindow);
    }

    m_captureController->initialize(m_currentRestoreToken);

    auto wireScreenCastWindow = [this] {
        if (auto *w = m_captureController->screenCastWindow()) {
            connect(w, &ScreenCastWindow::screencastWindowShown, this, [this, w] {
                connect(m_opencv, &OpenCV::currentOriginalFrame, w, &ScreenCastWindow::setCurrentOriginalFrame);
            });
            connect(w, &ScreenCastWindow::screencastWindowHidden, this, [this, w] {
                disconnect(m_opencv, &OpenCV::currentOriginalFrame, w, &ScreenCastWindow::setCurrentOriginalFrame);
            });
        }
    };
    wireScreenCastWindow();

    connect(m_overlayGameSwitcherDialog, &OverlayGameSwitcherDialog::switcherShown, this, [this] {
        connect(m_opencv, &OpenCV::currentOriginalFrame, this, &MainWindow::forwardFrameToSwitcherPreview);
    });
    connect(m_overlayGameSwitcherDialog, &OverlayGameSwitcherDialog::switcherHidden, this, [this] {
        disconnect(m_opencv, &OpenCV::currentOriginalFrame, this, &MainWindow::forwardFrameToSwitcherPreview);
    });

#ifdef Q_OS_LINUX
    // If Portal fails at runtime, the controller swaps to ScreenCast backend
    // and creates a ScreenCastWindow. Re-attempt wiring after that happens
    connect(m_captureController, &CaptureController::captureFinished, this, wireScreenCastWindow);
#endif

    if (!ui->outputToggledScreencast->isChecked()) {
        m_captureController->start();
    }
}

// ===============================================================
// hook
// ===============================================================

void MainWindow::flushHookBurst()
{
    if (m_hookBurstBuffer.isEmpty())
        return;

    const QStringList winners = m_outputWindow->hookSourcesToOutput(m_hookBurstBuffer.keys());
    QStringList sent;
    for (const QString &src : winners)
        if (m_hookBurstBuffer.contains(src))
            sent << src;

    m_outputWindow->beginHookBatch(sent);

    for (const QString &src : sent)
        m_translationController->translate(src, m_hookBurstBuffer.value(src));

    m_hookBurstBuffer.clear();
}

// ===============================================================
// preset [speech]
// ===============================================================

QString MainWindow::presetsDirPath() const
{
    return Config::getConfigDirPath() + QStringLiteral("presets/");
}

static int presetVersion(const QString &path)
{
    QFile file(path);
    if (!file.open(QFile::ReadOnly))
        return -1;

    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    return doc.isObject() ? doc.object().value(QStringLiteral("version")).toInt(0) : 0;
}

void MainWindow::ensurePresetsSeed()
{
    QDir dir(presetsDirPath());
    if (!dir.exists()) {
        dir.mkpath(QStringLiteral("."));
    }

    const QString seeded = dir.filePath(QStringLiteral("tts_ru.json"));
    const QString builtin = QStringLiteral(":/presets/tts_ru.json");

    if (QFileInfo::exists(seeded)) {
        if (presetVersion(builtin) <= presetVersion(seeded)) {
            return;
        }
        QFile::remove(seeded);
    }

    if (QFile::copy(builtin, seeded)) {
        QFile::setPermissions(seeded, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
    } else {
        Log(Logger::Level::Warning, QStringLiteral("[text] could not seed built-in preset into ") + seeded);
    }
}

void MainWindow::setupReplacementPresets()
{
    ensurePresetsSeed();

    QMenu *menu = new QMenu(this);
    connect(menu, &QMenu::aboutToShow, this, &MainWindow::rebuildPresetMenu);
    ui->textProcessingPresetButton->setMenu(menu);
}

void MainWindow::rebuildPresetMenu()
{
    QMenu *menu = ui->textProcessingPresetButton->menu();
    if (!menu)
        return;

    menu->clear();

    const QFileInfoList files = QDir(presetsDirPath()).entryInfoList({ QStringLiteral("*.json") }, QDir::Files, QDir::Name);

    for (const QFileInfo &info : files) {
        const QString path = info.absoluteFilePath();
        QString name;
        QJsonArray rules;
        const QString label = readPresetFile(path, name, rules) ? name : info.completeBaseName();
        menu->addAction(label, this, [this, path] { choosePresetTarget(path); });
    }

    if (files.isEmpty())
        menu->addAction(tr("No presets found"))->setEnabled(false);

    menu->addSeparator();
    menu->addAction(tr("Load from file…"), this, &MainWindow::importPresetFile);
    menu->addAction(tr("Export current profile…"), this, &MainWindow::exportCurrentProfile);
    menu->addAction(tr("Open presets folder"), this, &MainWindow::openPresetsFolder);
}

bool MainWindow::readPresetFile(const QString &path, QString &name, QJsonArray &rules, QString *lang)
{
    if (lang)
        lang->clear();

    QFile file(path);
    if (!file.open(QFile::ReadOnly)) {
        Log(Logger::Level::Warning, QStringLiteral("[text] preset: cannot open %1").arg(path));
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        Log(Logger::Level::Warning, QStringLiteral("[text] preset %1: invalid JSON (%2)").arg(path, parseError.errorString()));
        return false;
    }

    if (doc.isObject()) {
        const QJsonObject obj = doc.object();
        name = obj["name"].toString();
        rules = obj["rules"].toArray();
        if (lang) {
            *lang = obj["lang"].toString();
        }
    } else if (doc.isArray()) {
        name.clear();
        rules = doc.array();
    } else {
        return false;
    }

    if (name.isEmpty())
        name = QFileInfo(path).completeBaseName();

    return true;
}

void MainWindow::choosePresetTarget(const QString &path)
{
    QString presetName;
    QJsonArray rules;
    if (!readPresetFile(path, presetName, rules) || rules.isEmpty()) {
        QMessageBox::warning(this, tr("Load preset"), tr("This preset file could not be read."));
        return;
    }

    const QString currentLabel = m_activeProfile.isEmpty() ? tr("Default") : m_activeProfile;

    QMessageBox box(this);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(tr("Load preset"));
    box.setText(tr("Load preset \"%1\".").arg(presetName));
    box.setInformativeText(tr("Load it into a new profile, or add it to the current profile \"%1\"?").arg(currentLabel));
    QPushButton *newBtn = box.addButton(tr("New profile"), QMessageBox::AcceptRole);
    QPushButton *curBtn = box.addButton(tr("Add to current"), QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(newBtn);
    box.exec();

    QAbstractButton *clicked = box.clickedButton();
    if (clicked == newBtn) {
        applyReplacementPresetFile(path, false);
    } else if (clicked == curBtn) {
        applyReplacementPresetFile(path, true);
    }
}

void MainWindow::applyReplacementPresetFile(const QString &path, bool intoCurrentProfile, bool commitNow)
{
    QString presetName;
    QJsonArray rules;
    if (!readPresetFile(path, presetName, rules)) {
        QMessageBox::warning(this, tr("Load preset"), tr("This preset file could not be read."));
        return;
    }

    const QString targetProfile = intoCurrentProfile ? m_activeProfile : presetName;
    if (!intoCurrentProfile) {
        if (!m_ruleProfiles.contains(targetProfile)) {
            m_ruleProfiles << targetProfile;
        }
        m_replacementRules.erase(std::remove_if(m_replacementRules.begin(),
                                                m_replacementRules.end(),
                                                [&targetProfile](const ReplacementRule &r) {
                                                    return r.profile == targetProfile;
                                                }), m_replacementRules.end());
    }

    for (const QJsonValue &value : std::as_const(rules)) {
        const QJsonObject rowObject = value.toObject();

        ReplacementRule rule;
        rule.regex = rowObject["regex"].toBool();
        rule.source = rowObject["source"].toString();
        rule.from = rowObject["from"].toString();
        rule.to = rowObject["to"].toString();
        rule.profile = targetProfile;

        const bool exists = std::any_of(m_replacementRules.cbegin(),
                                        m_replacementRules.cend(),
                                        [&rule](const ReplacementRule &existing) {
                                            return existing.regex == rule.regex && existing.source == rule.source
                                                   && existing.from == rule.from && existing.to == rule.to
                                                   && existing.profile == rule.profile;
                                        });

        if (exists)
            continue;

        m_replacementRules << rule;
    }

    m_activeProfile = targetProfile;
    refreshProfileBox();

    if (commitNow) {
        m_liveProfile = m_activeProfile;
        persistProfilesMeta();
        persistReplacementRules();
    } else {
        persistProfilesMeta();
        markRulesChanged();
    }
}

void MainWindow::importPresetFile()
{
    const QString src = QFileDialog::getOpenFileName(this, tr("Load preset"), QString(), tr("Preset files (*.json)"));

    if (src.isEmpty())
        return;

    QString name;
    QJsonArray rules;
    if (!readPresetFile(src, name, rules) || rules.isEmpty()) {
        QMessageBox::warning(this, tr("Load preset"), tr("This preset file could not be read."));
        return;
    }

    QDir dir(presetsDirPath());
    if (!dir.exists())
        dir.mkpath(QStringLiteral("."));

    const QFileInfo srcInfo(src);
    if (srcInfo.absolutePath() == QFileInfo(dir.path()).absoluteFilePath()) {
        choosePresetTarget(src);
        return;
    }

    QString dest = dir.filePath(srcInfo.fileName());
    for (int n = 1; QFileInfo::exists(dest); ++n)
        dest = dir.filePath(srcInfo.completeBaseName() + QStringLiteral("_%1.").arg(n) + srcInfo.suffix());

    if (!QFile::copy(src, dest)) {
        QMessageBox::warning(this, tr("Load preset"), tr("The preset could not be copied into the presets folder."));
        return;
    }
    QFile::setPermissions(dest, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);

    choosePresetTarget(dest);
}

void MainWindow::exportCurrentProfile()
{
    commitReplacementTable();

    const QString profileName = m_activeProfile.isEmpty() ? tr("Default") : m_activeProfile;

    QJsonArray rules;
    for (const ReplacementRule &rule : std::as_const(m_replacementRules)) {
        if (rule.profile != m_activeProfile)
            continue;

        QJsonObject row;
        row["regex"] = rule.regex;
        row["source"] = rule.source;
        row["from"] = rule.from;
        row["to"] = rule.to;
        rules.append(row);
    }

    if (rules.isEmpty()) {
        QMessageBox::information(this, tr("Export preset"), tr("This profile has no rules to export."));
        return;
    }

    QDir dir(presetsDirPath());
    if (!dir.exists())
        dir.mkpath(QStringLiteral("."));

    QString suggested = profileName;
    suggested.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|]")), QStringLiteral("_"));
    if (suggested.isEmpty())
        suggested = QStringLiteral("preset");

    const QString path = QFileDialog::getSaveFileName(this, tr("Export preset"),
        dir.filePath(suggested + QStringLiteral(".json")), tr("Preset files (*.json)"));
    if (path.isEmpty())
        return;

    QJsonObject root;
    root["name"] = profileName;
    root["rules"] = rules;

    QFile file(path);
    if (!file.open(QFile::WriteOnly | QFile::Truncate)) {
        QMessageBox::warning(this, tr("Export preset"), tr("The preset could not be written."));
        return;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));

    Log(Logger::Level::Info, QStringLiteral("[text] exported profile '%1' (%2 rule(s)) to %3").arg(profileName).arg(rules.size()).arg(path));
}

void MainWindow::openPresetsFolder()
{
    QDir dir(presetsDirPath());
    if (!dir.exists())
        dir.mkpath(QStringLiteral("."));

    QDesktopServices::openUrl(QUrl::fromLocalFile(dir.path()));
}

void MainWindow::persistOfferedPresetLangs()
{
    QJsonObject textProcessing = Config::getValue("text_processing").toJsonObject();

    QJsonArray langs;
    QStringList sorted = m_offeredPresetLangs.values();
    sorted.sort();
    for (const QString &lang : std::as_const(sorted))
        langs.append(lang);

    if (textProcessing["offered_preset_langs"].toArray() == langs)
        return;

    textProcessing["offered_preset_langs"] = langs;
    Config::setValue("text_processing", textProcessing);
    Config::save();
}

QString MainWindow::currentSpeechLang() const
{
    if (!m_tts) return QString();
    return m_tts->voiceLanguage(m_tts->voice());
}

void MainWindow::maybeSuggestLanguagePreset()
{
    if (m_suggestingPreset)
        return;

    if (!m_speechOn)
        return;

    if (!ui->speechOfferPresetsCheckBox->isChecked())
        return;

    const QString lang = currentSpeechLang();
    if (lang.isEmpty() || m_offeredPresetLangs.contains(lang))
        return;

    QString presetPath;
    QString presetName;

    const QFileInfoList files = QDir(presetsDirPath()).entryInfoList({ QStringLiteral("*.json") }, QDir::Files, QDir::Name);

    for (const QFileInfo &info : files) {
        QString name;
        QString fileLang;
        QJsonArray rules;
        if (readPresetFile(info.absoluteFilePath(), name, rules, &fileLang)
            && !fileLang.isEmpty() && fileLang.compare(lang, Qt::CaseInsensitive) == 0) {
            presetPath = info.absoluteFilePath();
            presetName = name;
            break;
        }
    }

    if (presetPath.isEmpty())
        return;

    const QString currentLabel = m_activeProfile.isEmpty() ? tr("Default") : m_activeProfile;

    QMessageBox box(this);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(tr("TTS preset"));
    box.setText(tr("A ready-made TTS preset \"%1\" is available.").arg(presetName));
    box.setInformativeText(tr("It adds text-normalization rules under Text processing → "
                              "String replacement, where you can also load it yourself later."
                              "\n\nLoad it into a new profile, or add it to "
                              "the current profile \"%1\"?").arg(currentLabel));

    QPushButton *newBtn = box.addButton(tr("New profile"), QMessageBox::AcceptRole);
    QPushButton *curBtn = box.addButton(tr("Add to current"), QMessageBox::AcceptRole);
    box.addButton(tr("Not now"), QMessageBox::RejectRole);
    box.setDefaultButton(newBtn);
    box.setWindowModality(Qt::WindowModal);
    box.setWindowFlag(Qt::WindowStaysOnTopHint, true);

    m_suggestingPreset = true;
    box.show();
    box.raise();
    box.activateWindow();
    box.exec();
    m_suggestingPreset = false;

    QAbstractButton *clicked = box.clickedButton();
    if (clicked == newBtn) {
        applyReplacementPresetFile(presetPath, false, true);
    } else if (clicked == curBtn) {
        applyReplacementPresetFile(presetPath, true, true);
    }

    m_offeredPresetLangs.insert(lang);
    persistOfferedPresetLangs();
}

// ===============================================================
// text replacement
// ===============================================================

QTableWidgetItem *MainWindow::makeRegexFlagItem(bool checked)
{
    QTableWidgetItem *item = new QTableWidgetItem();
    item->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    item->setTextAlignment(Qt::AlignCenter);
    return item;
}

QString MainWindow::replaceText(const QString &source, QString output)
{
    for (const ReplacementRule &rule : std::as_const(m_replacementRules)) {
        if (rule.profile != m_liveProfile)
            continue;
        if (rule.from.isEmpty())
            continue;
        if (!rule.source.isEmpty() && rule.source.compare(source, Qt::CaseInsensitive) != 0)
            continue;

        if (rule.regex) {
            QRegularExpression re(rule.from);
            if (re.isValid())
                output.replace(re, rule.to);
        } else {
            output.replace(rule.from, rule.to);
        }
    }

    return output;
}

void MainWindow::markRulesChanged()
{
    m_textProcessingChanged = true;
    ui->textProcessingTableWidget->setProperty("changed", true);
    ui->buttonBox->button(QDialogButtonBox::Apply)->setEnabled(true);
}

// ===============================================================
// profiles and bindings
// ===============================================================

void MainWindow::saveProfileBindings()
{
    QJsonObject bindings;
    for (auto it = m_profileBindings.constBegin(); it != m_profileBindings.constEnd(); ++it) {
        if (it.value().isEmpty())
            continue;
        QStringList targets = it.value().values();
        targets.sort();
        QJsonArray arr;
        for (const QString &target : std::as_const(targets)) {
            arr.append(target);
        }
        bindings[it.key()] = arr;
    }

    QJsonObject textProcessing = Config::getValue("text_processing").toJsonObject();
    if (textProcessing["profile_bindings"].toObject() == bindings)
        return;

    textProcessing["profile_bindings"] = bindings;
    Config::setValue("text_processing", textProcessing);
    Config::save();
}

QString MainWindow::activeHookTargetKey() const
{
    const QString plugin = m_hookController->currentRunningPlugin();
    if (plugin.isEmpty())
        return QString();

    QString process = m_hookController->runningEngineProcess();
    if (process.isEmpty()) {
        for (const auto &p : m_registry) {
            if (p.name == plugin) {
                process = p.targetExecutables.value(0);
                break;
            }
        }
    }
    return plugin + QStringLiteral("|") + process;
}

QString MainWindow::currentGameLabel() const
{
    const QString plugin = m_hookController->currentRunningPlugin();

    if (plugin.isEmpty())
        return QString();

    const QString process = m_hookController->runningEngineProcess();
    if (!process.isEmpty())
        return process;

    for (const auto &p : m_registry) {
        if (p.name == plugin) {
            return p.targetTitle.isEmpty() ? p.name : p.targetTitle;
        }
    }
    return plugin;
}

QString MainWindow::hookTargetLabel(const QString &key) const
{
    const QString plugin = key.section(QLatin1Char('|'), 0, 0);
    const QString process = key.section(QLatin1Char('|'), 1);
    for (const auto &p : m_registry) {
        if (p.name != plugin) {
            continue;
        }
        if ((p.category == QLatin1String("game") || p.category == QLatin1String("application")) && !p.targetTitle.isEmpty()) {
            return QStringLiteral("%1 (%2)").arg(p.targetTitle, p.name);
        }
        break;
    }

    if (process.isEmpty())
        return plugin;
    return QStringLiteral("%1 (%2)").arg(process, plugin);
}

void MainWindow::refreshBindingBox()
{
    QComboBox *box = ui->textProcessingBindingBox;
    const QSignalBlocker blocker(box);

    box->clear();

    QStringList targets = m_profileBindings.value(m_activeProfile).values();
    targets.sort();
    if (targets.isEmpty()) {
        box->addItem(tr("None"), QString());
    } else {
        for (const QString &key : std::as_const(targets)) {
            box->addItem(hookTargetLabel(key), key);
        }
    }

    const QString target = activeHookTargetKey();
    const int currentIdx = target.isEmpty() ? -1 : box->findData(target);
    box->setCurrentIndex(currentIdx >= 0 ? currentIdx : 0);

    const bool canAdd = !target.isEmpty() && !m_profileBindings.value(m_activeProfile).contains(target);

    ui->textProcessingBindingAddButton->setEnabled(canAdd);
    ui->textProcessingBindingRemoveButton->setEnabled(!box->currentData().toString().isEmpty());
}

void MainWindow::activateProfileForHook()
{
    const QString target = activeHookTargetKey();

    bool found = false;
    QString bound;
    if (!target.isEmpty()) {
        QStringList candidates = m_ruleProfiles;
        candidates.append(QString());
        for (const QString &profile : std::as_const(candidates)) {
            if (m_profileBindings.value(profile).contains(target)) {
                found = true;
                bound = profile;
                break;
            }
        }
    }

    if (target != m_lastHookTarget) {
        // A different game (or none) is running now - any earlier manual
        // pick was scoped to the previous game, so it no longer applies
        if (m_profileHookState == ProfileHookState::ManualOverride)
            m_profileHookState = ProfileHookState::Idle;
        m_lastHookTarget = target;
    }

    if (found && m_profileHookState != ProfileHookState::ManualOverride) {
        if (bound != m_liveProfile) {
            if (m_profileHookState != ProfileHookState::AutoSwitched) {
                m_profileBeforeHook = m_liveProfile;
                m_profileHookState = ProfileHookState::AutoSwitched;
            }
            m_liveProfile = bound;
            m_activeProfile = bound;
            refreshProfileBox();
            return;
        }
    } else if (!found && m_profileHookState == ProfileHookState::AutoSwitched) {
        m_profileHookState = ProfileHookState::Idle;
        if (m_profileBeforeHook != m_liveProfile) {
            m_liveProfile = m_profileBeforeHook;
            m_activeProfile = m_profileBeforeHook;
            refreshProfileBox();
            return;
        }
    }

    refreshBindingBox();
}

void MainWindow::discardPendingProfileOverride()
{
    if (m_profileHookState == ProfileHookState::ManualOverride)
        m_profileHookState = ProfileHookState::Idle;
}

void MainWindow::addProfileBinding()
{
    const QString target = activeHookTargetKey();
    if (target.isEmpty())
        return;

    for (auto it = m_profileBindings.begin(); it != m_profileBindings.end(); ++it) {
        if (it.key() == m_activeProfile || !it.value().contains(target))
            continue;

        const QString other = it.key().isEmpty() ? tr("Default") : it.key();
        const auto reply = QMessageBox::question(this,
                                                 tr("Bind current game"),
                                                 tr("\"%1\" already auto-selects the profile \"%2\". Move it to this profile?")
                                                 .arg(currentGameLabel(), other));
        if (reply != QMessageBox::Yes)
            return;

        it.value().remove(target);

        if (it.value().isEmpty()) {
            m_profileBindings.erase(it);
        }

        break;
    }

    m_profileBindings[m_activeProfile].insert(target);
    markRulesChanged();
    refreshBindingBox();
}

void MainWindow::removeProfileBinding()
{
    const QString target = ui->textProcessingBindingBox->currentData().toString();
    if (target.isEmpty())
        return;

    QSet<QString> &binding = m_profileBindings[m_activeProfile];
    binding.remove(target);
    if (binding.isEmpty()) {
        m_profileBindings.remove(m_activeProfile);
    }

    markRulesChanged();
    refreshBindingBox();
}

void MainWindow::refreshProfileBox()
{
    QComboBox *box = ui->textProcessingProfileBox;
    const QSignalBlocker blocker(box);

    box->clear();
    box->addItem(tr("Default"), QString());
    for (const QString &name : std::as_const(m_ruleProfiles))
        box->addItem(name, name);

    int idx = box->findData(m_activeProfile);
    if (idx < 0) {
        idx = 0;
        m_activeProfile.clear();
    }
    box->setCurrentIndex(idx);

    const bool custom = !m_activeProfile.isEmpty();
    ui->textProcessingProfileRenameButton->setEnabled(custom);
    ui->textProcessingProfileDeleteButton->setEnabled(custom);

    refreshBindingBox();
    populateReplacementTable();
}

void MainWindow::persistProfilesMeta()
{
    QJsonObject textProcessing = Config::getValue("text_processing").toJsonObject();

    QJsonArray profiles;
    for (const QString &name : std::as_const(m_ruleProfiles))
        profiles.append(name);

    if (textProcessing["profiles"].toArray() == profiles && textProcessing["active_profile"].toString() == m_liveProfile)
        return;

    textProcessing["profiles"] = profiles;
    textProcessing["active_profile"] = m_liveProfile;
    Config::setValue("text_processing", textProcessing);
    Config::save();
}

void MainWindow::persistReplacementRules()
{
    QJsonObject textProcessing = Config::getValue("text_processing").toJsonObject();

    QJsonArray jsonArray;
    for (const ReplacementRule &rule : std::as_const(m_replacementRules)) {
        QJsonObject rowObject;
        rowObject["regex"] = rule.regex;
        rowObject["source"] = rule.source;
        rowObject["from"] = rule.from;
        rowObject["to"] = rule.to;
        if (!rule.profile.isEmpty())
            rowObject["profile"] = rule.profile;
        jsonArray.append(rowObject);
    }
    textProcessing["text_replacement_table"] = jsonArray;

    Config::setValue("text_processing", textProcessing);
    Config::save();
}

void MainWindow::addRuleProfile()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("New profile"), tr("Profile name:"), QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || name.isEmpty())
        return;

    if (name.compare(tr("Default"), Qt::CaseInsensitive) == 0 || m_ruleProfiles.contains(name)) {
        QMessageBox::warning(this, tr("New profile"), tr("A profile with this name already exists."));
        return;
    }

    m_ruleProfiles << name;
    m_activeProfile = name;
    if (m_profileHookState == ProfileHookState::AutoSwitched)
        m_profileHookState = ProfileHookState::Idle;
    refreshProfileBox();
    persistProfilesMeta();
    markRulesChanged();
}

void MainWindow::renameRuleProfile()
{
    if (m_activeProfile.isEmpty())
        return;

    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Rename profile"), tr("Profile name:"), QLineEdit::Normal, m_activeProfile, &ok).trimmed();
    if (!ok || name.isEmpty() || name == m_activeProfile)
        return;

    if (name.compare(tr("Default"), Qt::CaseInsensitive) == 0 || m_ruleProfiles.contains(name)) {
        QMessageBox::warning(this, tr("Rename profile"), tr("A profile with this name already exists."));
        return;
    }

    const QString previous = m_activeProfile;
    for (ReplacementRule &rule : m_replacementRules)
        if (rule.profile == previous)
            rule.profile = name;

    const int i = m_ruleProfiles.indexOf(previous);
    if (i >= 0) {
        m_ruleProfiles[i] = name;
    }

    if (m_profileBindings.contains(previous))
        m_profileBindings.insert(name, m_profileBindings.take(previous));

    m_activeProfile = name;

    refreshProfileBox();
    persistProfilesMeta();
    saveProfileBindings();
    markRulesChanged();
}

void MainWindow::deleteRuleProfile()
{
    if (m_activeProfile.isEmpty())
        return;

    const QString name = m_activeProfile;
    const auto reply = QMessageBox::question(this, tr("Delete profile"), tr("Delete profile \"%1\" and all its rules?").arg(name));
    if (reply != QMessageBox::Yes)
        return;

    m_replacementRules.erase( std::remove_if(m_replacementRules.begin(),
                                            m_replacementRules.end(),
                                            [&name](const ReplacementRule &rule) {
                                                return rule.profile == name;
                                            }), m_replacementRules.end());

    m_ruleProfiles.removeAll(name);
    m_profileBindings.remove(name);
    m_activeProfile.clear();

    refreshProfileBox();
    persistProfilesMeta();
    saveProfileBindings();
    markRulesChanged();
}

void MainWindow::populateReplacementTable()
{
    QTableWidget *table = ui->textProcessingTableWidget;

    // Refilling the table is not a user edit: no commit, no Apply button
    const QSignalBlocker blocker(table);
    table->setRowCount(0);

    for (const ReplacementRule &rule : std::as_const(m_replacementRules)) {
        if (rule.profile != m_activeProfile)
            continue;

        const int row = table->rowCount();
        table->insertRow(row);
        table->setItem(row, ColRegex, makeRegexFlagItem(rule.regex));
        table->setItem(row, ColSource, new QTableWidgetItem(rule.source));
        table->setItem(row, ColFrom, new QTableWidgetItem(rule.from));
        table->setItem(row, ColTo, new QTableWidgetItem(rule.to));
    }
}

void MainWindow::commitReplacementTable()
{
    QTableWidget *table = ui->textProcessingTableWidget;

    QList<ReplacementRule> kept;
    for (const ReplacementRule &rule : std::as_const(m_replacementRules))
        if (rule.profile != m_activeProfile)
            kept << rule;

    for (int i = 0; i < table->rowCount(); ++i) {
        QTableWidgetItem *regexItem = table->item(i, ColRegex);
        QTableWidgetItem *srcItem = table->item(i, ColSource);
        QTableWidgetItem *fromItem = table->item(i, ColFrom);
        QTableWidgetItem *toItem = table->item(i, ColTo);

        ReplacementRule rule;
        rule.regex = regexItem && regexItem->checkState() == Qt::Checked;
        rule.source = srcItem ? srcItem->text().trimmed() : QString();
        rule.from = fromItem ? fromItem->text() : QString();
        rule.to = toItem ? toItem->text() : QString();
        rule.profile = m_activeProfile;
        kept << rule;
    }

    m_replacementRules = kept;
}

// ===============================================================
// config load
// ===============================================================

void MainWindow::loadConfig()
{
    if (m_generalChanged)
        loadGeneralSettings(Config::getValue("general").toJsonObject());
    if (m_outputChanged)
        loadOutputSettings(Config::getValue("output").toJsonObject());
    if (m_translatorChanged)
        loadTranslatorSettings(Config::getValue("translator").toJsonObject());
    if (m_textProcessingChanged)
        loadTextProcessingSettings(Config::getValue("text_processing").toJsonObject());
    if (m_proxyChanged)
        loadProxySettings(Config::getValue("proxy").toJsonObject());
    if (m_pythonChanged)
        loadPythonSettings(Config::getValue("python").toJsonObject());
    if (m_speechChanged)
        loadSpeechSettings(Config::getValue("speech").toJsonObject());

    loadScreencastSettings();
    loadOcrSettings();
    loadHookPluginSettings();

    ui->buttonBox->button(QDialogButtonBox::Apply)->setEnabled(false);
    setPropertyChanged(false);

    if (m_tesseractSettingsDialog) {
        m_tesseractSettingsDialog->setValues(tesseractStatusText(), m_tesseract);
    }

    activateProfileForHook();
}

void MainWindow::loadGeneralSettings(const QJsonObject& general)
{
    if (widgetChanged(ui->generalBoxLanguage) && general.contains("language")) {
        m_initLanguage = general["language"].toString();
        int index = ui->generalBoxLanguage->findData(m_initLanguage);
        if (index != -1) {
            ui->generalBoxLanguage->setCurrentIndex(index);
        }
    }

    if (widgetChanged(ui->generalToggledStartup)) {
        if (!general["settings_startup"].isNull()) {
            bool hideStartup = general["settings_startup"].toBool();
            ui->generalToggledStartup->setChecked(hideStartup);

            if (!hideStartup) {
                show();
            }
        } else {
            show();
        }
    }

    if (widgetChanged(ui->generalShowTrayCloseNotification))
        ui->generalShowTrayCloseNotification->setChecked(general["show_tray_close_notification"].toBool(true));

#ifdef Q_OS_LINUX
    if (!general["hotkeys_type"].toString().isEmpty()) {
        bool isX11Config = (general["hotkeys_type"].toString() == "x11");
        if (widgetChanged(ui->generalRadioHotKey))
            ui->generalRadioHotKey->setChecked(isX11Config);
        if (widgetChanged(ui->generalRadioHotKeyPortal))
            ui->generalRadioHotKeyPortal->setChecked(!isX11Config);
    }

    if (m_initHotKeyMode != "portal") {
#endif
        if (widgetChanged(ui->generalHotkeySelectNewRegionEdit) && general.contains("hotkey_select_region"))
            ui->generalHotkeySelectNewRegionEdit->setKeySequence(QKeySequence(general["hotkey_select_region"].toString()));
        if (widgetChanged(ui->generalHotkeyInnerRegionEdit) && general.contains("hotkey_inner_region"))
            ui->generalHotkeyInnerRegionEdit->setKeySequence(QKeySequence(general["hotkey_inner_region"].toString()));
        if (widgetChanged(ui->generalHotkeyHistoryTranslationEdit) && general.contains("hotkey_history_translation"))
            ui->generalHotkeyHistoryTranslationEdit->setKeySequence(QKeySequence(general["hotkey_history_translation"].toString()));
        if (widgetChanged(ui->generalHotkeyManualTranslateEdit) && general.contains("hotkey_manual_translate"))
            ui->generalHotkeyManualTranslateEdit->setKeySequence(QKeySequence(general["hotkey_manual_translate"].toString()));
        if (widgetChanged(ui->generalHotkeySpeakTextEdit) && general.contains("hotkey_speak_text"))
            ui->generalHotkeySpeakTextEdit->setKeySequence(QKeySequence(general["hotkey_speak_text"].toString()));
        if (widgetChanged(ui->generalHotkeyStopSpeechEdit) && general.contains("hotkey_stop_speech"))
            ui->generalHotkeyStopSpeechEdit->setKeySequence(QKeySequence(general["hotkey_stop_speech"].toString()));
        if (widgetChanged(ui->generalHotkeyToggleOutputEdit) && general.contains("hotkey_toggle_output"))
            ui->generalHotkeyToggleOutputEdit->setKeySequence(QKeySequence(general["hotkey_toggle_output"].toString()));
        if (widgetChanged(ui->generalHotkeyToggleOverlayEdit) && general.contains("hotkey_toggle_overlay"))
            ui->generalHotkeyToggleOverlayEdit->setKeySequence(QKeySequence(general["hotkey_toggle_overlay"].toString()));
        if (widgetChanged(ui->generalHotkeyEditOverlayEdit) && general.contains("hotkey_edit_overlay"))
            ui->generalHotkeyEditOverlayEdit->setKeySequence(QKeySequence(general["hotkey_edit_overlay"].toString()));
        if (widgetChanged(ui->generalHotkeyToggleSpeechEdit) && general.contains("hotkey_toggle_speech"))
            ui->generalHotkeyToggleSpeechEdit->setKeySequence(QKeySequence(general["hotkey_toggle_speech"].toString()));
#ifdef Q_OS_LINUX
    }
#endif
}

void MainWindow::loadOutputSettings(const QJsonObject& output)
{
    const QScopedValueRollback loading(m_loadingOutputSettings, true);
    if (widgetChanged(ui->outputToggledOriginalScreencast))
        ui->outputToggledOriginalScreencast->setChecked(output["original_screencast_output"].toBool(true));
    if (widgetChanged(ui->outputToggledProcessedScreencast))
        ui->outputToggledProcessedScreencast->setChecked(output["processed_screencast_output"].toBool(true));
    if (widgetChanged(ui->outputGeneralBoxFramerate))
        ui->outputGeneralBoxFramerate->setCurrentIndex(output["framerate_index"].toInt(2));

    m_disableCaptureScreencast = output["disable_screencast"].toBool(false);
    m_disableCaptureOverlay = output["disable_capture_overlay"].toBool(false);

    bool isOverlayMode = ui->outputModeOverlayRadio->isChecked();
    if (widgetChanged(ui->outputModeOverlayRadio)) {
        isOverlayMode = output["mode"].toInt(0) == 1;
        m_loadingOutputMode = true;
        ui->outputModeOverlayRadio->setChecked(isOverlayMode);
        ui->outputModeScreencastRadio->setChecked(!isOverlayMode);
        m_loadingOutputMode = false;
    }
    if (widgetChanged(ui->outputToggledScreencast))
        ui->outputToggledScreencast->setChecked(isOverlayMode ? m_disableCaptureOverlay : m_disableCaptureScreencast);

    if (widgetChanged(ui->outputTextExternalWindowMode)) {
        int mode = output["text_external_window_mode"].toInt(0);
        ui->outputTextExternalWindowMode->setCurrentIndex(qBound(0, mode, 2));
    }
    if (widgetChanged(ui->outputTextInGameOverlay))
        ui->outputTextInGameOverlay->setChecked(output["text_in_game_overlay"].toBool(false));

    QJsonObject overlay = output["overlay"].toObject();
    if (widgetChanged(ui->overlayMouseControlCheck))
        ui->overlayMouseControlCheck->setChecked(overlay["mouse_control"].toBool(true));
    m_overlaySettingsDialog->loadSettings(overlay);

    m_captureController->setOverlayMode(ui->outputModeOverlayRadio->isChecked());
    pushOverlayStyleToController();
    pushOverlayUiState();

    QJsonObject processing = output["processing"].toObject();
    if (widgetChanged(ui->outputProcessedToggledBlur))
        ui->outputProcessedToggledBlur->setChecked(processing["is_blur"].toBool(false));
    if (widgetChanged(ui->outputProcessedBlurType))
        ui->outputProcessedBlurType->setCurrentIndex(processing["blur_type"].toInt(0));
    if (widgetChanged(ui->outputProcessedBlurValue))
        ui->outputProcessedBlurValue->setValue(processing["blur_value"].toInt(21));
    if (widgetChanged(ui->outputProcessedBlurSubtract))
        ui->outputProcessedBlurSubtract->setChecked(processing["is_blurSubtract"].toBool(true));
    if (widgetChanged(ui->outputProcessedBlurNormalize))
        ui->outputProcessedBlurNormalize->setChecked(processing["is_blurNormalize"].toBool(true));
    if (widgetChanged(ui->outputProcessedSimpleThresh))
        ui->outputProcessedSimpleThresh->setChecked(processing["is_simple_thresholding"].toBool(true));
    if (widgetChanged(ui->outputProcessedAdaptiveThresh))
        ui->outputProcessedAdaptiveThresh->setChecked(processing["is_adaptive_thresholding"].toBool(false));
    if (widgetChanged(ui->outputProcessedOtsu))
        ui->outputProcessedOtsu->setChecked(processing["is_otsu_binarization"].toBool(false));
    if (widgetChanged(ui->outputProcessedSimpleThresholdingType))
        ui->outputProcessedSimpleThresholdingType->setCurrentIndex(processing["simple_threshold_type"].toInt(0));
    if (widgetChanged(ui->outputProcessedThreshValue))
        ui->outputProcessedThreshValue->setValue(processing["threshold_value"].toInt(185));
    if (widgetChanged(ui->outputProcessedAdaptiveThresholdingType))
        ui->outputProcessedAdaptiveThresholdingType->setCurrentIndex(processing["adaptive_method"].toInt(0));
}

void MainWindow::loadTranslatorSettings(const QJsonObject& translator)
{
    if (widgetChanged(ui->translatorProtectionCheckBox))
        ui->translatorProtectionCheckBox->setChecked(translator["request_protection"].toBool(true));
    
    m_translationController->setProtectionEnabled(ui->translatorProtectionCheckBox->isChecked());

    QJsonObject translator_online = translator["translator_online"].toObject();
    if (!translator_online.isEmpty()) {
        QJsonObject google = translator_online["google"].toObject();
        if (widgetChanged(m_googleRow.enabled))
            m_googleRow.enabled->setChecked(google["is_google"].toBool(false));

        m_googleEndpointSourceLang = google["google_source_lang"].toString();
        m_googleEndpointTargetLang = google["google_target_lang"].toString();
        m_translationController->setGoogleEndpointSourceLang(m_googleEndpointSourceLang);
        m_translationController->setGoogleEndpointTargetLang(m_googleEndpointTargetLang);
        m_translationController->setGoogleEndpointEnabled(m_googleRow.enabled->isChecked());
    }

    if (!m_googleRow.enabled->isChecked() && widgetChanged(m_googleRow.enabled)) {
        m_outputWindow->clearResultsByTranslator("Google");
        m_overlayController->clearResultsByTranslator("Google");
    }

    m_showOnCaptcha = translator_online["show_on_captcha"].toBool(true);
    const auto legacy = translator_online["deepl"].toObject();
    m_webBrowser = translator_online["browser"].toString(legacy["browser"].toString());
    const auto previous = translator_online.contains("show_browser")
        ? translator_online.value("show_browser") : legacy.value("show_browser");
    const auto fallback = previous.isBool() ? (previous.toBool() ? BrowserMode::Visible : BrowserMode::Headless)
                                            : BrowserMode::Minimized;
    const int mode = translator_online["browser_mode"].toInt(static_cast<int>(fallback));
    m_browserMode = mode >= 0 && mode <= static_cast<int>(BrowserMode::Headless)
        ? static_cast<BrowserMode>(mode) : BrowserMode::Minimized;
    m_browserProfileDirectory = translator_online["browser_profile_directory"].toString();
    if (m_browserProfileDirectory.isEmpty() && !translator_online["temporary_browser_profile"].toBool())
        m_browserProfileDirectory = WebTranslatorSettingsDialog::appProfilePath();
    const bool browserChanged = m_translationController->configureBrowser(
        m_webBrowser, m_browserMode, m_browserProfileDirectory, m_showOnCaptcha);
    bool webChanged = false;
    bool anyWebEnabled = false;
    for (std::size_t index = 0; index < m_webTranslatorSettings.size(); ++index) {
        const auto &info = webTranslators[index];
        auto &web = m_webTranslatorSettings[index];
        const auto config = translator_online[QString::fromLatin1(info.key)].toObject();
        if (widgetChanged(web.enabled))
            web.enabled->setChecked(config["enabled"].toBool(false));
        web.source = config["source_lang"].toString(QStringLiteral("auto"));
        web.target = config["target_lang"].toString(QString::fromLatin1(info.defaultTarget));
        const bool enabled = web.enabled->isChecked();
        anyWebEnabled |= enabled;
        const bool changed = m_translationController->configureWebTranslator(index, enabled, web.source, web.target);
        webChanged |= enabled && changed;
        if (!enabled && changed) {
            const QString name = QString::fromLatin1(info.name);
            m_outputWindow->clearResultsByTranslator(name);
            m_overlayController->clearResultsByTranslator(name);
        }
    }

    QJsonObject translator_offline = translator["translator_offline"].toObject();
    if (!translator_offline.isEmpty()) {
        QJsonObject ollama_translator = translator_offline["ollama"].toObject();
        if (widgetChanged(m_ollamaRow.enabled))
            m_ollamaRow.enabled->setChecked(ollama_translator["is_ollama_translator"].toBool(false));

        QString ollamaUrl = ollama_translator["url"].toString();
        if (ollamaUrl != "") {
            m_ollamaUrl = ollamaUrl;
            m_ocrController->setOllamaUrl(m_ollamaUrl);
        }
        m_ollamaCurrentModel = ollama_translator["current_model"].toString();
        m_ollamaModels = ollama_translator["models"].toArray();
        m_ollamaTranslationPrompt = ollama_translator["translation_prompt"].toString();
        m_waitForOllamaResponse = ollama_translator["wait_for_responce"].toBool();

        m_translationController->setOllamaUrl(m_ollamaUrl);
        m_translationController->setOllamaModel(m_ollamaCurrentModel);
        m_translationController->setOllamaPrompt(m_ollamaTranslationPrompt);
        m_translationController->setOllamaEnabled(m_ollamaRow.enabled->isChecked());
    }

    if (!m_ollamaRow.enabled->isChecked() && widgetChanged(m_ollamaRow.enabled)) {
        m_outputWindow->clearResultsByTranslator("Ollama");
        m_overlayController->clearResultsByTranslator("Ollama");
    }

    updateTranslatorSummaries();

    // A translator just switched on has nothing to work with until the next text
    // shows up, so hand it what is on screen right now
    const bool googleTurnedOn = m_googleRow.enabled->isChecked()
                                && widgetChanged(m_googleRow.enabled);
    const bool ollamaTurnedOn = m_ollamaRow.enabled->isChecked()
                                && widgetChanged(m_ollamaRow.enabled);

    if (googleTurnedOn || ollamaTurnedOn || (anyWebEnabled && browserChanged) || webChanged)
        retranslateText();
}

void MainWindow::loadTextProcessingSettings(const QJsonObject& textProcessing)
{
    if (!textProcessing.isEmpty()) {

        // OCR
        if (widgetChanged(ui->textProcessingOCREngineToggled))
            ui->textProcessingOCREngineToggled->setChecked(textProcessing["is_ocr"].toBool(false));

        // Tesseract
        QJsonObject tesseract = textProcessing["tesseract"].toObject();
        if (widgetChanged(ui->textProcessingOCREngineTesseractRadio))
            ui->textProcessingOCREngineTesseractRadio->setChecked(tesseract["is_tesseract"].toBool(true));

        loadTesseractSettings(tesseract);

        // Ollama Vision
        QJsonObject ollama_vision = textProcessing["ollama_vision"].toObject();
        if (widgetChanged(ui->textProcessingOCREngineOllamaVisionRadio))
            ui->textProcessingOCREngineOllamaVisionRadio->setChecked(ollama_vision["is_vision"].toBool(false));

        m_ollamaVisionPrompt = ollama_vision["prompt"].toString();
        m_ollamaVisionMode = ollama_vision["mode"].toInt(Manual);
        m_ollamaVisionAutoInterval = ollama_vision["delay"].toInt(10);

        // HOOK
        QJsonObject hook = textProcessing["hook"].toObject();
        if (widgetChanged(ui->textProcessingHookCheckBox))
            ui->textProcessingHookCheckBox->setChecked(hook["is_hook"].toBool(false));

        m_hookMode = static_cast<HookSettingsDialog::HookMode>(hook["hook_mode"].toInt());
        m_currentGameAppPlugin = hook["current_game_app_plugin"].toString();
        m_currentEnginePlugin = hook["current_engine_plugin"].toString();
        m_gameProcesses = hook["game_processes"].toObject();
        m_currentEngineProcess = hook["current_engine_process"].toString();

        // Clipboard
        if (widgetChanged(ui->textProcessingClipboardCheckBox)) {
            bool isClipboard = textProcessing["is_clipboard"].toBool(false);
            ui->textProcessingClipboardCheckBox->blockSignals(true);
            ui->textProcessingClipboardCheckBox->setChecked(isClipboard);
            ui->textProcessingClipboardCheckBox->blockSignals(false);

            if (m_clipboardController) {
                if (isClipboard) {
                    m_clipboardController->start();
                } else {
                    m_clipboardController->stop();
                    m_outputWindow->clearResultsBySource(QStringLiteral("Clipboard"));
                    m_overlayController->clearResultsBySource(QStringLiteral("Clipboard"));
                }
            }
        }

        // Text Replacement

        // Per-profile bindings
        m_profileBindings.clear();
        const QJsonObject bindings = textProcessing["profile_bindings"].toObject();
        for (auto it = bindings.constBegin(); it != bindings.constEnd(); ++it) {
            QSet<QString> set;
            for (const QJsonValue &value : it.value().toArray())
                set.insert(value.toString());
            m_profileBindings.insert(it.key(), set);
        }

        // Named rule profiles
        m_ruleProfiles.clear();
        for (const QJsonValue &value : textProcessing["profiles"].toArray())
            m_ruleProfiles << value.toString();
        m_activeProfile = textProcessing["active_profile"].toString();
        m_liveProfile = m_activeProfile; // committed == shown until the user edits

        // Target languages
        m_offeredPresetLangs.clear();
        for (const QJsonValue &value : textProcessing["offered_preset_langs"].toArray())
            m_offeredPresetLangs.insert(value.toString());

        const QJsonArray jsonArray = textProcessing["text_replacement_table"].toArray();
        if (widgetChanged(ui->textProcessingTableWidget) && textProcessing.contains("text_replacement_table")) {
            m_replacementRules.clear();
            for (const QJsonValue &value : jsonArray) {
                const QJsonObject rowObject = value.toObject();
                ReplacementRule rule;
                rule.regex = rowObject["regex"].toBool();
                rule.source = rowObject["source"].toString();
                rule.from = rowObject["from"].toString();
                rule.to = rowObject["to"].toString();
                rule.profile = rowObject["profile"].toString();  // absent = default profile
                m_replacementRules << rule;
            }

            refreshProfileBox();
        }
    }
}

void MainWindow::loadProxySettings(const QJsonObject& proxy)
{
    if (widgetChanged(ui->proxyEnabledCheckBox))
        ui->proxyEnabledCheckBox->setChecked(proxy["is_proxy"].toBool());
    if (widgetChanged(ui->proxyAddressEdit))
        ui->proxyAddressEdit->setText(proxy["ip"].toString());
    if (widgetChanged(ui->proxyPortEdit))
        ui->proxyPortEdit->setText(proxy["port"].toString());
    if (widgetChanged(ui->proxyUserEdit))
        ui->proxyUserEdit->setText(proxy["user"].toString());
    if (widgetChanged(ui->proxyPasswordEdit))
        ui->proxyPasswordEdit->setText(proxy["password"].toString());

    const QString type = proxy["type"].toString(QStringLiteral("http"));
    if (widgetChanged(ui->proxyTypeHttp))
        ui->proxyTypeHttp->setChecked(type == "http");
    if (widgetChanged(ui->proxyTypeSocks))
        ui->proxyTypeSocks->setChecked(type == "socks");

    if (ui->proxyEnabledCheckBox->isChecked() && widgetChanged(ui->proxyEnabledCheckBox))
    {
        QString ip = ui->proxyAddressEdit->text();
        QString port = ui->proxyPortEdit->text();
        QString user = ui->proxyUserEdit->text();
        QString password = ui->proxyPasswordEdit->text();

        QNetworkProxy proxy;
        proxy.setType(m_proxyType);
        proxy.setHostName(ip);
        proxy.setPort(port.toInt());

        if(!user.isEmpty()) {
            proxy.setUser(user);
            proxy.setPassword(password);
        }

        QNetworkProxy::setApplicationProxy(proxy);
    } else {
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    }
}

void MainWindow::loadPythonSettings(const QJsonObject& python)
{
    if (widgetChanged(ui->pythonInterpreterEdit))
        ui->pythonInterpreterEdit->setText(python["interpreter"].toString());

    m_pythonController->setPreferredInterpreter(ui->pythonInterpreterEdit->text());
    if (ui->settingsPages->currentWidget() == ui->pythonPage)
        m_pythonController->ensureDetected();
}

void MainWindow::loadSpeechSettings(const QJsonObject& speech)
{
    const QString spokenBefore = m_tts ? m_tts->voice() : QString();
    for (TtsEngine *engine : m_ttsEngines)
        engine->loadSettings(speech.value(engine->id()).toObject());

    TtsEngine *chosen = ttsEngine(speech.value("engine").toString());
    setTtsEngine(chosen ? chosen : m_ttsEngines.first());

    if (m_tts->voice() != spokenBefore)
        ui->speechTestEdit->setText(m_tts->sampleText());

    auto restore = [](QComboBox *box, const QVariant &value) {
        const int index = box->findData(value);
        box->setCurrentIndex(index >= 0 ? index : 0);
    };

    if (widgetChanged(ui->speechTextCombo))
        restore(ui->speechTextCombo, speech.value("original").toBool(false));

    if (widgetChanged(ui->speechSourceCombo))
        restore(ui->speechSourceCombo, speech.value("source").toString());

    if (widgetChanged(ui->speechTranslatorCombo)) {
        const QString translator = speech.value("translator").toString();
        restore(ui->speechTranslatorCombo, translator == "DeepL" ? QStringLiteral("DeepL Web") : translator);
    }

    if (widgetChanged(ui->speechModeCombo))
        restore(ui->speechModeCombo, speech.value("manual").toBool(false));

    if (widgetChanged(ui->speechOnNewTranslationCombo))
        restore(ui->speechOnNewTranslationCombo, speech.value("interrupt").toBool(true));

    m_speechSpokenOriginals.clear();

    refreshSpeechSpeed();
    refreshSpeechVoices(VoiceToShow::Applied);
    refreshSpeechPage();

    if (widgetChanged(ui->speechEnabled))
        ui->speechEnabled->setChecked(speech["is_speech"].toBool());

    if (widgetChanged(ui->speechToggleSoundCheckBox))
        ui->speechToggleSoundCheckBox->setChecked(speech.value("toggle_sound").toBool(true));

    if (widgetChanged(ui->speechOfferPresetsCheckBox))
        ui->speechOfferPresetsCheckBox->setChecked(speech.value("offer_tts_presets").toBool(true));

    if (widgetChanged(ui->speechDeviceCombo))
        selectSpeechDevice(speech.value("device_name").toString());

    m_audioPlayer->setDeviceName(ui->speechDeviceCombo->currentData().toString());

    if (widgetChanged(ui->speechVolumeSlider))
        ui->speechVolumeSlider->setValue(speech.value("volume").toInt(100));

    ui->speechVolumeValueLabel->setText(QStringLiteral("%1 %").arg(ui->speechVolumeSlider->value()));
    m_audioPlayer->setVolume(ui->speechVolumeSlider->value());

    m_speechOn = ui->speechEnabled->isChecked();

    if (m_outputWindow)
        m_outputWindow->setSpeechEnabled(m_speechOn);

    if (!m_speechOn) {
        stopSpeech();
        return;
    }

    const bool current = m_speaking == m_tts
    && (m_tts->state() == TtsEngine::State::Ready
    || m_tts->state() == TtsEngine::State::Starting);

    if (!current)
        startSpeech();

    QTimer::singleShot(0, this, &MainWindow::maybeSuggestLanguagePreset);
}

void MainWindow::loadScreencastSettings()
{
    QJsonObject screencast = Config::getValue("screencast").toJsonObject();
    if (!screencast.empty()) {
        m_isCaptureDesktop = screencast["is_capture_desktop"].toBool();

        if (m_isCaptureDesktop) {
            m_currentDisplay = (screencast["display_index"].toInt());
        } else {
#ifdef Q_OS_LINUX
            m_currentWindow = (screencast["window_id"].toInt());
#elif defined(Q_OS_WIN)
            uintptr_t hwndValue = static_cast<uintptr_t>(screencast["window_id"].toVariant().toULongLong());
            m_currentWindow = reinterpret_cast<HWND>(hwndValue);
#endif
        }
#ifdef Q_OS_LINUX
    }

    QJsonObject screencast_portal = Config::getValue("screencast_portal").toJsonObject();
    if (!screencast_portal.empty()) {
        QString keyStr = screencast_portal["restore_token"].toString().trimmed();
        Config::setValue("screencast_portal", screencast_portal);

        m_currentRestoreToken = keyStr;
#endif
    }

    if (m_captureController) {
        m_captureController->setCaptureDesktop(m_isCaptureDesktop);
        if (m_isCaptureDesktop) {
            m_captureController->setDisplayIndex(m_currentDisplay);
        } else {
            m_captureController->setCurrentWindow(m_currentWindow);
        }
    }
}

// ===============================================================
// ocr and hook load
// ===============================================================

void MainWindow::loadOcrSettings()
{
    bool toggledChanged = widgetChanged(ui->textProcessingOCREngineToggled);
    bool isEnabled = ui->textProcessingOCREngineToggled->isChecked();

    if (!isEnabled && toggledChanged) {
        m_ocrController->setEnabled(false);
        return;
    }

    if (isEnabled && toggledChanged) {
        ui->textProcessingOCREngineTesseractRadio->setProperty("changed", true);
        ui->textProcessingOCREngineOllamaVisionRadio->setProperty("changed", true);
    }

    bool tesseractChanged = widgetChanged(ui->textProcessingOCREngineTesseractRadio);
    bool ollamaChanged = widgetChanged(ui->textProcessingOCREngineOllamaVisionRadio);

    if (!tesseractChanged && !ollamaChanged) return;

    m_ocrEngine = ui->textProcessingOCREngineTesseractRadio->isChecked()
                      ? OcrEngine::Tesseract
                      : OcrEngine::OllamaVision;

    m_ocrController->setEngine(m_ocrEngine == OcrEngine::Tesseract
                                   ? OcrController::Tesseract
                                   : OcrController::OllamaVision);
    m_ocrController->setEnabled(isEnabled);

    applyTesseractToController();

    m_ocrController->setOllamaVisionPrompt(m_ollamaVisionPrompt);
    m_ocrController->setOllamaVisionMode(m_ollamaVisionMode);
    m_ocrController->setOllamaVisionAutoInterval(m_ollamaVisionAutoInterval);
    m_ocrController->setOllamaWaitForResponse(m_waitForOllamaResponse);

    m_ocrController->applyConfiguration();

    // Refresh language list from Tesseract (only meaningful for Tesseract path).
    if (m_ocrEngine == OcrEngine::Tesseract && tesseractChanged) {
        m_tesseract.languages = m_ocrController->availableTesseractLanguages();
    }
}

void MainWindow::loadHookPluginSettings()
{
    if (!m_hookController->isPluginLoaded() || !widgetChanged(ui->textProcessingHookCheckBox)) {
        return;
    }

    syncHookControllerTargets();

    m_hookController->apply(ui->textProcessingHookCheckBox->isChecked(),
                            ui->textProcessingHookCheckBox->isEnabled());
}

void MainWindow::syncHookControllerTargets()
{
    m_hookController->setMode(m_hookMode);
    m_hookController->setCurrentGameAppPlugin(m_currentGameAppPlugin);
    m_hookController->setCurrentEnginePlugin(m_currentEnginePlugin);
    m_hookController->setCurrentEngineProcess(m_currentEngineProcess);
    m_hookController->setGameProcess(m_gameProcesses.value(m_currentGameAppPlugin).toString());
    m_outputWindow->setHookTarget(currentHookTargetKey());
    activateProfileForHook();

    syncPluginConfigs();
}

// ===============================================================
// overlay mode
// ===============================================================

void MainWindow::onOverlayInstallClicked()
{
#ifdef Q_OS_WIN
    const bool confirm = true;
    const QString confirmText = tr("This registers the Vulkan implicit layer for every Vulkan "
                                   "process on the system (Global mode). It stays idle except "
                                   "for games you actually add. Continue?");
#else
    const bool confirm = !m_overlayController->isVulkanLayerRegistered();
    const QString confirmText = tr("This installs a Vulkan layer and a launcher script for Vulkan and OpenGL games. Continue?");
#endif
    if (confirm && QMessageBox::question(this, tr("Install overlay support"), confirmText,
                                         QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) != QMessageBox::Yes) {
        return;
    }

    installOverlaySupport();
}

void MainWindow::installOverlaySupport()
{
    bool ok = false;
    const QString status = m_overlayController->installVulkanSupport(&ok);
    ui->overlayUninstallButton->setEnabled(m_overlayController->isVulkanLayerRegistered());

    if (!ok) {
        QMessageBox::warning(this, tr("Overlay setup"), status);
        return;
    }

#ifdef Q_OS_WIN
    QMessageBox box(QMessageBox::Information, tr("Overlay setup"), status, QMessageBox::Close, this);
    box.setInformativeText(
        tr("<ol>"
           "<li>Enable Overlay capture (with \"Disable capture\" unchecked), "
           "or check \"In-game overlay\", in Output settings.</li>"
           "<li>Click \"Add game...\" and pick the running process.</li>"
           "</ol>"
           "<p>This loads the overlay into every Vulkan process on "
           "the system, but only draws anything for games you've actually "
           "added.</p>"));
    box.exec();
#else
    showOverlayLaunchHelp(status);
#endif
}

void MainWindow::onOverlayUninstallClicked()
{
#ifdef Q_OS_WIN
    const QString question = tr("This unregisters the Vulkan implicit layer. "
                                "Games will no longer pick it up until it's "
                                "installed again. Continue?");
#else
    const QString question = tr("This removes the Vulkan layer and the launcher script. "
                                "Games will no longer get the overlay until it's "
                                "installed again. Continue?");
#endif
    if (QMessageBox::question(this,
                              tr("Uninstall overlay support"),
                              question,
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) != QMessageBox::Yes) {
        return;
    }

    const QString status = m_overlayController->uninstallVulkanSupport();
    ui->overlayUninstallButton->setEnabled(m_overlayController->isVulkanLayerRegistered());
    QMessageBox::information(this, tr("Overlay setup"), status);
}

#ifdef Q_OS_WIN
void MainWindow::onOverlayGameAddRequested(const QString &exe)
{
    if (confirmOverlayManagementAllowed(tr("Add Game")))
        m_overlayController->addGame(exe);
}

void MainWindow::onOverlayGameSwitchRequested(const QString &exe)
{
    if (confirmOverlayManagementAllowed(tr("Switch Game")))
        m_overlayController->switchToGame(exe);
}

bool MainWindow::confirmOverlayManagementAllowed(const QString &title)
{
    if (overlayGameManagementNeeded()) return true;
    QMessageBox::information(this, title,
                             tr("Enable Overlay capture (with \"Disable capture\" unchecked), "
                                "or check \"In-game overlay\", in Output settings first."));
    return false;
}
#endif

void MainWindow::maybeSuggestVulkanSupportSetup()
{
    const bool promptDisabled = Config::getValue("output").toJsonObject().value("skip_vulkan_layer_prompt").toBool(false);
    if (m_vulkanSetupSuggestedThisRun || promptDisabled || m_overlayController->isVulkanLayerRegistered())
        return;

    m_vulkanSetupSuggestedThisRun = true;
    suggestVulkanSupportSetup();
}

void MainWindow::suggestVulkanSupportSetup()
{
#ifdef Q_OS_WIN
    const QString title = tr("Set Up Vulkan Overlay");
    const QString question = tr("Vulkan overlay support isn't set up yet. This registers the "
                                "Vulkan implicit layer for every Vulkan process on the "
                                "system. It stays idle except for games you actually add. "
                                "Continue?\n\n"
                                "You can also set it up later: Output settings > In-game overlay > "
                                "Vulkan/OpenGL launcher > Install.");
#else
    const QString title = tr("Set Up In-Game Overlay");
    const QString question = tr("In-game overlay support isn't set up yet. This installs a Vulkan "
                                "layer and a launcher script for Vulkan and OpenGL games. "
                                "Continue?\n\n"
                                "You can also set it up later: Output settings > In-game overlay > "
                                "Vulkan/OpenGL launcher > Install.");
#endif
    QMessageBox prompt(QMessageBox::Question,
                       title,
                       question,
                       QMessageBox::Yes | QMessageBox::No, this);
    prompt.setDefaultButton(QMessageBox::Yes);
    prompt.setWindowFlag(Qt::WindowStaysOnTopHint, true);
    auto *dontAskAgain = new QCheckBox(tr("Don't show this again"), &prompt);
    prompt.setCheckBox(dontAskAgain);

    if (prompt.exec() != QMessageBox::Yes) {
        if (dontAskAgain->isChecked()) {
            QJsonObject output = Config::getValue("output").toJsonObject();
            output["skip_vulkan_layer_prompt"] = true;
            Config::setValue("output", output);
            Config::save();
        }
        return;
    }

    bool ok = false;
    const QString status = m_overlayController->installVulkanSupport(&ok);
    if (!ok) {
        QMessageBox::warning(this, title, status);
        return;
    }
    ui->overlayUninstallButton->setEnabled(m_overlayController->isVulkanLayerRegistered());

#ifdef Q_OS_WIN
    QMessageBox::information(this,
                             title,
                             tr("Vulkan overlay support is now set up. Restart any Vulkan "
                                "game that's already running for the layer to take effect - "
                                "one launched from now on will be picked up automatically."));
#else
    showOverlayLaunchHelp(status);
#endif
}

void MainWindow::showOverlayLaunchHelp(const QString &intro)
{
    const QString launcher = m_overlayController->launcherPath();

    QDialog dialog(this);
    dialog.setWindowTitle(tr("How to launch a game with the overlay"));
    dialog.setWindowFlag(Qt::WindowStaysOnTopHint, true);
    dialog.setMinimumWidth(480);

    auto *layout = new QVBoxLayout(&dialog);

    if (!launcher.isEmpty()) {
        auto *introLabel = new QLabel(intro, &dialog);
        introLabel->setWordWrap(true);
        layout->addWidget(introLabel);
    }

    bool installRequested = false;
    QPushButton *installButton = nullptr;
    if (launcher.isEmpty()) {
        const QString text = m_overlayController->isVulkanLayerRegistered()
            ? tr("The launcher script couldn't be created because the overlay "
                 "launcher plugin isn't deployed. The Vulkan layer is registered, "
                 "but it only activates for games started with AT_OVERLAY_ENABLE=1.")
            : tr("Overlay support isn't installed yet. Install it to get the launch command.");
        auto *missingLabel = new QLabel(text, &dialog);
        missingLabel->setWordWrap(true);
        layout->addWidget(missingLabel);

        if (!m_overlayController->isVulkanLayerRegistered()) {
            installButton = new QPushButton(tr("Install"), &dialog);
            connect(installButton, &QPushButton::clicked, &dialog, [&dialog, &installRequested] {
                installRequested = true;
                dialog.accept();
            });
        }
    } else {
        auto addExample = [&](const QString &labelText, const QString &command) {
            layout->addWidget(new QLabel(labelText, &dialog));
            auto *edit = new QLineEdit(command, &dialog);
            edit->setReadOnly(true);
            auto *row = new QHBoxLayout();
            row->addWidget(edit);
            auto *copyButton = new QPushButton(tr("Copy"), &dialog);
            connect(copyButton, &QPushButton::clicked, &dialog, [edit] {
                QGuiApplication::clipboard()->setText(edit->text());
            });
            row->addWidget(copyButton);
            layout->addLayout(row);
        };

        addExample(tr("Steam (Launch Options):"), QStringLiteral("%1 %command%").arg(launcher));
        addExample(tr("Another launcher/shortcut (replace with the game's own path):"), QStringLiteral("%1 /path/to/game").arg(launcher));
    }

    auto *buttonBox = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);

    auto *bottomRow = new QHBoxLayout;
    if (installButton)
        bottomRow->addWidget(installButton);
    bottomRow->addStretch();
    bottomRow->addWidget(buttonBox);
    layout->addLayout(bottomRow);

    constexpr int kDialogWidth = 600;
    dialog.resize(kDialogWidth, qMax(dialog.sizeHint().height(), layout->totalHeightForWidth(kDialogWidth)));

    dialog.exec();

    if (installRequested)
        installOverlaySupport();
}

void MainWindow::updateOverlayModeAvailability()
{
    if (!m_overlayPluginAvailable && ui->outputModeOverlayRadio->isChecked()) {
        ui->outputModeScreencastRadio->setChecked(true);
    }
    if (!m_overlayPluginAvailable && ui->outputTextInGameOverlay->isChecked()) {
        ui->outputTextInGameOverlay->setChecked(false);
    }
    ui->outputModeLabel->setVisible(m_overlayPluginAvailable);
    ui->outputModeScreencastRadio->setVisible(m_overlayPluginAvailable);
    ui->outputModeOverlayRadio->setVisible(m_overlayPluginAvailable);
    if (m_overlayPluginAvailable) {
        ui->outputGeneralSelect->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        if (ui->outputModeLayout->indexOf(ui->outputModeSpacer) == -1)
            ui->outputModeLayout->addItem(ui->outputModeSpacer);
    } else {
        ui->outputGeneralSelect->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        ui->outputModeLayout->removeItem(ui->outputModeSpacer);
    }
    ui->outputTextInGameOverlay->setVisible(m_overlayPluginAvailable);
    ui->outputChooseGameForText->setVisible(m_overlayPluginAvailable);
    ui->tabWidget_2->setTabVisible(ui->tabWidget_2->indexOf(ui->tabOverlayStyle), m_overlayPluginAvailable);
}

// ===============================================================
// hook state
// ===============================================================

QString MainWindow::currentHookTargetKey() const
{
    QString plugin, process;
    if (m_hookMode == HookSettingsDialog::HookMode::EngineMode) {
        plugin = m_currentEnginePlugin;
        process = m_currentEngineProcess;
    } else {
        plugin = m_currentGameAppPlugin;
        process = m_gameProcesses.value(plugin).toString();
        if (process.isEmpty()) {
            for (const auto &p : m_registry) {
                if (p.name == plugin) {
                    process = p.targetExecutables.value(0);
                    break;
                }
            }
        }
    }
    if (plugin.isEmpty() && process.isEmpty())
        return QString();
    return plugin + QStringLiteral("|") + process;
}

void MainWindow::clearHookState()
{
    m_hookBurstTimer->stop();
    m_hookBurstBuffer.clear();
    m_currentHookTexts.clear();
    m_outputWindow->clearResultsBySource(QStringLiteral("Hook"));
    m_overlayController->clearResultsBySource(QStringLiteral("Hook"));
}

void MainWindow::syncPluginConfigs()
{
    const QString target = currentHookTargetKey();
    const QString plugin = target.section(QLatin1Char('|'), 0, 0);
    if (plugin.isEmpty())
        return;

    // Only per-character plugins do anything with the flush interval
    const auto it = std::find_if(m_registry.cbegin(), m_registry.cend(),
                                 [&](const PluginManager::PluginInfo &i) { return i.name == plugin; });
    if (it == m_registry.cend() || (it->textMode != QLatin1String("per_char") && it->settings.isEmpty()))
        return;

    m_hookController->setPluginConfig(plugin, buildPluginConfigJson(storedFlushMs(target), target));
}

QString MainWindow::buildPluginConfigJson(int flushMs, const QString &targetKey) const
{
    QJsonObject root;
    root[QStringLiteral("flush_interval_ms")] = flushMs;

    const QJsonObject settings = storedPluginSettings(targetKey);
    if (!settings.isEmpty())
        root[QStringLiteral("settings")] = settings;
    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

void MainWindow::pushCurrentPluginConfig()
{
    const QString plugin = m_hookController->currentRunningPlugin();
    if (plugin.isEmpty())
        return;
    const QString target = currentHookTargetKey();
    m_hookController->setPluginConfig(plugin, buildPluginConfigJson(storedFlushMs(target), target));
}

// ===============================================================
// speed settings [hook]
// ===============================================================

void MainWindow::openSpeedSettings()
{
    const QString pluginName = m_hookController->currentRunningPlugin();
    if (pluginName.isEmpty()) return;

    auto it = std::find_if(m_registry.cbegin(), m_registry.cend(),
                           [&](const PluginManager::PluginInfo &i) { return i.name == pluginName; });
    if (it == m_registry.cend()) return;

    const QString target = currentHookTargetKey();
    if (target.isEmpty()) return;

    const int chosen = m_outputWindow->promptSpeed(storedFlushMs(target));
    if (chosen < 0) return; // cancelled

    applyFlushMs(chosen);
}

void MainWindow::applyFlushMs(int flushMs)
{
    const QString pluginName = m_hookController->currentRunningPlugin();
    const QString target = currentHookTargetKey();
    if (pluginName.isEmpty() || target.isEmpty()) return;

    QJsonObject all = Config::getValue("plugin_flush_ms").toJsonObject();
    all[target] = flushMs;
    Config::setValue("plugin_flush_ms", all);
    Config::save();

    m_hookController->setPluginConfig(pluginName, buildPluginConfigJson(flushMs, target));
    pushOverlayUiState();
}

void MainWindow::updateSpeedButtonAvailability()
{
    const QString pluginName = m_hookController->currentRunningPlugin();
    bool eligible = false;
    if (!pluginName.isEmpty()) {
        auto it = std::find_if(m_registry.cbegin(), m_registry.cend(),
                               [&](const PluginManager::PluginInfo &i) { return i.name == pluginName; });
        eligible = it != m_registry.cend() && it->textMode == QLatin1String("per_char");
    }
    m_outputWindow->setSpeedAvailable(eligible);
}

const PluginManager::PluginInfo *MainWindow::findPlugin(const QString &name) const
{
    const auto it = std::find_if(m_registry.cbegin(), m_registry.cend(),
                                 [&](const PluginManager::PluginInfo &i) { return i.name == name; });
    return it == m_registry.cend() ? nullptr : &*it;
}

QJsonObject MainWindow::storedPluginSettings(const QString &targetKey) const
{
    return Config::getValue("plugin_settings").toJsonObject().value(targetKey).toObject();
}

void MainWindow::updatePluginSettingsAvailability()
{
    const PluginManager::PluginInfo *info = findPlugin(m_hookController->currentRunningPlugin());
    m_outputWindow->setPluginSettingsAvailable(info && !info->settings.isEmpty());

    bool hooks = false;
    if (info) {
        for (const QJsonValue &value : info->settings)
            hooks = hooks || value.toObject().value(QStringLiteral("source_map")).isObject();
    }
    m_outputWindow->setPluginHooksAvailable(hooks);
}

void MainWindow::addPluginHooks(const QStringList &sources)
{
    QString listKey, groups;
    const QStringList entries = pluginHookEntries(sources, &listKey, &groups);
    if (listKey.isEmpty())
        return;

    if (entries.isEmpty()) {
        QMessageBox box(QMessageBox::Information, tr("Add to plugin hooks"),
            tr("Only blocks of these groups can be added: %1. Blocks of other groups come from the "
               "plugin's built-in hooks, which are already installed.").arg(groups),
            QMessageBox::Ok, this);
        box.setWindowFlag(Qt::WindowStaysOnTopHint);
        box.exec();
        return;
    }

    openPluginSettings();
    if (auto *dialog = findChild<PluginSettingsDialog *>())
        dialog->addListEntries(listKey, entries);
}

QStringList MainWindow::pluginHookEntries(const QStringList &sources, QString *listKey, QString *groups) const
{
    const PluginManager::PluginInfo *info = findPlugin(m_hookController->currentRunningPlugin());
    if (!info)
        return {};

    QJsonObject sourceMap;
    for (const QJsonValue &value : info->settings) {
        const QJsonObject entry = value.toObject();
        if (entry.value(QStringLiteral("source_map")).isObject()) {
            *listKey = entry.value(QStringLiteral("key")).toString();
            sourceMap = entry.value(QStringLiteral("source_map")).toObject();
            break;
        }
    }
    if (listKey->isEmpty())
        return {};
    *groups = sourceMap.keys().join(QStringLiteral(", "));

    QStringList entries;
    for (const QString &source : sources) {
        QString name = HookTextModel::displayLabel(source);
        if (name.startsWith(QStringLiteral("Hook:")))
            name.remove(0, 5);

        name = name.section(QStringLiteral(" <- "), 0, 0);

        const int slash = name.indexOf(QLatin1Char('/'));
        const QString owner = slash > 0 ? sourceMap.value(name.left(slash)).toString() : QString();
        const QString method = name.mid(slash + 1).section(QLatin1Char(' '), 0, 0);
        if (owner.isEmpty() || method.isEmpty())
            continue;

        const QString hook = owner + QLatin1Char('.') + method;
        if (!entries.contains(hook))
            entries << hook;
    }
    return entries;
}

// ===============================================================
//              The settings of the plugin, in the game
// ===============================================================

namespace {

QString localizedText(const QJsonValue &value, const QString &fallback = QString())
{
    if (value.isString())
        return value.toString();

    if (!value.isObject())
        return fallback;

    const QJsonObject texts = value.toObject();
    const QString language = Config::getValue("general").toJsonObject().value(QStringLiteral("language")).toString();
    for (const QString &key : { language, language.section(QLatin1Char('_'), 0, 0), QStringLiteral("en") }) {
        if (!key.isEmpty() && texts.contains(key))
            return texts.value(key).toString();
    }
    return texts.isEmpty() ? fallback : texts.begin().value().toString();
}

// A setting's value as the text the game is sent: '0' / '1', or the lines
QString settingText(const QString &type, const QJsonValue &value)
{
    if (type == QLatin1String("bool"))
        return value.toBool(false) ? QStringLiteral("1") : QStringLiteral("0");

    QStringList lines;
    for (const QJsonValue &item : value.toArray()) {
        lines << item.toString();
    }
    return lines.join(QLatin1Char('\n'));
}

QString cleaned(QString text)
{
    text.remove(QChar(AT_OVERLAY_HISTORY_SEPARATOR));
    text.remove(QChar(AT_OVERLAY_HOOK_FIELD_SEPARATOR));
    return text;
}

} // namespace

void MainWindow::openOverlayPluginSettings(const QString &addKey, const QStringList &add)
{
    const QString pluginName = m_hookController->currentRunningPlugin();
    const PluginManager::PluginInfo *info = findPlugin(pluginName);
    const QString target = currentHookTargetKey();
    if (!info || info->settings.isEmpty() || target.isEmpty())
        return;

    const QJsonObject stored = storedPluginSettings(target);
    const QString title = tr("%1 settings").arg(info->targetTitle.isEmpty() ? info->name : info->targetTitle);

    QByteArray records = cleaned(title).toUtf8();
    for (const QJsonValue &value : info->settings) {
        const QJsonObject entry = value.toObject();
        const QString key = entry.value(QStringLiteral("key")).toString();
        const QString type = entry.value(QStringLiteral("type")).toString();
        if (key.isEmpty() || (type != QLatin1String("bool") && type != QLatin1String("list")))
            continue;

        const QJsonValue defaultValue = entry.value(QStringLiteral("default"));
        QString current = settingText(type, stored.contains(key) ? stored.value(key) : defaultValue);
        if (key == addKey) {
            QStringList lines = current.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            for (const QString &item : add) {
                if (!lines.contains(item))
                    lines << item;
            }
            current = lines.join(QLatin1Char('\n'));
        }

        QByteArray record;
        const QByteArray sep(1, AT_OVERLAY_HOOK_FIELD_SEPARATOR);
        record += key.toUtf8() + sep + type.toUtf8() + sep
                + cleaned(localizedText(entry.value(QStringLiteral("label")), key)).toUtf8() + sep
                + cleaned(localizedText(entry.value(QStringLiteral("hint")))).toUtf8() + sep
                + cleaned(localizedText(entry.value(QStringLiteral("example")))).toUtf8() + sep
                + cleaned(current).toUtf8() + sep
                + cleaned(settingText(type, defaultValue)).toUtf8();

        records.append(AT_OVERLAY_HISTORY_SEPARATOR);
        records.append(record);
    }
    m_overlayController->showPluginSettings(AT_OVERLAY_PLUGIN_OPEN, records);
}

void MainWindow::applyOverlayPluginSettings(const QByteArray &text)
{
    const QString pluginName = m_hookController->currentRunningPlugin();
    const PluginManager::PluginInfo *info = findPlugin(pluginName);
    const QString target = currentHookTargetKey();
    if (!info || target.isEmpty())
        return;

    QHash<QString, QString> types;
    for (const QJsonValue &value : info->settings) {
        const QJsonObject entry = value.toObject();
        types.insert(entry.value(QStringLiteral("key")).toString(), entry.value(QStringLiteral("type")).toString());
    }

    QJsonObject values;
    for (const QByteArray &record : text.split(AT_OVERLAY_HISTORY_SEPARATOR)) {
        const int sep = record.indexOf(AT_OVERLAY_HOOK_FIELD_SEPARATOR);
        if (sep <= 0)
            continue;

        const QString key = QString::fromUtf8(record.left(sep));
        const QString value = QString::fromUtf8(record.mid(sep + 1));
        const QString type = types.value(key);
        if (type == QLatin1String("bool")) {
            values[key] = value == QLatin1String("1");
        } else if (type == QLatin1String("list")) {
            QJsonArray lines;
            for (const QString &line : value.split(QLatin1Char('\n'))) {
                if (!line.trimmed().isEmpty())
                    lines.append(line.trimmed());
            }
            values[key] = lines;
        }
    }

    QJsonObject all = Config::getValue("plugin_settings").toJsonObject();
    all[target] = values;
    Config::setValue("plugin_settings", all);
    Config::save();

    m_hookController->setPluginConfig(pluginName, buildPluginConfigJson(storedFlushMs(target), target));
    m_hookController->manualInject();
    m_overlayController->showPluginSettings(AT_OVERLAY_PLUGIN_CLOSE, QByteArray());
}

void MainWindow::overlayAddPluginHooks(const QStringList &sources)
{
    QString listKey, groups;
    const QStringList entries = pluginHookEntries(sources, &listKey, &groups);
    if (listKey.isEmpty())
        return;

    if (entries.isEmpty()) {
        Log(Logger::Level::Info, tr("[Overlay] Only blocks of these groups can be added: %1. Blocks of "
                                          "other groups come from the plugin's built-in hooks, which are "
                                          "already installed.").arg(groups));
        return;
    }
    openOverlayPluginSettings(listKey, entries);
}

void MainWindow::onOverlayTextEvent(int kind, const QByteArray &text)
{
    if (kind == AT_OVERLAY_TEXT_PLUGIN_APPLY) {
        applyOverlayPluginSettings(text);
    } else if (kind == AT_OVERLAY_TEXT_FONT_PATH) {
        // The font the overlay's browse dialog chose: apply it the way AT_OVERLAY_CMD_SET_FONT
        // from onOverlayCommand is applied, so that the font of the overlay, its combobox and the
        // combobox of the app stay in sync
        const QString path = QString::fromUtf8(text);
        if (m_overlayController->applyAppearanceCommand(AT_OVERLAY_CMD_SET_FONT, 0, 0, 0, 0, path)) {
            {
                const QScopedValueRollback applying(m_applyingOverlaySettings, true);
                m_overlaySettingsDialog->setAppearance(m_overlayController->appearance());
            }
            m_overlayController->saveAppearance(AT_OVERLAY_CMD_SET_FONT);
            pushOverlayUiState();
        }
    }
}

void MainWindow::openPluginSettings()
{
    if (auto *open = findChild<PluginSettingsDialog *>()) {
        open->raise();
        open->activateWindow();
        return;
    }

    const QString pluginName = m_hookController->currentRunningPlugin();
    const PluginManager::PluginInfo *info = findPlugin(pluginName);
    const QString target = currentHookTargetKey();
    if (!info || info->settings.isEmpty() || target.isEmpty())
        return;

    const QString title = tr("%1 settings").arg(info->targetTitle.isEmpty() ? info->name : info->targetTitle);
    auto *dialog = new PluginSettingsDialog(title, info->settings, storedPluginSettings(target), this);
    connect(dialog, &QDialog::accepted, this, [this, dialog, pluginName, target] {
        QJsonObject all = Config::getValue("plugin_settings").toJsonObject();
        all[target] = dialog->values();
        Config::setValue("plugin_settings", all);
        Config::save();

        m_hookController->setPluginConfig(pluginName, buildPluginConfigJson(storedFlushMs(target), target));
        m_hookController->manualInject();
    });
    dialog->show();
}

int MainWindow::storedFlushMs(const QString &targetKey) const
{
    const QJsonObject all = Config::getValue("plugin_flush_ms").toJsonObject();
    return all.value(targetKey).toInt(TextOutputWindow::kDefaultFlushMs);
}

// ===============================================================
// config save
// ===============================================================

void MainWindow::reapplyProfileSections()
{
    setPropertyChanged(true);

    loadOutputSettings(Config::getValue("output").toJsonObject());
    loadTranslatorSettings(Config::getValue("translator").toJsonObject());
    loadTextProcessingSettings(Config::getValue("text_processing").toJsonObject());
    loadScreencastSettings();
    loadOcrSettings();
    loadSpeechSettings(Config::getValue("speech").toJsonObject());

    m_outputWindow->loadConfig();

    syncHookControllerTargets();
    m_hookController->retarget(ui->textProcessingHookCheckBox->isChecked());

    setPropertyChanged(false);
    ui->buttonBox->button(QDialogButtonBox::Apply)->setEnabled(false);
}

void MainWindow::refreshConfigsPage()
{
    const QString active = Config::activeProfile();
    ui->configsActiveLabel->setText(tr("Active profile: %1").arg(active));

    ui->configsListWidget->clear();
    const QStringList profiles = Config::availableProfiles();
    for (const QString &name : profiles) {
        auto *item = new QListWidgetItem(name == active ? tr("%1 (active)").arg(name) : name, ui->configsListWidget);
        item->setData(Qt::UserRole, name);
    }

    QListWidgetItem *sel = ui->configsListWidget->currentItem();
    const QString selName = sel ? sel->data(Qt::UserRole).toString() : QString();
    const bool hasSel = sel != nullptr;
    ui->configsLoadButton->setEnabled(hasSel && selName != active);
    ui->configsRenameButton->setEnabled(hasSel);
    ui->configsDeleteButton->setEnabled(hasSel && selName != active);
}

void MainWindow::saveConfig()
{
    // General
    if (m_generalChanged) {
        QJsonObject general = Config::getValue("general").toJsonObject();
        if (widgetChanged(ui->generalBoxLanguage))
            general["language"] = ui->generalBoxLanguage->currentData().toString();
        if (widgetChanged(ui->generalToggledStartup))
            general["settings_startup"] = ui->generalToggledStartup->isChecked();
        if (widgetChanged(ui->generalShowTrayCloseNotification))
            general["show_tray_close_notification"] = ui->generalShowTrayCloseNotification->isChecked();

#ifdef Q_OS_LINUX
        if (ui->generalRadioHotKey->isChecked() && widgetChanged(ui->generalRadioHotKey)) {
            general["hotkeys_type"] = "x11";
        } else if (!ui->generalRadioHotKey->isChecked() && widgetChanged(ui->generalRadioHotKey)) {
            general["hotkeys_type"] = "portal";
        }
#endif
        if (widgetChanged(ui->generalHotkeySelectNewRegionEdit))
            general["hotkey_select_region"] = ui->generalHotkeySelectNewRegionEdit->keySequence().toString();
        if (widgetChanged(ui->generalHotkeyInnerRegionEdit))
            general["hotkey_inner_region"] = ui->generalHotkeyInnerRegionEdit->keySequence().toString();
        if (widgetChanged(ui->generalHotkeyHistoryTranslationEdit))
            general["hotkey_history_translation"] = ui->generalHotkeyHistoryTranslationEdit->keySequence().toString();
        if (widgetChanged(ui->generalHotkeyManualTranslateEdit))
            general["hotkey_manual_translate"] = ui->generalHotkeyManualTranslateEdit->keySequence().toString();
        if (widgetChanged(ui->generalHotkeySpeakTextEdit))
            general["hotkey_speak_text"] = ui->generalHotkeySpeakTextEdit->keySequence().toString();
        if (widgetChanged(ui->generalHotkeyStopSpeechEdit))
            general["hotkey_stop_speech"] = ui->generalHotkeyStopSpeechEdit->keySequence().toString();
            general["hotkey_toggle_speech"] = ui->generalHotkeyToggleSpeechEdit->keySequence().toString();
        if (widgetChanged(ui->generalHotkeyToggleOutputEdit))
            general["hotkey_toggle_output"] = ui->generalHotkeyToggleOutputEdit->keySequence().toString();
        if (widgetChanged(ui->generalHotkeyToggleOverlayEdit))
            general["hotkey_toggle_overlay"] = ui->generalHotkeyToggleOverlayEdit->keySequence().toString();
        if (widgetChanged(ui->generalHotkeyEditOverlayEdit))
            general["hotkey_edit_overlay"] = ui->generalHotkeyEditOverlayEdit->keySequence().toString();
        Config::setValue("general", general);

#ifdef Q_OS_LINUX
        QString hotkeys = general.contains("hotkeys_type") ? general.value("hotkeys_type").toString() : QString();
        QString lang    = general.contains("language")     ? general.value("language").toString()     : QString();

        if ((!hotkeys.isEmpty() && m_initHotKeyMode != hotkeys)
            || (!lang.isEmpty() && m_initLanguage != lang)) {
#elif defined(Q_OS_WIN)
        QString lang = general.contains("language") ? general.value("language").toString() : QString();

        if (!lang.isEmpty() && m_initLanguage != lang) {
#endif
            QMessageBox msgBox;
            msgBox.setWindowFlag(Qt::WindowStaysOnTopHint, true);
            msgBox.setWindowTitle(tr("Restart Required"));
            msgBox.setText(tr("Your changes will take effect the next time you start AurexTranslator."));
            msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
            msgBox.button(QMessageBox::Yes)->setText(tr("Restart Now"));
            msgBox.button(QMessageBox::No)->setText(tr("Later"));

            int ret = msgBox.exec();
            switch (ret) {
            case QMessageBox::Yes:
                emit restartRequested();
                break;
            case QMessageBox::No:
                break;
            default:
                break;
            }
        }
    }

    // Output
    if (m_outputChanged) {
        QJsonObject output = Config::getValue("output").toJsonObject();
        if (widgetChanged(ui->outputToggledOriginalScreencast))
            output["original_screencast_output"] = ui->outputToggledOriginalScreencast->isChecked();
        if (widgetChanged(ui->outputToggledProcessedScreencast))
            output["processed_screencast_output"] = ui->outputToggledProcessedScreencast->isChecked();
        if (widgetChanged(ui->outputToggledScreencast)) {
            if (ui->outputModeOverlayRadio->isChecked())
                m_disableCaptureOverlay = ui->outputToggledScreencast->isChecked();
            else
                m_disableCaptureScreencast = ui->outputToggledScreencast->isChecked();
            output["disable_screencast"] = m_disableCaptureScreencast;
            output["disable_capture_overlay"] = m_disableCaptureOverlay;
        }
        if (widgetChanged(ui->outputGeneralBoxFramerate))
            output["framerate_index"] = ui->outputGeneralBoxFramerate->currentIndex();

        if (widgetChanged(ui->outputModeOverlayRadio))
            output["mode"] = ui->outputModeOverlayRadio->isChecked() ? 1 : 0;

        if (widgetChanged(ui->outputTextExternalWindowMode))
            output["text_external_window_mode"] = ui->outputTextExternalWindowMode->currentIndex();
        if (widgetChanged(ui->outputTextInGameOverlay))
            output["text_in_game_overlay"] = ui->outputTextInGameOverlay->isChecked();

        QJsonObject overlay = output.value("overlay").toObject();
        if (widgetChanged(ui->overlayMouseControlCheck))
            overlay["mouse_control"] = ui->overlayMouseControlCheck->isChecked();
        output["overlay"] = overlay;

        // Processing
        QJsonObject processing = output.value("processing").toObject();
        if (widgetChanged(ui->outputProcessedToggledBlur))
            processing["is_blur"] = ui->outputProcessedToggledBlur->isChecked();
        if (widgetChanged(ui->outputProcessedBlurType))
            processing["blur_type"] = ui->outputProcessedBlurType->currentIndex();
        if (widgetChanged(ui->outputProcessedBlurValue))
            processing["blur_value"] = ui->outputProcessedBlurValue->value();
        if (widgetChanged(ui->outputProcessedBlurSubtract))
            processing["is_blurSubtract"] = ui->outputProcessedBlurSubtract->isChecked();
        if (widgetChanged(ui->outputProcessedBlurNormalize))
            processing["is_blurNormalize"] = ui->outputProcessedBlurNormalize->isChecked();
        if (widgetChanged(ui->outputProcessedSimpleThresh))
            processing["is_simple_thresholding"] = ui->outputProcessedSimpleThresh->isChecked();
        if (widgetChanged(ui->outputProcessedAdaptiveThresh))
            processing["is_adaptive_thresholding"] = ui->outputProcessedAdaptiveThresh->isChecked();
        if (widgetChanged(ui->outputProcessedOtsu))
            processing["is_otsu_binarization"] = ui->outputProcessedOtsu->isChecked();
        if (widgetChanged(ui->outputProcessedSimpleThresholdingType))
            processing["simple_threshold_type"] = ui->outputProcessedSimpleThresholdingType->currentIndex();
        if (widgetChanged(ui->outputProcessedThreshValue))
            processing["threshold_value"] = ui->outputProcessedThreshValue->value();
        if (widgetChanged(ui->outputProcessedAdaptiveThresholdingType))
            processing["adaptive_method"] = ui->outputProcessedAdaptiveThresholdingType->currentIndex();

        output["processing"] = processing;
        Config::setValue("output", output);
    }

    // Translator
    if (m_translatorChanged) {
        QJsonObject translator = Config::getValue("translator").toJsonObject();
        if (widgetChanged(ui->translatorProtectionCheckBox))
            translator["request_protection"] = ui->translatorProtectionCheckBox->isChecked();

        QJsonObject translator_online = translator.value("translator_online").toObject();
        QJsonObject google = translator_online.value("google").toObject();

        if (widgetChanged(m_googleRow.enabled))
            google["is_google"] = m_googleRow.enabled->isChecked();

        google["google_source_lang"] = m_googleEndpointSourceLang;
        google["google_target_lang"] = m_googleEndpointTargetLang;

        for (std::size_t index = 0; index < m_webTranslatorSettings.size(); ++index) {
            const auto &web = m_webTranslatorSettings[index];
            const QString key = QString::fromLatin1(webTranslators[index].key);
            QJsonObject config = translator_online[key].toObject();
            if (widgetChanged(web.enabled))
                config["enabled"] = web.enabled->isChecked();
            config["source_lang"] = web.source;
            config["target_lang"] = web.target;
            translator_online[key] = config;
        }

        translator_online["browser"] = m_webBrowser;
        translator_online["show_on_captcha"] = m_showOnCaptcha;
        translator_online.remove("show_browser");
        translator_online["browser_mode"] = static_cast<int>(m_browserMode);
        translator_online["temporary_browser_profile"] = m_browserProfileDirectory.isEmpty();
        translator_online["browser_profile_directory"] = m_browserProfileDirectory;

        translator_online.insert("google", google);
        translator.insert("translator_online", translator_online);

        QJsonObject translator_offline = translator.value("translator_offline").toObject();
        QJsonObject ollama = translator_offline.value("ollama").toObject();

        if (widgetChanged(m_ollamaRow.enabled))
            ollama["is_ollama_translator"] = m_ollamaRow.enabled->isChecked();

        ollama["url"] = m_ollamaUrl;
        ollama["current_model"] = m_ollamaCurrentModel;
        ollama["models"] = m_ollamaModels;
        ollama["translation_prompt"] = m_ollamaTranslationPrompt;
        ollama["wait_for_responce"] = m_waitForOllamaResponse;
        translator_offline.insert("ollama", ollama);

        translator.insert("translator_offline", translator_offline);
        Config::setValue("translator", translator);
    }

    // Text Processing
    if (m_textProcessingChanged) {
        QJsonObject textProcessing = Config::getValue("text_processing").toJsonObject();

        if (widgetChanged(ui->textProcessingOCREngineToggled))
            textProcessing["is_ocr"] = ui->textProcessingOCREngineToggled->isChecked();

        // Tesseract
        QJsonObject tesseract = textProcessing.value("tesseract").toObject();
        if (widgetChanged(ui->textProcessingOCREngineTesseractRadio))
            tesseract["is_tesseract"] = ui->textProcessingOCREngineTesseractRadio->isChecked();

        saveTesseractSettings(tesseract);

        // Ollama Vision
        QJsonObject ollama_vision = textProcessing.value("ollama_vision").toObject();
        if (widgetChanged(ui->textProcessingOCREngineOllamaVisionRadio))
            ollama_vision["is_vision"] = ui->textProcessingOCREngineOllamaVisionRadio->isChecked();

        ollama_vision["prompt"] = m_ollamaVisionPrompt;
        ollama_vision["mode"] = m_ollamaVisionMode;
        ollama_vision["delay"] = m_ollamaVisionAutoInterval;

        // Hook
        QJsonObject hook = textProcessing.value("hook").toObject();
        if (widgetChanged(ui->textProcessingHookCheckBox))
            hook["is_hook"] = ui->textProcessingHookCheckBox->isChecked();

        hook["hook_mode"] = m_hookMode;
        hook["current_game_app_plugin"] = m_currentGameAppPlugin;
        hook["current_engine_plugin"] = m_currentEnginePlugin;
        hook["game_processes"] = m_gameProcesses;
        hook["current_engine_process"] = m_currentEngineProcess;

        textProcessing.insert("tesseract", tesseract);
        textProcessing.insert("ollama_vision", ollama_vision);
        textProcessing.insert("hook", hook);

        if (widgetChanged(ui->textProcessingClipboardCheckBox))
            textProcessing["is_clipboard"] = ui->textProcessingClipboardCheckBox->isChecked();

        if (widgetChanged(ui->textProcessingTableWidget)) {
            commitReplacementTable();
            m_liveProfile = m_activeProfile;

            QJsonArray jsonArray;
            for (const ReplacementRule &rule : std::as_const(m_replacementRules)) {
                QJsonObject rowObject;
                rowObject["regex"] = rule.regex;
                rowObject["source"] = rule.source;
                rowObject["from"] = rule.from;
                rowObject["to"] = rule.to;
                if (!rule.profile.isEmpty())
                    rowObject["profile"] = rule.profile;
                jsonArray.append(rowObject);
            }
            textProcessing["text_replacement_table"] = jsonArray;

            QJsonArray profiles;
            for (const QString &name : std::as_const(m_ruleProfiles))
                profiles.append(name);
            textProcessing["profiles"] = profiles;
            textProcessing["active_profile"] = m_liveProfile;

            QJsonObject bindings;
            for (auto it = m_profileBindings.constBegin(); it != m_profileBindings.constEnd(); ++it) {
                if (it.value().isEmpty())
                    continue;
                QStringList targets = it.value().values();
                targets.sort();
                QJsonArray arr;
                for (const QString &target : std::as_const(targets))
                    arr.append(target);
                bindings[it.key()] = arr;
            }
            textProcessing["profile_bindings"] = bindings;
        }
        Config::setValue("text_processing", textProcessing);
        activateProfileForHook();
    }

    // Proxy
    if (m_proxyChanged) {
        QJsonObject proxy = Config::getValue("proxy").toJsonObject();
        if (widgetChanged(ui->proxyEnabledCheckBox))
            proxy["is_proxy"] = ui->proxyEnabledCheckBox->isChecked();
        if (widgetChanged(ui->proxyAddressEdit))
            proxy["ip"] = ui->proxyAddressEdit->text();
        if (widgetChanged(ui->proxyPortEdit))
            proxy["port"] = ui->proxyPortEdit->text();
        if (widgetChanged(ui->proxyUserEdit))
            proxy["user"] = ui->proxyUserEdit->text();
        if (widgetChanged(ui->proxyPasswordEdit))
            proxy["password"] = ui->proxyPasswordEdit->text();

        if (widgetChanged(ui->proxyTypeHttp) && ui->proxyTypeHttp->isChecked()) {
            proxy["type"] = "http";
            m_proxyType = QNetworkProxy::HttpProxy;
        } else if (widgetChanged(ui->proxyTypeSocks) && ui->proxyTypeSocks->isChecked()) {
            proxy["type"] = "socks";
            m_proxyType = QNetworkProxy::Socks5Proxy;
        }
        Config::setValue("proxy", proxy);
    }

    // Python
    if (m_pythonChanged) {
        QJsonObject python = Config::getValue("python").toJsonObject();
        if (widgetChanged(ui->pythonInterpreterEdit))
            python["interpreter"] = ui->pythonInterpreterEdit->text().trimmed();
        Config::setValue("python", python);
    }

    // Speech
    if (m_speechChanged) {
        QJsonObject speech = Config::getValue("speech").toJsonObject();
        if (widgetChanged(ui->speechEnabled))
            speech["is_speech"] = ui->speechEnabled->isChecked();

        if (widgetChanged(ui->speechToggleSoundCheckBox))
            speech["toggle_sound"] = ui->speechToggleSoundCheckBox->isChecked();

        if (widgetChanged(ui->speechOfferPresetsCheckBox))
            speech["offer_tts_presets"] = ui->speechOfferPresetsCheckBox->isChecked();

        if (widgetChanged(ui->speechDeviceCombo))
            speech["device_name"] = ui->speechDeviceCombo->currentData().toString();

        if (widgetChanged(ui->speechVolumeSlider))
            speech["volume"] = ui->speechVolumeSlider->value();

        if (widgetChanged(ui->speechTextCombo))
            speech["original"] = ui->speechTextCombo->currentData().toBool();

        if (widgetChanged(ui->speechSourceCombo))
            speech["source"] = ui->speechSourceCombo->currentData().toString();

        if (widgetChanged(ui->speechTranslatorCombo))
            speech["translator"] = ui->speechTranslatorCombo->currentData().toString();

        if (widgetChanged(ui->speechModeCombo))
            speech["manual"] = ui->speechModeCombo->currentData().toBool();

        if (widgetChanged(ui->speechOnNewTranslationCombo))
            speech["interrupt"] = ui->speechOnNewTranslationCombo->currentData().toBool();

        speech["engine"] = m_tts->id();

        for (TtsEngine *engine : m_ttsEngines) {
            QJsonObject settings = engine->saveSettings();

            if (engine == m_tts) {
                const QString voice = ui->speechVoiceCombo->currentData().toString();
                if (!voice.isEmpty())
                    settings["voice"] = voice;

                settings["speed"] = int(qRound(ui->speechSpeedSpin->value() * 100.0));
            }
            speech[engine->id()] = settings;
        }
        Config::setValue("speech", speech);
    }

    // Save Config
    ui->buttonBox->button(QDialogButtonBox::Apply)->setEnabled(false);
    Config::save();
}
