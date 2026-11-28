#pragma once

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QRect>
#include <QString>

// Colours for problems that read well on light and dark themes alike (Qt has no "negative
// text" role; these are close to Breeze's NegativeText and NeutralText).
namespace statuscolors {

// A list drawn on the page's own background has a transparent Base: the Window colour counts.
inline bool isDark(const QPalette& palette) {
    const QColor base = palette.color(QPalette::Base);
    return (base.alpha() > 0 ? base : palette.color(QPalette::Window)).lightness() < 128;
}

// Something that blocks: a missing song.
inline QColor error(const QPalette& palette) {
    return isDark(palette) ? QColor(0xed, 0x6a, 0x6a) : QColor(0xc0, 0x39, 0x2b);
}

// Something to fix, not blocking.
inline QColor warning(const QPalette& palette) {
    return isDark(palette) ? QColor(0xf6, 0xb2, 0x4c) : QColor(0xb3, 0x6b, 0x00);
}

// The small marks beside a problem (not by colour alone), the same wherever it is listed: the
// icon theme's emblem, or (without one: Windows) the glyph drawn in Breeze's colour for it.
enum class Mark { Error, Warning, Note, Passed };

inline QString glyph(Mark mark) {
    return mark == Mark::Error     ? QStringLiteral("✗")
           : mark == Mark::Warning ? QStringLiteral("⚠")
           : mark == Mark::Note    ? QStringLiteral("•")
                                   : QStringLiteral("✓");
}

inline QIcon markIcon(Mark mark) {
    const QString name = mark == Mark::Error     ? QStringLiteral("emblem-error")
                         : mark == Mark::Warning ? QStringLiteral("emblem-warning")
                         : mark == Mark::Note    ? QStringLiteral("emblem-information")
                                                 : QStringLiteral("emblem-ok-symbolic");
    if (QIcon::hasThemeIcon(name))
        return QIcon::fromTheme(name);
    constexpr int size = 16;
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::TextAntialiasing);
    QFont font = painter.font();
    font.setPixelSize(14);
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(mark == Mark::Error     ? QColor(0xda, 0x44, 0x53)
                   : mark == Mark::Warning ? QColor(0xf6, 0x74, 0x00)
                   : mark == Mark::Note    ? QColor(0x3d, 0xae, 0xe9)
                                           : QColor(0x27, 0xae, 0x60));
    painter.drawText(QRect(0, 0, size, size), Qt::AlignCenter, glyph(mark));
    painter.end();
    return QIcon(pixmap);
}

} // namespace statuscolors
