#pragma once

#include <QColor>
#include <QPalette>

// Colours for problems that read well on light and dark themes alike (Qt has no "negative
// text" role; these are close to Breeze's NegativeText and NeutralText).
namespace statuscolors {

inline bool isDark(const QPalette& palette) {
    return palette.color(QPalette::Base).lightness() < 128;
}

// Something that blocks: a missing song.
inline QColor error(const QPalette& palette) {
    return isDark(palette) ? QColor(0xed, 0x6a, 0x6a) : QColor(0xc0, 0x39, 0x2b);
}

// Something to fix, not blocking.
inline QColor warning(const QPalette& palette) {
    return isDark(palette) ? QColor(0xf6, 0xb2, 0x4c) : QColor(0xb3, 0x6b, 0x00);
}

} // namespace statuscolors
