#include "DrumKitWidget.hpp"

#include "ScoreInputBar.hpp"

#include <QEvent>
#include <QFontMetricsF>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>
#include <algorithm>
#include <array>

namespace {

// The kit is laid out on a canvas this big; the width follows the widget (within limits).
constexpr double canvasWidth = 558;
constexpr double canvasHeight = 172;
constexpr double minScale = 0.72;
constexpr double maxScale = 1.25;

enum class Look { Cymbal, Drum, Head, Pad };

struct Layout {
    std::string_view name;
    Look look;
    double x, y, w, h; // the bounding box on the canvas
};

// Back to front: a later one lies over an earlier one.
constexpr auto layouts = std::to_array<Layout>({
    {"cymc", Look::Cymbal, 118, 4, 112, 26},
    {"cymr", Look::Cymbal, 412, 30, 132, 28},
    {"rb", Look::Pad, 446, 6, 64, 22},
    {"hho", Look::Cymbal, 14, 34, 112, 24},
    {"hh", Look::Cymbal, 14, 68, 112, 24},
    {"hhp", Look::Pad, 26, 142, 88, 24},
    {"bd", Look::Head, 262, 66, 116, 102},
    {"tomh", Look::Drum, 236, 12, 80, 50},
    {"tommh", Look::Drum, 324, 12, 80, 50},
    {"sn", Look::Drum, 148, 76, 100, 46},
    {"ss", Look::Pad, 154, 142, 88, 24},
    {"tomfl", Look::Drum, 392, 84, 104, 82},
});

const Layout* layoutOf(std::string_view name) {
    const auto it = std::ranges::find(layouts, name, &Layout::name);
    return it == layouts.end() ? nullptr : &*it;
}

QString pieceText(std::string_view name) {
    if (name == "bd")
        return DrumKitWidget::tr("Kick", "bass drum");
    if (name == "sn")
        return DrumKitWidget::tr("Snare");
    if (name == "ss")
        return DrumKitWidget::tr("Side stick", "a click on the snare's rim");
    if (name == "tomh")
        return DrumKitWidget::tr("High tom");
    if (name == "tommh")
        return DrumKitWidget::tr("Mid tom");
    if (name == "tomfl")
        return DrumKitWidget::tr("Floor tom");
    if (name == "hh")
        return DrumKitWidget::tr("Hi-hat closed");
    if (name == "hho")
        return DrumKitWidget::tr("Hi-hat open");
    if (name == "hhp")
        return DrumKitWidget::tr("Hi-hat pedal");
    if (name == "cymc")
        return DrumKitWidget::tr("Crash", "cymbal");
    if (name == "cymr")
        return DrumKitWidget::tr("Ride", "cymbal");
    if (name == "rb")
        return DrumKitWidget::tr("Bell", "of the ride cymbal");
    return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

} // namespace

DrumKitWidget::DrumKitWidget(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void DrumKitWidget::setMarked(const Names& marked) {
    if (marked == marked_)
        return;
    marked_ = marked;
    update();
}

void DrumKitWidget::setStaged(const Names& names) {
    // In the kit's order; names the kit does not have are none of its pieces.
    Names sorted;
    for (const auto& piece : zub::drums::kit())
        if (std::ranges::find(names, piece.name) != names.end())
            sorted.push_back(piece.name);
    if (sorted == staged_)
        return;
    staged_ = std::move(sorted);
    update();
    emit stagedChanged();
}

void DrumKitWidget::toggleStaged(std::string_view name) {
    if (std::ranges::find(staged_, name) == staged_.end()) {
        stage(name);
        return;
    }
    Names names = staged_;
    std::erase(names, name);
    setStaged(names);
}

void DrumKitWidget::stage(std::string_view name) {
    const auto* piece = zub::drums::findPiece(name);
    if (!piece)
        return;
    Names names = staged_;
    std::erase_if(names, [piece](std::string_view other) {
        return piece->group != 0 && zub::drums::findPiece(other)->group == piece->group;
    });
    names.push_back(piece->name);
    setStaged(names);
}

QSize DrumKitWidget::sizeHint() const {
    return {static_cast<int>(canvasWidth), static_cast<int>(canvasHeight)};
}

QSize DrumKitWidget::minimumSizeHint() const {
    return {static_cast<int>(canvasWidth * minScale), static_cast<int>(canvasHeight)};
}

QPainterPath DrumKitWidget::shapeOf(std::string_view name) const {
    QPainterPath path;
    const Layout* layout = layoutOf(name);
    if (!layout)
        return path;
    // Only the width is scaled: the height is fixed, like the fretboard's.
    const double scale = std::clamp(width() / canvasWidth, minScale, maxScale);
    const double left = std::max(0.0, (width() - canvasWidth * scale) / 2);
    const QRectF box(left + layout->x * scale, layout->y, layout->w * scale, layout->h);
    switch (layout->look) {
    case Look::Cymbal:
    case Look::Head:
        path.addEllipse(box);
        break;
    case Look::Drum:
        path.addRoundedRect(box, 10, 10);
        break;
    case Look::Pad:
        path.addRoundedRect(box, box.height() / 2, box.height() / 2);
        break;
    }
    return path;
}

std::string_view DrumKitWidget::pieceAt(const QPoint& point) const {
    for (auto it = layouts.rbegin(); it != layouts.rend(); ++it)
        if (shapeOf(it->name).contains(QPointF(point)))
            return it->name;
    return {};
}

QPoint DrumKitWidget::pieceCenter(std::string_view name) const {
    return shapeOf(name).boundingRect().center().toPoint();
}

void DrumKitWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor ink = palette().color(QPalette::WindowText);
    const QColor accent = palette().color(QPalette::Highlight);
    const QColor shell = palette().color(QPalette::AlternateBase);
    QColor line = ink;
    line.setAlphaF(0.6f);
    QColor faint = ink;
    faint.setAlphaF(0.35f);
    QColor brass(212, 175, 55); // a cymbal, light and dark
    brass.setAlphaF(0.35f);

    // The stands, behind everything: hi-hat, crash, ride.
    const auto stand = [&](std::string_view top, double bottom) {
        const QRectF box = shapeOf(top).boundingRect();
        p.setPen(QPen(faint, 3));
        p.drawLine(QPointF(box.center().x(), box.center().y()), QPointF(box.center().x(), bottom));
    };
    stand("hho", canvasHeight - 30);
    stand("cymc", shapeOf("sn").boundingRect().center().y()); // both end behind a drum
    stand("cymr", shapeOf("tomfl").boundingRect().center().y());

    for (const Layout& layout : layouts) {
        const QPainterPath path = shapeOf(layout.name);
        const QRectF box = path.boundingRect();
        const bool staged = std::ranges::find(staged_, layout.name) != staged_.end();
        const bool marked = std::ranges::find(marked_, layout.name) != marked_.end();
        p.setPen(marked ? QPen(ink, 3) : QPen(line, 1.2));
        // Opaque under the tints: what lies behind must not shine through.
        p.setBrush(palette().color(QPalette::Window));
        p.drawPath(path);
        p.setBrush(staged ? accent : layout.look == Look::Cymbal ? brass : shell);
        p.drawPath(path);
        if (layout.look == Look::Drum) { // the rim under the drum head
            p.setPen(QPen(staged ? palette().color(QPalette::HighlightedText) : faint, 1.2));
            p.drawLine(QPointF(box.left() + 2, box.top() + 11),
                       QPointF(box.right() - 2, box.top() + 11));
        }
        if (layout.name == hover_ && !staged) {
            QColor glow = accent;
            glow.setAlphaF(0.3f);
            p.setPen(QPen(accent, 1.5));
            p.setBrush(glow);
            p.drawPath(path);
        }

        // The name, in a smaller font where it does not fit.
        const QString text = pieceText(layout.name);
        QFont small = font();
        const double room = box.width() - (layout.look == Look::Cymbal ? 14 : 8);
        double size = std::max(6.5, small.pointSizeF() * 0.9);
        small.setPointSizeF(size);
        while (size > 6.5 && QFontMetricsF(small).horizontalAdvance(text) > room) {
            size -= 0.5;
            small.setPointSizeF(size);
        }
        p.setFont(small);
        p.setPen(staged ? palette().color(QPalette::HighlightedText) : ink);
        const QRectF label = layout.look == Look::Drum ? box.adjusted(0, 11, 0, 0) : box;
        p.drawText(label, Qt::AlignCenter,
                   QFontMetricsF(small).elidedText(text, Qt::ElideRight, room));
    }
}

void DrumKitWidget::mouseMoveEvent(QMouseEvent* event) {
    const std::string_view piece = pieceAt(event->position().toPoint());
    if (piece != hover_) {
        hover_ = piece;
        update();
    }
}

void DrumKitWidget::leaveEvent(QEvent*) {
    hover_ = {};
    update();
}

void DrumKitWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton)
        return;
    const std::string_view piece = pieceAt(event->position().toPoint());
    if (piece.empty())
        return;
    toggleStaged(piece);
    // Every click sounds, also one that unstages: the sound answers the click.
    emit pieceClicked(zub::drums::findPiece(piece)->key);
}

void DrumKitWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton)
        return;
    const std::string_view piece = pieceAt(event->position().toPoint());
    if (piece.empty())
        return;
    stage(piece);
    emit insertRequested();
}

void DrumKitWidget::setKeyHints(const QString& insertKey, const QString& clearKey) {
    insertKey_ = insertKey;
    clearKey_ = clearKey;
}

bool DrumKitWidget::event(QEvent* event) {
    if (event->type() == QEvent::ToolTip) {
        const auto* help = static_cast<QHelpEvent*>(event);
        if (const std::string_view piece = pieceAt(help->pos()); !piece.empty())
            QToolTip::showText(
                help->globalPos(),
                tr("%1 (%2): click stages it, together with others as one chord; double-click "
                   "inserts everything staged. Insert: %3, Clear: %4.")
                    .arg(pieceText(piece),
                         QString::fromUtf8(piece.data(), static_cast<qsizetype>(piece.size())),
                         insertKey_, clearKey_),
                this);
        else
            QToolTip::hideText();
        return true;
    }
    return QWidget::event(event);
}

void DrumKitWidget::keyPressEvent(QKeyEvent* event) {
    if (ScoreInputBar::isInputKey(event)) {
        event->accept();
        emit inputKey(event->text());
        return;
    }
    QWidget::keyPressEvent(event);
}
