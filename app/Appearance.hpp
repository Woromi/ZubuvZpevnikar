#pragma once

#include <QString>

// Light or dark: the app's colours and its icons. Settings → Appearance chooses System (follow the
// desktop), Light or Dark (`ui/colorScheme`: "", "light", "dark"); a change applies at once.
//
// Icons: the app asks for icons by their freedesktop names (QIcon::fromTheme). Where the system has
// no icon theme (Windows, macOS, a bare Linux) the bundled Breeze icons (app/icons/theme,
// zpevnikar-light/-dark) are the theme; with a theme of the desktop's they only fill its gaps. The
// bundled set follows the colours: dark icons on a dark palette.
namespace appearance {

enum class Scheme { System, Light, Dark };

Scheme stored();                 // from the settings
void store(Scheme scheme);       // into the settings
QString key(Scheme scheme);      // "", "light", "dark"
Scheme fromKey(const QString& key);

// Once, after the QApplication exists: the bundled icon theme, the stored scheme, and following
// the desktop's light/dark changes while the scheme is System.
void setUp();
// The scheme now (Settings' OK): colours, style where needed, icons. Widgets follow at once.
void apply(Scheme scheme);

// Whether the application's palette is dark now (its window colour).
bool isDark();

} // namespace appearance
