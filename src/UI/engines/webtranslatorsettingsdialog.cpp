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

#include "languagepicker.h"
#include "webtranslatorsettingsdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QDir>
#include "src/utils/config.h"
#include <QVBoxLayout>

#include "src/translations/web/browser/browserdetector.h"

QString WebTranslatorSettingsDialog::appProfilePath()
{
    return QDir(Config::getConfigDirPath()).filePath(QStringLiteral("browser-profile"));
}

WebTranslatorSettingsDialog::WebTranslatorSettingsDialog(
    const WebTranslatorInfo &provider, const QString &browser,
    const QString &profileDirectory, BrowserMode mode, bool showOnCaptcha, const QString &sourceLanguage,
    const QString &targetLanguage, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QString::fromLatin1(provider.name));
    setWindowModality(Qt::WindowModal);

    m_browser = new QComboBox(this);
    m_browser->setEditable(true);
    m_browser->setInsertPolicy(QComboBox::NoInsert);
    m_browser->addItems(BrowserDetector::availableBrowsers());
    m_browser->setEditText(browser);
    m_browser->lineEdit()->setPlaceholderText(tr("Automatically detect browser"));
    auto *browse = new QPushButton(tr("Browse…"), this);
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Select a browser"), m_browser->currentText());
        if (!path.isEmpty()) m_browser->setEditText(path);
    });
    auto *browserRow = new QHBoxLayout;
    browserRow->addWidget(m_browser, 1);
    browserRow->addWidget(browse);

    m_profileDirectory = new QLineEdit(profileDirectory, this);
    m_profileDirectory->setClearButtonEnabled(true);
    m_profileDirectory->setMinimumWidth(fontMetrics().horizontalAdvance(appProfilePath()) + 48);
    m_profileDirectory->setCursorPosition(0);
    m_profileDirectory->setToolTip(tr("Use a separate data folder for translation. Leave it empty for a temporary profile."));
    m_profileDirectory->setPlaceholderText(tr("Temporary browser profile"));
    auto *browseProfile = new QPushButton(tr("Browse…"), this);
    auto *persistent = new QPushButton(tr("Use app profile"), this);
    persistent->setEnabled(profileDirectory != appProfilePath());
    connect(m_profileDirectory, &QLineEdit::textChanged, this, [persistent](const QString &path) {
        persistent->setEnabled(path.trimmed() != appProfilePath());
    });
    connect(browseProfile, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getExistingDirectory(this, tr("Select browser data folder"), m_profileDirectory->text());
        if (!path.isEmpty()) m_profileDirectory->setText(path);
    });
    connect(persistent, &QPushButton::clicked, this, [this] {
        m_profileDirectory->setText(appProfilePath());
    });
    auto *profileRow = new QHBoxLayout;
    profileRow->addWidget(m_profileDirectory, 1);
    profileRow->addWidget(browseProfile);

    m_browserMode = new QComboBox(this);
    m_browserMode->addItem(tr("Minimized"), static_cast<int>(BrowserMode::Minimized));
    m_browserMode->addItem(tr("Visible"), static_cast<int>(BrowserMode::Visible));
    m_browserMode->addItem(tr("Hidden (headless)"), static_cast<int>(BrowserMode::Headless));
    m_browserMode->setCurrentIndex(m_browserMode->findData(static_cast<int>(mode)));
    m_showOnCaptcha = new QCheckBox(tr("Show browser when CAPTCHA is required"), this);
    m_showOnCaptcha->setChecked(showOnCaptcha);

    const auto makePicker = [this, &provider](bool source, const QString &savedCode) {
        auto *picker = LanguagePicker::create(this, tr("Search languages"));
        if (source) picker->addItem(tr("Detect language"), QStringLiteral("auto"));
        for (auto language = provider.begin; language != provider.end; ++language) {
            if (source ? language->source : language->target)
                picker->addItem(QString::fromUtf8(language->name), QString::fromLatin1(language->code));
        }
        QString lookupCode = savedCode.toLower();
        if (provider.normalizeLanguage)
            lookupCode = provider.normalizeLanguage(lookupCode, source);
        int index = picker->findData(lookupCode, Qt::UserRole, Qt::MatchFixedString);
        if (index < 0 && !savedCode.isEmpty()) {
            picker->addItem(savedCode, savedCode);
            index = picker->count() - 1;
        }
        picker->setCurrentIndex(qMax(0, index));
        return picker;
    };
    m_sourceLanguage = makePicker(true, sourceLanguage);
    m_targetLanguage = makePicker(false, targetLanguage);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    LanguagePicker::validateSelection(m_sourceLanguage, m_targetLanguage, buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *shared = new QGroupBox(tr("Shared settings for all web translators"), this);
    auto *browserForm = new QFormLayout(shared);
    browserForm->addRow(tr("Browser"), browserRow);
    browserForm->addRow(tr("Browser data folder"), profileRow);
    browserForm->addRow(QString(), persistent);
    browserForm->setAlignment(persistent, Qt::AlignLeft);
    browserForm->addRow(tr("Browser launch mode"), m_browserMode);
    browserForm->addRow(m_showOnCaptcha);

    auto *languages = new QGroupBox(tr("Languages for %1").arg(windowTitle()), this);
    auto *languageForm = new QFormLayout(languages);
    languageForm->addRow(tr("Source language"), m_sourceLanguage);
    languageForm->addRow(tr("Target language"), m_targetLanguage);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(shared);
    layout->addWidget(languages);
    layout->addWidget(buttons);
}

QString WebTranslatorSettingsDialog::browser() const { return m_browser->currentText().trimmed(); }
QString WebTranslatorSettingsDialog::profileDirectory() const { return m_profileDirectory->text().trimmed(); }
bool WebTranslatorSettingsDialog::showOnCaptcha() const { return m_showOnCaptcha->isChecked(); }
BrowserMode WebTranslatorSettingsDialog::browserMode() const
{
    return static_cast<BrowserMode>(m_browserMode->currentData().toInt());
}

QString WebTranslatorSettingsDialog::sourceLanguage() const
{
    return LanguagePicker::code(m_sourceLanguage);
}

QString WebTranslatorSettingsDialog::targetLanguage() const
{
    return LanguagePicker::code(m_targetLanguage);
}
