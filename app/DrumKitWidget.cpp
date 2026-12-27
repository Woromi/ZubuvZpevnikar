#include "DrumKitWidget.hpp"

#include "ScoreInputBar.hpp"

#include <QEvent>
#include <QFontMetricsF>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QRadialGradient>
#include <QToolTip>
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace {

// The kit is laid out on a canvas this big; the width follows the widget (within limits).
constexpr double canvasWidth = 558;
constexpr double canvasHeight = 190;
constexpr double minScale = 0.72;
constexpr double maxScale = 1.25;

enum class Look { Cymbal, OpenHat, ClosedHat, Bell, Drum, Kick, Pedal, Stick };

struct Layout {
    std::string_view name;
    Look look;
    double x, y, w, h; // the bounding box on the canvas
};

// Back to front: a later one lies over an earlier one.
constexpr auto layouts = std::to_array<Layout>({
    {"cymc", Look::Cymbal, 116, 6, 118, 30},
    {"cymr", Look::Cymbal, 408, 38, 140, 30},
    {"rb", Look::Bell, 446, 20, 64, 26},
    {"hho", Look::OpenHat, 12, 26, 116, 36},
    {"hh", Look::ClosedHat, 12, 78, 116, 28},
    {"hhp", Look::Pedal, 26, 156, 88, 28},
    {"bd", Look::Kick, 246, 72, 122, 112},
    {"tomh", Look::Drum, 238, 12, 82, 58},
    {"tommh", Look::Drum, 326, 12, 82, 58},
    {"sn", Look::Drum, 138, 86, 104, 50},
    {"ss", Look::Stick, 134, 160, 108, 22},
    {"tomfl", Look::Drum, 388, 92, 108, 88},
});

// The kit has the colours of real drums in the light and the dark appearance.
const QColor shellColor(142, 32, 44);
const QColor brassColor(214, 176, 84);
const QColor chromeColor(198, 202, 208);
const QColor headColor(246, 243, 234);
const QColor woodColor(222, 184, 130);
const QColor steelColor(92, 98, 108);

// How deep the ellipse of a drum's head looks.
double headDepth(const QRectF& box) {
    return std::min(20.0, box.height() * 0.4);
}

bool isMetal(Look look) {
    return look == Look::Cymbal || look == Look::OpenHat || look == Look::ClosedHat ||
           look == Look::Bell;
}

// Light falling from the left on something round.
QLinearGradient rounded(const QRectF& box, const QColor& color) {
    QLinearGradient g(box.topLeft(), box.topRight());
    g.setColorAt(0, color.darker(135));
    g.setColorAt(0.28, color.lighter(125));
    g.setColorAt(0.6, color);
    g.setColorAt(1, color.darker(150));
    return g;
}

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
    case Look::Kick:
        path.addEllipse(box);
        break;
    case Look::OpenHat: // the lower cymbal shows under the upper one
    case Look::ClosedHat: {
        const double thick = 22;
        path.addEllipse(QRectF(box.left(), box.bottom() - thick, box.width(), thick));
        QPainterPath upper;
        upper.addEllipse(QRectF(box.left(), box.top(), box.width(), thick));
        path = path.united(upper);
        break;
    }
    case Look::Bell: // the upper half of an ellipse
        path.moveTo(box.bottomLeft());
        path.arcTo(QRectF(box.left(), box.top(), box.width(), box.height() * 2), 180, -180);
        path.closeSubpath();
        break;
    case Look::Drum: {
        const double depth = headDepth(box);
        path.moveTo(box.left(), box.top() + depth / 2);
        path.arcTo(QRectF(box.left(), box.top(), box.width(), depth), 180, -180);
        path.arcTo(QRectF(box.left(), box.bottom() - depth, box.width(), depth), 0, -180);
        path.closeSubpath();
        break;
    }
    case Look::Pedal: { // a footboard seen from the front
        const double in = box.width() * 0.1;
        path.addPolygon(
            QPolygonF({QPointF(box.left() + in, box.top()), QPointF(box.right() - in, box.top()),
                       box.bottomRight(), box.bottomLeft()}));
        path.closeSubpath();
        break;
    }
    case Look::Stick: { // its tip on the right
        const double middle = box.center().y();
        const double taper = box.right() - box.width() * 0.3;
        path.addRoundedRect(QRectF(box.left(), box.top(), box.width() * 0.7 + 6, box.height()), 8,
                            8);
        QPainterPath neck;
        neck.moveTo(taper - 2, box.top());
        neck.lineTo(box.right() - 7, middle - 3);
        neck.lineTo(box.right() - 7, middle + 3);
        neck.lineTo(taper - 2, box.bottom());
        neck.closeSubpath();
        QPainterPath body;
        body.addRect(QRectF(box.left(), box.top(), box.width() * 0.7, box.height()));
        path = path.intersected(body);
        QPainterPath bead;
        bead.addEllipse(QPointF(box.right() - 5, middle), 5, 4.5);
        path = path.united(neck).united(bead);
        break;
    }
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
    const QColor accentText = palette().color(QPalette::HighlightedText);
    QColor outline = ink;
    outline.setAlphaF(0.55f);

    // What the kit stands on, behind everything.
    const auto boxOf = [this](std::string_view name) { return shapeOf(name).boundingRect(); };
    const auto rod = [&p](const QPointF& from, const QPointF& to, double width) {
        p.setPen(QPen(steelColor, width, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(from, to);
        p.setPen(QPen(chromeColor, width / 3, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(from, to);
    };
    constexpr double floor = canvasHeight - 5;
    const auto stand = [&](double x, double top, double spread) {
        rod({x, top}, {x, floor - 16}, 4);
        rod({x, floor - 20}, {x - spread, floor}, 3);
        rod({x, floor - 20}, {x + spread, floor}, 3);
    };
    stand(boxOf("cymc").center().x(), boxOf("cymc").center().y(), 30);
    stand(boxOf("cymr").center().x(), boxOf("cymr").center().y(), 30);
    stand(boxOf("sn").center().x(), boxOf("sn").bottom() - 8, 26);
    const QRectF hat = boxOf("hho");
    rod({hat.center().x(), hat.top() - 12}, {hat.center().x(), boxOf("hhp").top() + 4}, 4);
    const QRectF kick = boxOf("bd");
    rod({kick.left() + 14, kick.center().y() + 26}, {kick.left() - 4, floor}, 4);
    rod({kick.right() - 14, kick.center().y() + 26}, {kick.right() + 4, floor}, 4);
    for (const char* tom : {"tomh", "tommh"}) // both hang on the kick
        rod(boxOf(tom).center(), {kick.center().x(), kick.top() + 12}, 5);
    const QRectF floorTom = boxOf("tomfl");
    for (const double at : {0.06, 0.94}) {
        const double x = floorTom.left() + floorTom.width() * at;
        rod({x, floorTom.center().y()}, {x, floor + 2}, 4);
    }

    for (const Layout& layout : layouts) {
        const QPainterPath path = shapeOf(layout.name);
        const QRectF box = path.boundingRect();
        const bool staged = std::ranges::find(staged_, layout.name) != staged_.end();
        const bool marked = std::ranges::find(marked_, layout.name) != marked_.end();
        const auto color = [&](const QColor& own) { return staged ? accent : own; };
        const QPen edge(outline, 1.2);
        QColor text = staged ? accentText : QColor(40, 32, 16);
        QRectF label = box;
        double margin = 14;

        p.setPen(edge);
        if (isMetal(layout.look)) {
            const QColor metal = color(brassColor);
            // Light spreads over a cymbal from its middle like the blades of a fan.
            QLinearGradient shine(box.topLeft(), box.topRight());
            shine.setColorAt(0, metal.darker(118));
            shine.setColorAt(0.2, metal.lighter(118));
            shine.setColorAt(0.4, metal);
            shine.setColorAt(0.65, metal.lighter(112));
            shine.setColorAt(1, metal.darker(125));
            if (layout.look == Look::OpenHat || layout.look == Look::ClosedHat) {
                constexpr double thick = 22;
                p.setBrush(metal.darker(145));
                p.drawEllipse(QRectF(box.left(), box.bottom() - thick, box.width(), thick));
                label.setHeight(thick);
            }
            p.setBrush(shine);
            if (layout.look == Look::Bell)
                p.drawPath(path);
            else
                p.drawEllipse(label);
            // The grooves.
            QColor groove = metal.darker(170);
            groove.setAlphaF(0.35f);
            p.setPen(QPen(groove, 0.8));
            p.setBrush(Qt::NoBrush);
            if (layout.look != Look::Bell)
                for (const double part : {0.06, 0.12, 0.18})
                    p.drawEllipse(label.adjusted(label.width() * part, label.height() * part,
                                                 -label.width() * part, -label.height() * part));
            if (layout.look == Look::Bell)
                label.adjust(0, 4, 0, 0);
            else if (layout.name == "cymr")
                label.adjust(0, 10, 0, 0); // below its bell
        } else if (layout.look == Look::Drum) {
            const double depth = headDepth(box);
            const QColor shell = color(shellColor);
            p.setBrush(rounded(box, shell));
            p.drawPath(path);
            // The lugs that hold the hoops, beside the name.
            p.setPen(Qt::NoPen);
            p.setBrush(chromeColor);
            for (const double at : {0.09, 0.91}) {
                const double x = box.left() + box.width() * at;
                p.drawRoundedRect(QRectF(x - 2, box.top() + depth, 4, box.height() - depth * 1.6),
                                  2, 2);
            }
            // The lower hoop, then the head in the upper one.
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(chromeColor.darker(115), 3));
            const QRectF bottom(box.left() + 1.5, box.bottom() - depth - 1.5, box.width() - 3,
                                depth);
            p.drawArc(bottom, 180 * 16, 180 * 16);
            const QRectF head(box.left(), box.top(), box.width(), depth);
            p.setPen(edge);
            p.setBrush(chromeColor);
            p.drawEllipse(head);
            p.setPen(Qt::NoPen);
            p.setBrush(staged ? accent.lighter(135) : headColor);
            p.drawEllipse(head.adjusted(3, 2, -3, -2.5));
            label.setTop(box.top() + depth);
            label.setBottom(box.bottom() - 2);
            margin = box.width() * 0.26;
            text = staged ? accentText : QColor(Qt::white);
        } else if (layout.look == Look::Kick) {
            p.setBrush(rounded(box, color(shellColor)));
            p.drawEllipse(box);
            const QRectF head = box.adjusted(10, 10, -10, -10);
            // The claws around the wooden hoop.
            for (int claw = 0; claw < 8; ++claw) {
                const double angle = (claw + 0.5) * std::numbers::pi / 4;
                const QPointF at(box.center().x() + std::cos(angle) * (box.width() / 2 - 5),
                                 box.center().y() + std::sin(angle) * (box.height() / 2 - 5));
                p.save();
                p.translate(at);
                p.rotate(angle * 180 / std::numbers::pi);
                p.setPen(Qt::NoPen);
                p.setBrush(chromeColor);
                p.drawRoundedRect(QRectF(-6, -3, 12, 6), 2, 2);
                p.restore();
            }
            QRadialGradient skin(head.center() - QPointF(head.width() * 0.15, head.height() * 0.2),
                                 head.width() * 0.75);
            const QColor inside = color(headColor);
            skin.setColorAt(0, inside.lighter(108));
            skin.setColorAt(1, inside.darker(114));
            p.setPen(edge);
            p.setBrush(skin);
            p.drawEllipse(head);
            label = head;
        } else if (layout.look == Look::Pedal) {
            QLinearGradient plate(box.topLeft(), box.bottomLeft());
            plate.setColorAt(0, color(chromeColor).darker(118));
            plate.setColorAt(1, color(chromeColor).lighter(108));
            p.setBrush(plate);
            p.drawPath(path);
            margin = 18;
        } else { // the stick
            QLinearGradient wood(box.topLeft(), box.bottomLeft());
            wood.setColorAt(0, color(woodColor).lighter(112));
            wood.setColorAt(1, color(woodColor).darker(122));
            p.setBrush(wood);
            p.drawPath(path);
            label.setRight(box.right() - box.width() * 0.16);
            margin = 8;
        }

        if (layout.name == hover_ && !staged) {
            QColor glow = accent;
            glow.setAlphaF(0.25f);
            p.setPen(QPen(accent, 2));
            p.setBrush(glow);
            p.drawPath(path);
        }
        if (marked) {
            p.setPen(QPen(ink, 3));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
        }

        // The name, in a smaller font where it does not fit.
        const QString name = pieceText(layout.name);
        QFont small = font();
        const double room = label.width() - margin;
        double size = std::max(6.5, small.pointSizeF() * 0.9);
        small.setPointSizeF(size);
        while (size > 6.5 && QFontMetricsF(small).horizontalAdvance(name) > room) {
            size -= 0.5;
            small.setPointSizeF(size);
        }
        p.setFont(small);
        p.setPen(text);
        p.drawText(label, Qt::AlignCenter,
                   QFontMetricsF(small).elidedText(name, Qt::ElideRight, room));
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
