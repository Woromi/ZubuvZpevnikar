#include "Appearance.hpp"

#include <QApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QPalette>
#include <QSettings>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleHints>

namespace appearance {

namespace {

const auto schemeKey = QStringLiteral("ui/colorScheme");
const auto lightTheme = QStringLiteral("zpevnikar-light");
const auto darkTheme = QStringLiteral("zpevnikar-dark");

Scheme current = Scheme::System;
QString originalStyle;     // the style the app started with (restored when nothing is forced)
bool forced = false;       // a palette of our own is set (the platform could not do the scheme)
bool bundledIcons = false; // the bundled set is the icon theme (not just the fallback)

bool paletteIsDark(const QPalette& palette) {
    return palette.color(QPalette::Window).lightness() < 128;
}

// Fusion's palettes for a forced scheme: the platform could not switch, or its style cannot draw
// dark (Windows' classic style).
QPalette fusionPalette(bool dark) {
    if (!dark)
        return QStyleFactory::create(QStringLiteral("Fusion"))->standardPalette();
    QPalette p;
    const QColor window(45, 45, 48);
    const QColor base(30, 30, 32);
    const QColor text(232, 232, 232);
    const QColor disabled(130, 130, 130);
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, window);
    p.setColor(QPalette::ToolTipBase, window);
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::PlaceholderText, disabled);
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Button, window);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::BrightText, Qt::red);
    p.setColor(QPalette::Link, QColor(61, 174, 233));
    p.setColor(QPalette::Highlight, QColor(61, 174, 233));
    p.setColor(QPalette::HighlightedText, QColor(20, 20, 20));
    p.setColor(QPalette::Light, window.lighter(130));
    p.setColor(QPalette::Midlight, window.lighter(115));
    p.setColor(QPalette::Mid, window.darker(120));
    p.setColor(QPalette::Dark, window.darker(150));
    p.setColor(QPalette::Shadow, Qt::black);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, disabled);
    return p;
}

void updateIcons() {
    const QString theme = isDark() ? darkTheme : lightTheme;
    if (bundledIcons)
        QIcon::setThemeName(theme);
    QIcon::setFallbackThemeName(theme);
}

} // namespace

QString key(Scheme scheme) {
    switch (scheme) {
    case Scheme::Light:
        return QStringLiteral("light");
    case Scheme::Dark:
        return QStringLiteral("dark");
    case Scheme::System:
        break;
    }
    return {};
}

Scheme fromKey(const QString& value) {
    if (value == QStringLiteral("light"))
        return Scheme::Light;
    if (value == QStringLiteral("dark"))
        return Scheme::Dark;
    return Scheme::System;
}

Scheme stored() {
    return fromKey(QSettings{}.value(schemeKey).toString());
}

void store(Scheme scheme) {
    QSettings{}.setValue(schemeKey, key(scheme));
}

bool isDark() {
    return paletteIsDark(QGuiApplication::palette());
}

void apply(Scheme scheme) {
    current = scheme;
    if (originalStyle.isEmpty() && QApplication::style())
        originalStyle = QApplication::style()->name();
    // Undo what an earlier choice forced, then ask the platform.
    if (forced) {
        QApplication::setStyle(originalStyle);
        QApplication::setPalette(QPalette()); // the platform's palette again
        forced = false;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    QGuiApplication::styleHints()->setColorScheme(scheme == Scheme::Dark    ? Qt::ColorScheme::Dark
                                                  : scheme == Scheme::Light ? Qt::ColorScheme::Light
                                                                            : Qt::ColorScheme::Unknown);
#endif
    const bool wantDark =
        scheme == Scheme::Dark ||
        (scheme == Scheme::System &&
         QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
    // Windows' classic style draws light controls whatever the palette says; a platform that
    // cannot switch (or a desktop that keeps its own colours) gets Fusion with our palette.
    const bool classicWindows =
        QApplication::style()->name().compare(QStringLiteral("windowsvista"), Qt::CaseInsensitive) == 0;
    if ((scheme != Scheme::System && paletteIsDark(QApplication::palette()) != wantDark) ||
        (wantDark && classicWindows)) {
        QApplication::setStyle(QStringLiteral("Fusion"));
        QApplication::setPalette(fusionPalette(wantDark));
        forced = true;
    }
    updateIcons();
}

void setUp() {
    // The bundled themes (resources of the app) next to the system's.
    QStringList paths = QIcon::themeSearchPaths();
    if (!paths.contains(QStringLiteral(":/icontheme")))
        paths.append(QStringLiteral(":/icontheme"));
    QIcon::setThemeSearchPaths(paths);
    const QString system = QIcon::themeName();
    bundledIcons = system.isEmpty() || system == QStringLiteral("hicolor");
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    bundledIcons = true; // their own "themes" are no freedesktop icon themes
#endif
    apply(stored());
    // The desktop switching light and dark while the app follows it.
    QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, qApp, [] {
        if (current == Scheme::System)
            apply(Scheme::System);
        else
            updateIcons();
    });
}

} // namespace appearance
