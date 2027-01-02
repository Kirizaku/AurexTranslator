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

#include "textoutputwindow.h"
#include "ui_textoutputwindow.h"
#include "src/UI/hook/hooktextmodel.h"
#include "src/UI/hook/hookselectordialog.h"

#include <QMenu>
#include <QWindow>
#include <QClipboard>
#include <QWidgetAction>
#include <QProcessEnvironment>
#include <QMessageBox>
#include <QScreen>
#include <QMouseEvent>
#include <QTimer>
#include <QScrollBar>
#include <QFormLayout>
#include <QLabel>
#include <QTextEdit>
#include <QWheelEvent>
#include <QColorDialog>
#include <QDialogButtonBox>

#include "src/utils/config.h"
#include "src/utils/overlay_protocol.h"

TextOutputWindow::TextOutputWindow(QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::TextOutputWindow)
    , m_historyTextEdit(new QPlainTextEdit)
{
    ui->setupUi(this);
    ui->translationText->setAttribute(Qt::WA_TransparentForMouseEvents);
    ui->translationText->document()->setDocumentMargin(0);
    ui->translationText->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    ui->toolBar->hide();
    ui->injectHookButton->setVisible(false);
    ui->speedButton->setVisible(false);
    ui->hookSelectButton->setVisible(false);
    ui->speakLastButton->setVisible(false);

    m_historyTextEdit->setReadOnly(true);

    m_historyLimit = new QSpinBox;
    m_historyLimit->setRange(1, 100);
    m_historyLimit->setValue(10);
    connect(m_historyLimit, &QSpinBox::valueChanged, this, &TextOutputWindow::trimHistory);
    connect(m_historyLimit, &QSpinBox::valueChanged, this, [this] { emit uiStateChanged(); });

    auto *limitRow = new QHBoxLayout;
    limitRow->addWidget(new QLabel(tr("History limit")));
    limitRow->addWidget(m_historyLimit);
    limitRow->addStretch();

    m_historyWindow = new QWidget;
    m_historyWindow->setWindowTitle(tr("Translation history"));
    m_historyWindow->setWindowFlag(Qt::WindowStaysOnTopHint, true);
    m_historyWindow->resize(640, 360);

    auto *historyLayout = new QVBoxLayout(m_historyWindow);
    historyLayout->addLayout(limitRow);
    historyLayout->addWidget(m_historyTextEdit);

    setAttribute(Qt::WA_TranslucentBackground, true);
    setWindowFlags(Qt::WindowStaysOnTopHint | Qt::FramelessWindowHint);

    createMenus();

    m_hookModel = new HookTextModel(this);
    connect(m_hookModel, &HookTextModel::changed, this, &TextOutputWindow::updateText);
    connect(m_hookModel, &HookTextModel::persistRequested, this, &TextOutputWindow::saveConfig);
    connect(m_hookModel, &HookTextModel::sourcesUnapplied, this, [this](const QStringList &sources) {
        for (const QString &src : sources)
            removeHookEntries(src);
    });
    connect(m_hookModel, &HookTextModel::outputReapplyRequested,
            this, &TextOutputWindow::hookOutputReapplyRequested);
    connect(m_hookModel, &HookTextModel::clearRequested,
            this, &TextOutputWindow::hookClearRequested);
    connect(m_hookModel, &HookTextModel::pluginSettingsRequested,
            this, &TextOutputWindow::pluginSettingsRequested);
    connect(m_hookModel, &HookTextModel::pluginHooksRequested,
            this, &TextOutputWindow::pluginHooksRequested);
    connect(m_hookModel, &HookTextModel::staleOutputShouldClear, this, [this] {
        for (int i = m_translationEntries.size() - 1; i >= 0; --i)
            if (m_hookModel->isStale(m_translationEntries[i].source))
                m_translationEntries.removeAt(i);
    });

    m_hookBatchTimer = new QTimer(this);
    m_hookBatchTimer->setSingleShot(true);
    m_hookBatchTimer->setInterval(3000);
    connect(m_hookBatchTimer, &QTimer::timeout, this, [this] {
        m_pendingHookBatch.clear();
        updateText();
    });

    loadGeometry();
    loadConfig();

    ui->translationText->setPlainText(m_initText);

    hideTimer = new QTimer(this);
    hideTimer->setSingleShot(true);
    connect(hideTimer, &QTimer::timeout, ui->toolBar, &QWidget::hide);
    connect(ui->historyButton, &QPushButton::clicked, this, &TextOutputWindow::showHistory);

    ui->toolBar->installEventFilter(this);
    for (QObject *child : ui->toolBar->children()) {
        if (child->isWidgetType())
            child->installEventFilter(this);
    }
}

TextOutputWindow::~TextOutputWindow()
{
    saveConfig();
    delete ui;
}

void TextOutputWindow::sethookState(bool isActive)
{
    m_hookActive = isActive;
    emit uiStateChanged();
    ui->injectHookButton->setVisible(isActive);
    ui->speedButton->setVisible(isActive && m_speedButtonEligible);
    ui->hookSelectButton->setVisible(isActive);
    if (!isActive && m_hookSelectorDialog)
        m_hookSelectorDialog->hide();
}

void TextOutputWindow::setHookTarget(const QString &targetKey)
{
    m_hookModel->setTarget(targetKey);
}

void TextOutputWindow::noteHookSource(const QString &source, const QString &original)
{
    m_hookModel->noteSource(source, original);
}

QStringList TextOutputWindow::hookSourcesToOutput(const QStringList &pending) const
{
    return m_hookModel->sourcesToOutput(pending);
}

int TextOutputWindow::hookBurstMs() const
{
    return m_hookModel->burstMs();
}

bool TextOutputWindow::hasHookTranslation(const QString &source, const QString &original) const
{
    for (const auto &entry : m_translationEntries)
        if (entry.source == source && entry.original == original && !entry.result.isEmpty())
            return true;
    return false;
}

QString TextOutputWindow::hookEffectiveSource(const QString &source) const
{
    return m_hookModel->effectiveSource(source);
}

QString TextOutputWindow::hookCombinedOriginal(const QString &groupId) const
{
    return m_hookModel->combinedOriginal(groupId);
}

QStringList TextOutputWindow::hookDisplayOrder() const
{
    return m_hookModel->displayOrder();
}

QString TextOutputWindow::hookLatestOriginal(const QString &source) const
{
    return m_hookModel->latestOriginal(source);
}

void TextOutputWindow::beginHookBatch(const QStringList &expected)
{
    m_hookBatchTimer->stop();
    m_pendingHookBatch = QSet<QString>(expected.cbegin(), expected.cend());
    if (!m_pendingHookBatch.isEmpty())
        m_hookBatchTimer->start();
}

void TextOutputWindow::openHookSelector()
{
    if (!m_hookSelectorDialog)
        m_hookSelectorDialog = new HookSelectorDialog(m_hookModel, this);
    m_hookSelectorDialog->openFresh();
}

void TextOutputWindow::setSpeedAvailable(bool available)
{
    m_speedButtonEligible = available;
    emit uiStateChanged();
    ui->speedButton->setVisible(m_hookActive && available);
}

void TextOutputWindow::setPluginSettingsAvailable(bool available)
{
    m_pluginSettingsAvailable = available;
    m_hookModel->setPluginSettingsAvailable(available);
    emit uiStateChanged();
}

void TextOutputWindow::setPluginHooksAvailable(bool available)
{
    m_pluginHooksAvailable = available;
    m_hookModel->setPluginHooksAvailable(available);
    emit uiStateChanged();
}

void TextOutputWindow::setSpeechEnabled(bool enabled)
{
    m_speechEnabled = enabled;
    emit uiStateChanged();

    ui->speechToggleButton->setIcon(QIcon(enabled ? QStringLiteral(":/icons/speech-on.svg")
                                                  : QStringLiteral(":/icons/speech-off.svg")));

    updateSpeakLastButton();
}

void TextOutputWindow::setSpeechBusy(bool busy)
{
    if (m_speechBusy == busy)
        return;

    m_speechBusy = busy;
    emit uiStateChanged();
    updateSpeakLastButton();
}

void TextOutputWindow::updateSpeakLastButton()
{
    ui->speakLastButton->setVisible(m_speechEnabled);
    ui->speakLastButton->setToolTip(m_speechBusy ? tr("Stop speaking")
                                                 : tr("Speak the last text"));
    ui->speakLastButton->setIcon(QIcon(m_speechBusy ? QStringLiteral(":/icons/3rdparty/icons/player-stop.svg")
                                                    : QStringLiteral(":/icons/3rdparty/icons/player-play.svg")));
}

void TextOutputWindow::setTranslationResult(const QString &source, const QString &translatorName, const QString &original, const QString &result)
{
    if (source.startsWith(QStringLiteral("Hook"))) {
        m_hookModel->ensureRegistered(source, original);
    }

    TranslationEntry entry;
    entry.source = source;
    entry.translatorName = translatorName;
    entry.original = original;
    entry.result = result;

    bool updated = false;
    for (int i = 0; i < m_translationEntries.size(); ++i) {
        TranslationEntry &existing = m_translationEntries[i];
        if (existing.translatorName == translatorName && existing.source == source) {
            // an empty result has nothing to show - drop it so the bare original takes over
            if (result.isEmpty())
                m_translationEntries.removeAt(i);
            else
                existing = entry;
            updated = true;
            break;
        }
    }

    if (!updated && !result.isEmpty()) {
        m_translationEntries.append(entry);
    }

    if (source.startsWith(QStringLiteral("Hook")) && !result.isEmpty())
        m_hookModel->markTranslated(source);

    if (m_hookModel->isDisplayed(source)) {
        if (m_hasInfoMessage && source.startsWith(QStringLiteral("Hook"))) {
            m_hasInfoMessage = false;
            m_currentInfoMessage.clear();
        }

        QString historyItem = QString(tr("Source: %1\nTranslator: %2\nOriginal:\n %3\nResult:\n %4"))
                                  .arg(source)
                                  .arg(translatorName)
                                  .arg(original)
                                  .arg(result);
        m_translationHistory.append(historyItem);
        trimHistory();
    }

    if (m_pendingHookBatch.remove(source)) {
        if (!m_pendingHookBatch.isEmpty())
            return;
        m_hookBatchTimer->stop();
    }

    updateText();
}

bool TextOutputWindow::showOriginalText() const
{
    return m_showOriginalText && m_showOriginalText->isChecked();
}

QString TextOutputWindow::entryKey(const TranslationEntry &entry)
{
    return entry.source + QChar(0x1f) + entry.original;
}

void TextOutputWindow::setOriginalText(const QString &source, const QString &original, bool translationPending)
{
    if (original.isEmpty()) return;

    if (source.startsWith(QStringLiteral("Hook"))) {
        m_hookModel->ensureRegistered(source, original);
    }

    const bool showNow = !translationPending || showOriginalText();

    bool refreshed = false;
    for (int i = m_translationEntries.size() - 1; i >= 0; --i) {
        TranslationEntry &existing = m_translationEntries[i];
        if (existing.source != source)
            continue;

        if (existing.translatorName.isEmpty()) {
            if (refreshed) {
                m_translationEntries.removeAt(i);
                continue;
            }
            existing.original = original;
            refreshed = true;
        } else if (showNow && (!translationPending || existing.original != original)) {
            m_translationEntries.removeAt(i);
        }
    }

    if (!refreshed) {
        TranslationEntry entry;
        entry.source = source;
        entry.original = original;
        m_translationEntries.append(entry);
    }

    if (!translationPending && source.startsWith(QStringLiteral("Hook")))
        m_hookModel->markTranslated(source);

    if (showNow && m_hasInfoMessage && source.startsWith(QStringLiteral("Hook"))) {
        m_hasInfoMessage = false;
        m_currentInfoMessage.clear();
    }

    updateText();
}

void TextOutputWindow::setPanelOnlyMode(bool panelOnly)
{
    if (m_panelOnlyMode == panelOnly) return;
    m_panelOnlyMode = panelOnly;

    ui->content->setVisible(!panelOnly);
    ui->settingsButton->setVisible(!panelOnly);

    if (panelOnly) {
        m_heightBeforePanelOnly = height();
        hideTimer->stop();
        ui->toolBar->show();
        fitPanelHeight();
        return;
    }

    setMaximumHeight(QWIDGETSIZE_MAX);
    if (m_heightBeforePanelOnly > 0) resize(width(), m_heightBeforePanelOnly);
    updateText();
}

void TextOutputWindow::clearInfoMessage()
{
    m_hasInfoMessage = false;
    m_currentInfoMessage.clear();
    updateText();
}

void TextOutputWindow::clearResultsBySource(const QString &source)
{
    const bool isHookGroup = (source == QStringLiteral("Hook"));

    for (int i = m_translationEntries.size() - 1; i >= 0; --i) {
        const QString &entrySource = m_translationEntries[i].source;
        const bool match = isHookGroup
            ? entrySource.startsWith(QStringLiteral("Hook"))
            : (entrySource == source);
        if (match)
            m_translationEntries.removeAt(i);
    }

    if (isHookGroup) {
        m_pendingHookBatch.clear();
        m_hookBatchTimer->stop();
        m_hookModel->clear();
    }

    updateText();
}

void TextOutputWindow::clearResultsByTranslator(const QString &translatorName)
{
    for (int i = m_translationEntries.size() - 1; i >= 0; --i) {
        if (m_translationEntries[i].translatorName == translatorName) {
            m_translationEntries.removeAt(i);
        }
    }
    updateText();
}

void TextOutputWindow::clearAllResultsByTranslator()
{
    m_translationEntries.clear();
    updateText();
}

void TextOutputWindow::setInfoMessage(const QString &message)
{
    m_hasInfoMessage = true;
    m_currentInfoMessage = message;
    updateText();
}

void TextOutputWindow::trimHistory()
{
    while (m_translationHistory.size() > m_historyLimit->value())
        m_translationHistory.removeFirst();
    emit historyChanged(m_translationHistory);

    refreshHistoryText();
}

void TextOutputWindow::refreshHistoryText()
{
    const int scrollValue = m_historyTextEdit->verticalScrollBar()->value();

    QString historyText;
    for (const auto &item : m_translationHistory)
        historyText += item + "\n\n";

    m_historyTextEdit->setPlainText(historyText);
    m_historyTextEdit->verticalScrollBar()->setValue(scrollValue);
}

void TextOutputWindow::showHistory()
{
    m_historyWindow->show();
    m_historyWindow->raise();
    m_historyWindow->activateWindow();
}

bool TextOutputWindow::event(QEvent* event)
{
    switch (event->type()) {
    case QEvent::Wheel: {
        auto *wheel = static_cast<QWheelEvent *>(event);
        if (!m_panelOnlyMode && ui->content->geometry().contains(wheel->position().toPoint()))
            return QApplication::sendEvent(ui->translationText->verticalScrollBar(), wheel);
        return QWidget::event(event);
    }
    case QEvent::Enter: {
        QHoverEvent* hoverEvent = static_cast<QHoverEvent*>(event);
        updateCursorShape(hoverEvent->position().toPoint());
        ui->toolBar->show();
        hideTimer->stop();
        return true;
    }

    case QEvent::Leave: {
        if (!m_panelOnlyMode) hideTimer->start(1000);
        return true;
    }

    case QEvent::MouseMove: {
        QHoverEvent* hoverEvent = static_cast<QHoverEvent*>(event);
        if (m_isResizing)
        {
            applyResizeDelta(hoverEvent->globalPosition().toPoint());
        } else if (m_isMoving) {
            QPoint newPos = hoverEvent->globalPosition().toPoint() - m_dragPosition;
            move(newPos);
        } else {
            updateCursorShape(hoverEvent->position().toPoint());
        }
        return true;
    }
    default:
        return QWidget::event(event);
    }
}

bool TextOutputWindow::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::LayoutRequest: {
        if (m_panelOnlyMode && watched == ui->toolBar) fitPanelHeight();
        break;
    }
    case QEvent::MouseButtonPress: {
        auto *me = static_cast<QMouseEvent*>(event);

        if (me->button() != Qt::LeftButton) break;

        const QPoint winPos = mapFromGlobal(me->globalPosition().toPoint());
        const int margin = 10;
        const QRect r = rect();

        m_resizeLeft = winPos.x() <= margin;
        m_resizeRight = winPos.x() >= r.width() - margin;
        m_resizeTop = !m_panelOnlyMode && winPos.y() <= margin;
        m_resizeBottom = !m_panelOnlyMode && winPos.y() >= r.height() - margin;

        if (m_resizeLeft || m_resizeRight || m_resizeTop || m_resizeBottom) {
            m_isResizing = true;
            m_dragStartPosition = me->globalPosition().toPoint();
            m_dragStartGeometry = geometry();
            updateCursorShape(winPos);
            m_toolbarDragCandidate = false;
            break;
        }

        m_toolbarDragCandidate = true;
        m_toolbarDragActive = false;
        m_toolbarPressGlobalPos = me->globalPosition().toPoint();
        break;
    }
    case QEvent::MouseMove: {
        auto *me = static_cast<QMouseEvent*>(event);
        if (m_isResizing) {
            applyResizeDelta(me->globalPosition().toPoint());
            return true;
        }

        if (!m_toolbarDragCandidate) break;

        if (!m_toolbarDragActive) {
            if ((me->globalPosition().toPoint() - m_toolbarPressGlobalPos).manhattanLength() < 6)
                break;

            m_toolbarDragActive = true;
            m_isMoving = true;
            m_dragPosition = me->globalPosition().toPoint() - frameGeometry().topLeft();
            setCursor(Qt::ClosedHandCursor);

            if (auto *btn = qobject_cast<QAbstractButton*>(watched))
                btn->setDown(false);
        }
        move(me->globalPosition().toPoint() - m_dragPosition);
        return true;
    }
    case QEvent::MouseButtonRelease: {
        const bool wasResizing = m_isResizing;
        const bool wasDragging = m_toolbarDragActive;
        m_isResizing = false;
        m_toolbarDragCandidate = false;
        m_toolbarDragActive = false;

        if (wasResizing || wasDragging) {
            m_isMoving = false;
            setCursor(Qt::ArrowCursor);
            return true;
        }
        break;
    }
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

void TextOutputWindow::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const int margin = 10;
        QRect rect = this->rect();
        QPoint pos = event->pos();

        m_resizeLeft = m_resizeRight = m_resizeTop = m_resizeBottom = false;

        if (pos.x() <= margin) m_resizeLeft = true;
        if (pos.x() >= rect.width() - margin) m_resizeRight = true;

        if (!m_panelOnlyMode) {
            if (pos.y() <= margin) m_resizeTop = true;
            if (pos.y() >= rect.height() - margin) m_resizeBottom = true;
        }

        if (m_resizeLeft || m_resizeRight || m_resizeTop || m_resizeBottom) {
            m_isResizing = true;
            m_dragStartPosition = event->globalPosition().toPoint();
            m_dragStartGeometry = geometry();
            updateCursorShape(pos);
            return;
        }
        m_isMoving = true;
        m_dragPosition = event->globalPosition().toPoint() - frameGeometry().topLeft();
        setCursor(Qt::ClosedHandCursor);

        activateWindow();
    }
}

void TextOutputWindow::mouseReleaseEvent(QMouseEvent* event)
{
    Q_UNUSED(event);
    m_isResizing = false;
    m_isMoving = false;
    setCursor(Qt::ArrowCursor);
}

void TextOutputWindow::closeEvent(QCloseEvent* event)
{
    QApplication::quit();
}

void TextOutputWindow::on_selectionZoneButton_clicked()
{
    emit selectNewRegionRequested();
}

void TextOutputWindow::on_createIgnoreZoneButton_clicked()
{
    emit selectNewInnerRegionRequested();
}

void TextOutputWindow::on_copyButton_clicked()
{
    const QString text = ui->translationText->toPlainText();
    emit internalClipboardWrite(text);
    QApplication::clipboard()->setText(text);
}

void TextOutputWindow::on_clearTranslationsButton_clicked()
{
    clearAllResultsByTranslator();
    emit translationsCleared();
}

void TextOutputWindow::on_retranslateButton_clicked()
{
    emit retranslateRequested();
}

void TextOutputWindow::on_injectHookButton_clicked()
{
    emit manualInjectHookRequested();
}

void TextOutputWindow::on_speedButton_clicked()
{
    emit speedSettingsRequested();
}

void TextOutputWindow::on_speechToggleButton_clicked()
{
    emit toggleSpeechRequested();
}

void TextOutputWindow::on_speakLastButton_clicked()
{
    if (m_speechBusy)
        emit stopSpeechRequested();
    else
        emit speakLastRequested();
}

int TextOutputWindow::promptSpeed(int current)
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Text Output Speed"));

    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("Wait time before showing accumulated text"), &dialog));

    auto *row = new QHBoxLayout;
    auto *slider = new QSlider(Qt::Horizontal, &dialog);
    slider->setRange(m_minFlushMs, m_maxFlushMs);
    slider->setValue(current);
    auto *spin = new QSpinBox(&dialog);
    spin->setRange(m_minFlushMs, m_maxFlushMs);
    spin->setSuffix(QStringLiteral(" ms"));
    spin->setValue(current);
    row->addWidget(slider);
    row->addWidget(spin);
    layout->addLayout(row);

    connect(slider, &QSlider::valueChanged, spin, &QSpinBox::setValue);
    connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), slider, &QSlider::setValue);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    if (dialog.exec() != QDialog::Accepted) return -1;
    return spin->value();
}

void TextOutputWindow::on_settingsButton_clicked()
{
    m_contextMenu->exec(ui->toolBar->mapToGlobal(QPoint(ui->toolBar->width(), 0)));
}

void TextOutputWindow::on_minimizeButton_clicked()
{
    showMinimized();
}

void TextOutputWindow::on_exitButton_clicked()
{
    close();
}

void TextOutputWindow::on_hookSelectButton_clicked()
{
    openHookSelector();
}

void TextOutputWindow::removeHookEntries(const QString &source)
{
    for (int i = m_translationEntries.size() - 1; i >= 0; --i)
        if (m_translationEntries[i].source == source)
            m_translationEntries.removeAt(i);
}

void TextOutputWindow::updateMargin()
{
    int top = m_marginTop->value();
    int bottom = m_marginBottom->value();
    int left = m_marginLeft->value();
    int right = m_marginRight->value();

    ui->content->setContentsMargins(left, top, right, bottom);
}

void TextOutputWindow::updateText()
{
    if (m_panelOnlyMode) return;

    QStringList allTexts;

    if (m_hasInfoMessage && !m_currentInfoMessage.isEmpty()) {
        allTexts.append(m_currentInfoMessage);
    }

    const auto renderEntry = [this](const TranslationEntry &entry) {
        QStringList parts;

        if (m_showSource && m_showSource->isChecked() && !entry.source.isEmpty()) {
            parts.append(QString("[%1]").arg(entry.source));
        }
        if (m_showTranslatorName && m_showTranslatorName->isChecked() && !entry.translatorName.isEmpty()) {
            parts.append(QString("[%1]").arg(entry.translatorName));
        }

        QString header = parts.join(" ");
        if (!header.isEmpty()) header += "\n";

        QString originalText;
        if (showOriginalText() && !entry.original.isEmpty()) {
            originalText = entry.original;
            if (!entry.result.isEmpty()) originalText += "\n\n";
        }

        return header + originalText + entry.result;
    };

    QSet<QString> translated;
    for (const auto &entry : m_translationEntries)
        if (!entry.result.isEmpty())
            translated.insert(entryKey(entry));

    QList<const TranslationEntry *> hookEntries;
    for (const auto &entry : m_translationEntries) {
        if (entry.result.isEmpty()) {
            if (entry.original.isEmpty() || !showOriginalText()) continue;
            if (translated.contains(entryKey(entry))) continue;
        }

        if (!m_hookModel->isDisplayed(entry.source))
            continue;

        if (entry.source.startsWith(QStringLiteral("Hook")))
            hookEntries.append(&entry);
        else
            allTexts.append(renderEntry(entry));
    }

    if (!hookEntries.isEmpty()) {
        const QStringList order = m_hookModel->displayOrder();
        QHash<QString, int> rank;
        rank.reserve(order.size());
        for (int i = 0; i < order.size(); ++i)
            rank.insert(order.at(i), i);
        std::stable_sort(hookEntries.begin(), hookEntries.end(),
                         [&rank](const TranslationEntry *a, const TranslationEntry *b) {
                             return rank.value(a->source, INT_MAX) < rank.value(b->source, INT_MAX);
                         });
        for (const TranslationEntry *entry : hookEntries)
            allTexts.append(renderEntry(*entry));
    }

    const QString text = allTexts.isEmpty() ? m_initText : allTexts.join("\n\n");
    if (ui->translationText->toPlainText() != text)
        ui->translationText->setPlainText(text);
}

void TextOutputWindow::updateCursorShape(const QPoint& pos)
{
    const int margin = 10;
    QRect rect = this->rect();
    bool left = pos.x() <= margin;
    bool right = pos.x() >= rect.width() - margin;
    bool top = !m_panelOnlyMode && pos.y() <= margin;
    bool bottom = !m_panelOnlyMode && pos.y() >= rect.height() - margin;

    if ((left && top) || (right && bottom)) {
        setCursor(Qt::SizeFDiagCursor);
    }
    else if ((right && top) || (left && bottom)) {
        setCursor(Qt::SizeBDiagCursor);
    }
    else if (left || right) {
        setCursor(Qt::SizeHorCursor);
    }
    else if (top || bottom) {
        setCursor(Qt::SizeVerCursor);
    }
    else {
        setCursor(Qt::ArrowCursor);
    }
}

void TextOutputWindow::applyResizeDelta(const QPoint &globalPos)
{
    QRect newGeometry = m_dragStartGeometry;
    QPoint delta = globalPos - m_dragStartPosition;

    if (m_resizeLeft) {
        newGeometry.setLeft(newGeometry.left() + delta.x());
        if (newGeometry.width() < minimumWidth()) {
            newGeometry.setLeft(newGeometry.right() - minimumWidth());
        }
    }
    else if (m_resizeRight) {
        newGeometry.setRight(newGeometry.right() + delta.x());
        if (newGeometry.width() < minimumWidth()) {
            newGeometry.setRight(newGeometry.left() + minimumWidth());
        }
    }

    if (m_resizeTop) {
        newGeometry.setTop(newGeometry.top() + delta.y());
        if (newGeometry.height() < minimumHeight()) {
            newGeometry.setTop(newGeometry.bottom() - minimumHeight());
        }
    }
    else if (m_resizeBottom) {
        newGeometry.setBottom(newGeometry.bottom() + delta.y());
        if (newGeometry.height() < minimumHeight()) {
            newGeometry.setBottom(newGeometry.top() + minimumHeight());
        }
    }
    setGeometry(newGeometry);
}

void TextOutputWindow::fitPanelHeight()
{
    const int panelHeight = ui->toolBar->sizeHint().height();
    setMaximumHeight(panelHeight);
    resize(width(), panelHeight);
}

void TextOutputWindow::createMenus()
{
    m_contextMenu = new QMenu(this);

    QWidget *widget = new QWidget();

    m_fontComboBox = new QFontComboBox();
    m_fontSizeSpinBox = new QSpinBox();
    m_fontSizeSpinBox->setRange(8, 24);
    m_textColorButton = new QPushButton();
    m_textColorButton->setStyleSheet("background-color: white");

    m_alignmentComboBox = new QComboBox();
    m_alignmentComboBox->addItem(tr("Left"), Qt::AlignLeft);
    m_alignmentComboBox->addItem(tr("Right"), Qt::AlignRight);
    m_alignmentComboBox->addItem(tr("Center"), Qt::AlignCenter);

    m_opacitySlider = new QSlider(Qt::Horizontal);
    m_opacitySlider->setRange(0, 255);

    QWidgetAction *action = new QWidgetAction(m_contextMenu);
    action->setDefaultWidget(widget);
    m_contextMenu->addAction(action);

    m_marginTop = new QSpinBox;
    m_marginBottom = new QSpinBox;
    m_marginLeft = new QSpinBox;
    m_marginRight = new QSpinBox;

    m_showSource = new QCheckBox();
    m_showSource->setText(tr("Show/Hide source"));
    m_showSource->setChecked(true);

    m_showOriginalText = new QCheckBox();
    m_showOriginalText->setText(tr("Show/Hide original text"));
    m_showOriginalText->setChecked(true);

    m_showTranslatorName = new QCheckBox();
    m_showTranslatorName->setText(tr("Show/Hide translator name"));
    m_showTranslatorName->setChecked(true);

    QFormLayout *formLayout = new QFormLayout(widget);
    formLayout->setLabelAlignment(Qt::AlignLeft);
    formLayout->addRow(tr("Transparency"), m_opacitySlider);
    formLayout->addRow(tr("Font"), m_fontComboBox);
    formLayout->addRow(tr("Font size"), m_fontSizeSpinBox);
    formLayout->addRow(tr("Text color"), m_textColorButton);
    formLayout->addRow(tr("Text alignment"), m_alignmentComboBox);
    formLayout->addRow(tr("Margin top"), m_marginTop);
    formLayout->addRow(tr("Margin bottom"), m_marginBottom);
    formLayout->addRow(tr("Margin left"), m_marginLeft);
    formLayout->addRow(tr("Margin right"), m_marginRight);
    formLayout->addRow(m_showSource);
    formLayout->addRow(m_showOriginalText);
    formLayout->addRow(m_showTranslatorName);

    auto updateLabelFont = [this]() {
        QFont font = m_fontComboBox->currentFont();
        font.setPointSize(m_fontSizeSpinBox->value());
        ui->translationText->setFont(font);
    };

    connect(m_fontComboBox, &QFontComboBox::currentFontChanged, updateLabelFont);
    connect(m_fontSizeSpinBox, &QSpinBox::valueChanged, updateLabelFont);

    m_fontSizeSpinBox->setValue(12);

    connect(m_textColorButton, &QPushButton::clicked, [=] {
        QColorDialog colorDialog(this);
        colorDialog.setCurrentColor(m_currentTextColor);
        colorDialog.move(ui->toolBar->mapToGlobal(QPoint(ui->toolBar->width(), 0)));
        colorDialog.exec();
        QColor color = colorDialog.currentColor();
        if (color.isValid()) {
            ui->translationText->setStyleSheet("background: transparent; color: " + color.name());
            m_currentTextColor = color;
            m_textColorButton->setStyleSheet("background-color: " + color.name() + "; color: " + (color.lightness() > 128 ? "black" : "white"));
        }
    });

    connect(m_alignmentComboBox, &QComboBox::currentIndexChanged, [this](int index) {
        Qt::Alignment alignment = static_cast<Qt::Alignment>(m_alignmentComboBox->itemData(index).toInt());
        auto *document = ui->translationText->document();
        auto option = document->defaultTextOption();
        option.setAlignment(alignment & Qt::AlignHorizontal_Mask);
        document->setDefaultTextOption(option);
    });

    connect(m_marginTop, &QSpinBox::valueChanged, this, &TextOutputWindow::updateMargin);
    connect(m_marginBottom, &QSpinBox::valueChanged, this, &TextOutputWindow::updateMargin);
    connect(m_marginLeft, &QSpinBox::valueChanged, this, &TextOutputWindow::updateMargin);
    connect(m_marginRight, &QSpinBox::valueChanged, this, &TextOutputWindow::updateMargin);

    m_marginTop->setValue(9);
    m_marginBottom->setValue(9);
    m_marginLeft->setValue(9);
    m_marginRight->setValue(9);

    connect(m_opacitySlider, &QSlider::valueChanged, [this](int value) {
        ui->content->setStyleSheet("#content { background-color: rgba(20, 20, 20, " + QString::number(value) + "); }");
    });

    connect(m_showSource, &QCheckBox::stateChanged, this, &TextOutputWindow::updateText);
    connect(m_showOriginalText, &QCheckBox::stateChanged, this, &TextOutputWindow::updateText);
    connect(m_showTranslatorName, &QCheckBox::stateChanged, this, &TextOutputWindow::updateText);
}

bool TextOutputWindow::isOutOfBounds(const QJsonObject& output_window)
{
    int x = output_window["x"].toInt();
    int y = output_window["y"].toInt();
    int width = output_window["width"].toInt();
    int height = output_window["height"].toInt();

    QList<QRect> screens;
    foreach (QScreen *screen, QGuiApplication::screens()) {
        screens.append(screen->geometry());
    }

    QRect rect(x, y, width, height);
    for (const QRect& screen : screens) {
        if (screen.intersects(rect)) {
            return false;
        }
    }
    return true;
}

void TextOutputWindow::loadGeometry()
{
    const QJsonObject geometry = Config::getValue("output_window_geometry").toJsonObject();
    if (!geometry.isEmpty() && !isOutOfBounds(geometry)) {
        setGeometry(geometry["x"].toInt(), geometry["y"].toInt(), geometry["width"].toInt(), geometry["height"].toInt());
    } else {
        QScreen *screen = QApplication::primaryScreen();
        move(screen->geometry().x() + 50, screen->geometry().y() + 50);
    }
}

void TextOutputWindow::loadConfig()
{
    QJsonObject output_window = Config::getValue("output_window").toJsonObject();

    if (output_window.isEmpty()) {
        m_opacitySlider->setValue(255);
        return;
    }

    m_opacitySlider->setValue(output_window["opacity"].toInt());

    QFont font = ui->translationText->font();
    font.setFamily(output_window["font"].toString());
    m_fontComboBox->setCurrentText(output_window["font"].toString());
    ui->translationText->setFont(font);
    m_currentTextColor.setNamedColor(output_window["text_color"].toString());
    ui->translationText->setStyleSheet("background: transparent; color: " + m_currentTextColor.name());
    m_textColorButton->setStyleSheet("background-color: " + m_currentTextColor.name() + "; color: " + (m_currentTextColor.lightness() > 128 ? "black" : "white"));
    m_fontSizeSpinBox->setValue(output_window["font_size"].toInt());
    m_alignmentComboBox->setCurrentIndex(output_window["text_alignment"].toInt());
    m_marginTop->setValue(output_window["margin_top"].toInt());
    m_marginBottom->setValue(output_window["margin_bottom"].toInt());
    m_marginLeft->setValue(output_window["margin_left"].toInt());
    m_marginRight->setValue(output_window["margin_right"].toInt());
    m_historyLimit->setValue(output_window["history_limit"].toInt(10));
    m_showSource->setChecked(output_window["is_show_source_name"].toBool());
    m_showOriginalText->setChecked(output_window["is_show_original_text"].toBool());
    m_showTranslatorName->setChecked(output_window["is_show_translator_name"].toBool());

    // Hook multi-text settings
    m_hookModel->loadConfig(output_window);
}

quint8 TextOutputWindow::uiFlags() const
{
    quint8 flags = 0;
    if (m_speechEnabled) flags |= AT_OVERLAY_UI_SPEECH_ENABLED;
    if (m_speechBusy) flags |= AT_OVERLAY_UI_SPEECH_BUSY;
    if (m_hookActive) flags |= AT_OVERLAY_UI_HOOK_ACTIVE;
    if (m_hookActive && m_speedButtonEligible) flags |= AT_OVERLAY_UI_SPEED_AVAILABLE;
    if (m_hookActive && m_pluginSettingsAvailable) flags |= AT_OVERLAY_UI_PLUGIN_SETTINGS;
    if (m_hookActive && m_pluginHooksAvailable) flags |= AT_OVERLAY_UI_PLUGIN_HOOKS;
    return flags;
}

QStringList TextOutputWindow::history() const
{
    return m_translationHistory;
}

int TextOutputWindow::historyLimit() const
{
    return m_historyLimit->value();
}

void TextOutputWindow::setHistoryLimit(int limit)
{
    m_historyLimit->setValue(limit);
    saveConfig();
}

void TextOutputWindow::copyText()
{
    on_copyButton_clicked();
}

void TextOutputWindow::clearTranslations()
{
    on_clearTranslationsButton_clicked();
}

QStringList TextOutputWindow::currentSources() const
{
    QStringList sources;
    for (const auto &entry : m_translationEntries) {
        if (entry.translatorName.isEmpty() && m_hookModel->isDisplayed(entry.source))
            sources.append(entry.source);
    }
    return sources;
}

void TextOutputWindow::retranslate()
{
    on_retranslateButton_clicked();
}

void TextOutputWindow::saveConfig()
{
    QJsonObject geometry;
    geometry["x"] = x();
    geometry["y"] = y();
    geometry["width"] = width();
    geometry["height"] = height();
    Config::setValue("output_window_geometry", geometry);

    QJsonObject output_window;
    output_window["opacity"] = m_opacitySlider->value();
    QFont font = ui->translationText->font();
    output_window["font"] = m_fontComboBox->currentText();
    output_window["font_size"] = font.pointSize();
    output_window["text_color"] = m_currentTextColor.name();
    output_window["text_alignment"] = m_alignmentComboBox->currentIndex();
    output_window["margin_top"] = m_marginTop->value();
    output_window["margin_bottom"] = m_marginBottom->value();
    output_window["margin_left"] = m_marginLeft->value();
    output_window["margin_right"] = m_marginRight->value();
    output_window["history_limit"] = m_historyLimit->value();
    output_window["is_show_source_name"] = m_showSource->isChecked();
    output_window["is_show_original_text"] = m_showOriginalText->isChecked();
    output_window["is_show_translator_name"] = m_showTranslatorName->isChecked();

    // Hook multi-text settings
    m_hookModel->saveConfig(output_window);

    Config::setValue("output_window", output_window);
    Config::save();
}
