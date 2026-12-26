/*
    SPDX-FileCopyrightText: 2026 Konsole for Windows contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "WindowsAppearance.h"

#include <KColorScheme>
#include <KColorSchemeManager>
#include <KColorUtils>
#include <KConfigGroup>
#include <KSharedConfig>
#include <kcolorscheme_version.h>

#include <QApplication>
#include <QBrush>
#include <QEvent>
#include <QFile>
#include <QFontDatabase>
#include <QModelIndex>
#include <QWidget>

#include <algorithm>

#include <qt_windows.h>
#include <dwmapi.h>

namespace
{
bool highContrastEnabled()
{
    HIGHCONTRASTW settings{};
    settings.cbSize = sizeof(settings);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(settings), &settings, 0) && (settings.dwFlags & HCF_HIGHCONTRASTON);
}

void loadApplicationFonts()
{
    // Use the same typefaces as plasma-integration without installing fonts
    // system-wide. Only load the specific files distributed with the app.
    const QString directory = QCoreApplication::applicationDirPath() + QStringLiteral("/data/fonts/");
    // FreeType takes narrow paths. For ASCII paths it can open the files
    // directly, avoiding eight persistent copies of the font data in Qt.
    const bool asciiPath = std::all_of(directory.cbegin(), directory.cend(), [](QChar c) {
        return c.unicode() < 0x80;
    });
    for (const auto *family : {"Hack", "NotoSans"}) {
        for (const auto *variant : {"Regular", "Bold", "Italic", "BoldItalic"}) {
            const QString file = directory + QString::fromLatin1(family) + QLatin1Char('-') + QString::fromLatin1(variant) + QStringLiteral(".ttf");
            if (asciiPath && QFontDatabase::addApplicationFont(file) >= 0) {
                continue;
            }
            // Preserve the wide-path fallback for portable installations.
            QFile data(file);
            if (data.open(QIODevice::ReadOnly)) {
                QFontDatabase::addApplicationFontFromData(data.readAll());
            }
        }
    }

    const KConfigGroup general(KSharedConfig::openConfig(), QStringLiteral("General"));
    QFont font = QApplication::font();
    if (QFontDatabase::hasFamily(QStringLiteral("Noto Sans"))) {
        font = QFont(QStringLiteral("Noto Sans"), 10);
        font.setStyleHint(QFont::SansSerif);
    }
    QApplication::setFont(general.readEntry("font", font));
}

void setInitialScheme()
{
    KConfigGroup settings(KSharedConfig::openConfig(), QStringLiteral("UiSettings"));
    // KColorSchemeManager removes the key when "Default" is selected.
    // Record first use separately so choosing the system theme stays effective.
    if (settings.readEntry("WindowsAppearanceInitialized", false)) {
        return;
    }
    if (settings.readEntry("ColorScheme", QString()).isEmpty() && !highContrastEnabled()) {
        auto *manager = KColorSchemeManager::instance();
        const QModelIndex dark = manager->indexForSchemeId(QStringLiteral("BreezeDark"));
        if (!dark.isValid()) {
            return;
        }
        manager->setAutosaveChanges(true);
        manager->activateScheme(dark);
    }
    settings.writeEntry("WindowsAppearanceInitialized", true);
    settings.sync();
}

COLORREF nativeColor(const QColor &color)
{
    return RGB(color.red(), color.green(), color.blue());
}

// Keep the real Windows title bar, snap layouts, system menu and resize
// borders. Let DWM draw them in the colors of the selected KDE header.
class WindowFrameColors final : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *target, QEvent *event) override
    {
        switch (event->type()) {
        case QEvent::WinIdChange:
        case QEvent::Show:
        case QEvent::PaletteChange:
        case QEvent::ThemeChange:
        case QEvent::WindowActivate:
        case QEvent::WindowDeactivate:
            break;
        default:
            return false;
        }

        auto *widget = qobject_cast<QWidget *>(target);
        if (!widget || !widget->isWindow() || !widget->internalWinId() || widget->windowFlags().testFlag(Qt::FramelessWindowHint)) {
            return false;
        }
        if (widget->windowType() != Qt::Window && widget->windowType() != Qt::Dialog && widget->windowType() != Qt::Tool) {
            return false;
        }
        const bool active = event->type() == QEvent::WindowActivate || (event->type() != QEvent::WindowDeactivate && widget->isActiveWindow());
        apply(reinterpret_cast<HWND>(widget->internalWinId()), widget->palette(), active ? QPalette::Active : QPalette::Inactive);
        return false;
    }

private:
    void apply(HWND hwnd, const QPalette &palette, QPalette::ColorGroup state)
    {
        BOOL dark = FALSE;
        COLORREF caption = DWMWA_COLOR_DEFAULT;
        COLORREF text = DWMWA_COLOR_DEFAULT;
        COLORREF border = DWMWA_COLOR_DEFAULT;
        if (!highContrastEnabled()) {
            QColor background = palette.color(state, QPalette::Window);
            QColor foreground = palette.color(state, QPalette::WindowText);
            const QString path = qApp->property("KDE_COLOR_SCHEME_PATH").toString();
            if (path != m_schemePath) {
                m_schemePath = path;
                m_scheme = path.isEmpty() ? KSharedConfigPtr{} : KSharedConfig::openConfig(path);
            }
            if (m_scheme && KColorScheme::isColorSetSupported(m_scheme, KColorScheme::Header)) {
                const KColorScheme header(state, KColorScheme::Header, m_scheme);
                background = header.background().color();
                foreground = header.foreground().color();
            }
            dark = background.lightness() < foreground.lightness() ? TRUE : FALSE;
            caption = nativeColor(background);
            text = nativeColor(foreground);
#if KCOLORSCHEME_VERSION >= QT_VERSION_CHECK(6, 20, 0)
            const qreal contrast = KColorScheme::frameContrast(m_scheme);
#else
            constexpr qreal contrast = 0.2;
#endif
            border = nativeColor(KColorUtils::mix(background, palette.color(state, QPalette::Text), contrast));
        }
        DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
        DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR, &text, sizeof(text));
        DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof(border));
    }

    QString m_schemePath;
    KSharedConfigPtr m_scheme;
};
}

void Konsole::WindowsAppearance::initialize(QApplication &app)
{
    loadApplicationFonts();
    setInitialScheme();
    app.installEventFilter(new WindowFrameColors(&app));
}
