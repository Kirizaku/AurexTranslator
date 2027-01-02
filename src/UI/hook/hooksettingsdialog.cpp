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

#include "hooksettingsdialog.h"
#include <QPushButton>
#include <QLabel>
#include "src/UI/widgets/processpickerwidget.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>

HookSettingsDialog::HookSettingsDialog(HookMode currentMode,
                                       const QMap<QString, QString> &gameAppList,
                                       const QMap<QString, QString> &engineList,
                                       QString &currentGameAppPlugin,
                                       QString &currentEnginePlugin,
                                       const QString &engineProcess,
                                       const QJsonObject &gameProcesses,
                                       QWidget *parent) : QDialog(parent), m_gameProcesses(gameProcesses), m_engineProcess(engineProcess)
{
    setWindowTitle("HOOK");
    resize(560, 540);

    m_gameAppRadio = new QRadioButton(tr("Game / Application"), this);
    m_engineRadio = new QRadioButton(tr("Engine"), this);
    m_gameAppRadio->setChecked(true);

    QHBoxLayout *radioLayout = new QHBoxLayout;
    radioLayout->addWidget(m_gameAppRadio);
    radioLayout->addWidget(m_engineRadio);
    radioLayout->addStretch();

    connect(m_engineRadio, &QRadioButton::toggled, this, &HookSettingsDialog::onModeChanged);

    m_gameListComboBox = new QComboBox(this);
    m_gameListComboBox->addItem(tr("— Select game/app —"), QString());
    for (auto it = gameAppList.constBegin(); it != gameAppList.constEnd(); ++it) {
        const QString displayText = QString("%1 (%2)").arg(it.value(), it.key());
        m_gameListComboBox->addItem(displayText, it.key());
    }
    const int currentGameAppPluginIndex = m_gameListComboBox->findData(currentGameAppPlugin);
    if (currentGameAppPluginIndex >= 0)
        m_gameListComboBox->setCurrentIndex(currentGameAppPluginIndex);

    m_targetForm = new QFormLayout;
    m_targetForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_targetForm->addRow(tr("Target:"), m_gameListComboBox);

    m_processMode = new QComboBox(this);
    m_processMode->addItem(tr("Automatic"));
    m_processMode->addItem(tr("Manual"));
    m_targetForm->addRow(tr("Process"), m_processMode);

    // Engine
    m_engineComboBox = new QComboBox(this);
    m_engineComboBox->addItem(tr("— Select engine —"), QString());

    for (auto it = engineList.constBegin(); it != engineList.constEnd(); ++it) {
        const QString displayText = QString("%1 (%2)").arg(it.value(), it.key());
        m_engineComboBox->addItem(displayText, it.key());
    }
    const int currentEnginePluginIndex = m_engineComboBox->findData(currentEnginePlugin);
    if (currentEnginePluginIndex >= 0)
        m_engineComboBox->setCurrentIndex(currentEnginePluginIndex);

    m_targetForm->addRow(tr("Engine:"), m_engineComboBox);

    m_processBox = new QGroupBox(tr("Process"), this);
    m_selectedName = new QLabel(m_processBox);
    m_selectedName->setTextFormat(Qt::PlainText);
    m_processPicker = new ProcessPickerWidget(m_processBox);
    auto *processLayout = new QVBoxLayout(m_processBox);
    processLayout->addWidget(m_selectedName);
    processLayout->addWidget(m_processPicker, 1);

    auto *buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_okButton = buttonBox->button(QDialogButtonBox::Ok);

    connect(m_engineComboBox, &QComboBox::currentIndexChanged, this, &HookSettingsDialog::updateProcessPicker);
    connect(m_gameListComboBox, &QComboBox::currentIndexChanged, this, [this]() {
        m_processMode->setCurrentIndex(m_gameProcesses.value(getCurrentGameAppPlugin()).toString().isEmpty() ? 0 : 1);
        updateProcessPicker();
    });
    connect(m_processMode, &QComboBox::activated, this, [this](int index) {
        if (index == 0)
            m_gameProcesses.remove(getCurrentGameAppPlugin());
        updateProcessPicker();
    });
    connect(m_processPicker, &ProcessPickerWidget::selectionChanged, this, [this]() {
        const QString name = m_processPicker->selectedProcessName();
        if (name.isEmpty() || !m_processBox->isEnabled()) return;
        if (m_engineRadio->isChecked())
            m_engineProcess = name;
        else
            m_gameProcesses.insert(getCurrentGameAppPlugin(), name);

        m_selectedName->setText(name);
        m_selectedName->show();
        m_okButton->setEnabled(true);
    });
    m_processMode->setCurrentIndex(m_gameProcesses.value(getCurrentGameAppPlugin()).toString().isEmpty() ? 0 : 1);
    if (currentMode == EngineMode)
        m_engineRadio->setChecked(true);

    connect(buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // Main layout
    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->addLayout(radioLayout);

    mainLayout->addLayout(m_targetForm);
    mainLayout->addWidget(m_processBox, 1);
#ifdef Q_OS_LINUX
    m_ptraceLabel = new QLabel(tr("Injection will ask for a password every time. To turn the prompt off, click \"Allow without password\" and enter your password once."), this);
    m_ptraceLabel->setWordWrap(true);
    m_ptraceLabel->hide();
    mainLayout->addWidget(m_ptraceLabel);

    m_ptraceButton = new QPushButton(tr("Allow without password"), this);
    m_ptraceButton->hide();
    connect(m_ptraceButton, &QPushButton::clicked, this, &HookSettingsDialog::ptraceGrantRequested);
#endif

    QHBoxLayout *bottomLayout = new QHBoxLayout;
#ifdef Q_OS_LINUX
    bottomLayout->addWidget(m_ptraceButton);
#endif
    bottomLayout->addStretch();
    bottomLayout->addWidget(buttonBox);
    mainLayout->addLayout(bottomLayout);
    setLayout(mainLayout);

    onModeChanged();
}

HookSettingsDialog::~HookSettingsDialog() {}

#ifdef Q_OS_LINUX
void HookSettingsDialog::setPtraceStatus(const QString &status)
{
    const bool missing = status == QLatin1String("missing");
    m_ptraceLabel->setVisible(missing);
    m_ptraceButton->setVisible(missing);
}
#endif

HookSettingsDialog::HookMode HookSettingsDialog::getCurrentMode() const
{
    return m_engineRadio->isChecked() ? EngineMode : GameAppMode;
}

QString HookSettingsDialog::getCurrentGameAppPlugin() const
{
    return m_gameListComboBox->currentData().toString();
}

QString HookSettingsDialog::getSelectedEngine() const
{
    return m_engineComboBox->currentData().toString();
}

QString HookSettingsDialog::getSelectedProcessName() const
{
    return m_engineProcess;
}

void HookSettingsDialog::setEngineList(const QStringList &engines, const QString &current)
{
    m_engineComboBox->blockSignals(true);
    m_engineComboBox->clear();
    m_engineComboBox->addItem(tr("— Select engine —"), QString());
    for (const QString &e : engines)
        m_engineComboBox->addItem(e, e);

    if (!current.isEmpty()) {
        const int idx = m_engineComboBox->findData(current);
        if (idx >= 0)
            m_engineComboBox->setCurrentIndex(idx);
    }
    m_engineComboBox->blockSignals(false);
    updateProcessPicker();
}

void HookSettingsDialog::onModeChanged()
{
    const bool engine = m_engineRadio->isChecked();
    const auto setRowVisible = [this](QWidget *field, bool visible) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 4, 0)
        m_targetForm->setRowVisible(field, visible);
#else
        if (auto *label = m_targetForm->labelForField(field))
            label->setVisible(visible);
        field->setVisible(visible);
#endif
    };
    setRowVisible(m_gameListComboBox, !engine);
    setRowVisible(m_processMode, !engine);
    setRowVisible(m_engineComboBox, engine);
    updateProcessPicker();
}

void HookSettingsDialog::updateProcessPicker()
{
    const bool engine = m_engineRadio->isChecked();
    const QString plugin = getCurrentGameAppPlugin();
    const bool manual = m_processMode->currentIndex() == 1;
    const bool enabled = engine ? !getSelectedEngine().isEmpty() : !plugin.isEmpty() && manual;
    const QString name = engine ? m_engineProcess : m_gameProcesses.value(plugin).toString();

    m_processMode->setEnabled(!plugin.isEmpty());
    m_processBox->setEnabled(enabled);
    m_selectedName->setText(name);
    m_selectedName->setVisible(!name.isEmpty());
    m_okButton->setEnabled(engine || !manual || !name.isEmpty());
    m_processPicker->clearSelection();
    if (enabled && !m_processesLoaded) {
        m_processPicker->refresh();
        m_processesLoaded = true;
    }
}
