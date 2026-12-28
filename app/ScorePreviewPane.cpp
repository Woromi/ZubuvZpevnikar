#include "ScorePreviewPane.hpp"

#include "KeyTips.hpp"
#include "ScoreInputBar.hpp"
#include "ScoreRunner.hpp"
#include "convert.hpp"

#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDialog>
#include <QEvent>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QFrame>
#include <QHBoxLayout>
#include <QHash>
#include <QIcon>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSettings>
#include <QStyle>
#include <QSvgRenderer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QXmlStreamReader>
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>
#include <zub/core/midi.hpp>

// LilyPond's point-and-click: `<a xlink:href="textedit:///path/score.ly:LINE:COL:COL2">` wraps the
// glyphs of a note, chord name ...; LINE is 1-based, COL the 0-based column of its text in code
// points. `point` is where the link is drawn, in SVG units.
struct NoteLink {
    int line;
    int column;
    QPointF point;
    double textRight = 0; // the right end of the link's rendered text (chord name, lyric), SVG
                          // units; 0 for a link with no text (a note)
};

// A horizontal staff line of the score, in SVG units: from x1 to x2 at height y.
struct StaffLine {
    double x1, x2, y;
};

// A staff of the score (its lines grouped), in SVG units: its top and bottom line and its extent.
struct Staff {
    double top, bottom, x1, x2;
};

struct ParsedScore {
    std::vector<NoteLink> links;
    std::vector<StaffLine> staffLines;
};

namespace {

constexpr double minStaffLineLength = 8; // SVG units (a staff space is 1.5)

// "textedit:///path/file.ly:13:66:67" -> path, line, column; false for anything else.
bool parseTextEdit(const QString& href, QString& path, int& line, int& column) {
    const QString prefix = QStringLiteral("textedit://");
    if (!href.startsWith(prefix))
        return false;
    const QStringList parts = href.mid(prefix.size()).split(QLatin1Char(':'));
    if (parts.size() < 4)
        return false;
    bool lineOk = false, columnOk = false;
    line = parts[parts.size() - 3].toInt(&lineOk);
    column = parts[parts.size() - 2].toInt(&columnOk);
    if (!lineOk || !columnOk || line < 1 || column < 0)
        return false;
    path =
        QUrl::fromPercentEncoding(parts.mid(0, parts.size() - 3).join(QLatin1Char(':')).toUtf8());
    return true;
}

// The links of an engraved score that point into `scorePath` (links into the songbook's .ily
// files or LilyPond's own would jump to the wrong place). A link is drawn where its first
// transform="translate(x, y)" puts it; for a fret number that is the corner of the white patch
// behind it, so the patch's centre is used when that is the first thing in the link.
ParsedScore parseLinks(const QByteArray& svg, const QString& scorePath) {
    static const QRegularExpression translate(
        QStringLiteral(R"(translate\(\s*([-+0-9.eE]+)[\s,]+([-+0-9.eE]+)\s*\))"));
    ParsedScore parsed;
    std::vector<NoteLink>& links = parsed.links;
    QXmlStreamReader xml(svg);
    // The staff lines are `<g transform="translate(x, y)"><line y1="0" y2="0"/></g>` on their own.
    QPointF lineOrigin;
    bool haveLineOrigin = false;
    const QString xlink = QStringLiteral("http://www.w3.org/1999/xlink");
    int depth = 0;       // inside a link: its nesting level
    bool inLink = false; // a link to the score that has no point yet
    int line = 0, column = 0;
    enum class State { None, Translated } state = State::None;
    QPointF origin;
    const auto finish = [&](QPointF point) {
        links.push_back({line, column, point});
        inLink = false;
        state = State::None;
    };
    // The extent of a link's text: each <text> of the link, measured with its own font (the one
    // the renderer draws it with), from its <g transform="translate"> origin.
    bool scoreAnchor = false; // inside a link to the score
    std::size_t linksBefore = 0;
    QPointF textOrigin;
    bool inText = false;
    QString family, textBuffer;
    double fontSize = 0;
    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::StartElement) {
            if (depth == 0 && xml.name() == QLatin1String("a")) {
                QString path;
                int l = 0, c = 0;
                const QString href =
                    xml.attributes().value(xlink, QLatin1String("href")).toString();
                scoreAnchor = parseTextEdit(href, path, l, c) && path == scorePath;
                linksBefore = links.size();
            } else if (scoreAnchor && depth > 0 && xml.name() == QLatin1String("g")) {
                const auto match = translate.match(xml.attributes().value("transform").toString());
                if (match.hasMatch())
                    textOrigin = {match.captured(1).toDouble(), match.captured(2).toDouble()};
            } else if (scoreAnchor && depth > 0 && xml.name() == QLatin1String("text")) {
                inText = true;
                textBuffer.clear();
                family = xml.attributes().value("font-family").toString();
                fontSize = xml.attributes().value("font-size").toDouble();
            }
        } else if (token == QXmlStreamReader::Characters && inText) {
            textBuffer += xml.text();
        } else if (token == QXmlStreamReader::EndElement) {
            if (inText && xml.name() == QLatin1String("text")) {
                inText = false;
                if (links.size() > linksBefore && fontSize > 0) {
                    QFont font;
                    font.setFamilies({family});
                    font.setPixelSize(100);
                    const double width =
                        QFontMetricsF(font).horizontalAdvance(textBuffer) * fontSize / 100.0;
                    links.back().textRight =
                        std::max(links.back().textRight, textOrigin.x() + width);
                }
            } else if (depth == 1 && xml.name() == QLatin1String("a")) {
                scoreAnchor = false;
            }
        }
        if (token == QXmlStreamReader::StartElement) {
            if (depth == 0 && xml.name() == QLatin1String("g")) {
                const auto match = translate.match(xml.attributes().value("transform").toString());
                haveLineOrigin = match.hasMatch();
                if (haveLineOrigin)
                    lineOrigin = {match.captured(1).toDouble(), match.captured(2).toDouble()};
                continue;
            }
            if (depth == 0 && xml.name() == QLatin1String("line") && haveLineOrigin) {
                const auto a = xml.attributes();
                const double y1 = a.value("y1").toDouble(), y2 = a.value("y2").toDouble();
                const double x1 = lineOrigin.x() + a.value("x1").toDouble();
                const double x2 = lineOrigin.x() + a.value("x2").toDouble();
                // Long horizontal lines only: no ledger lines, no bar lines.
                if (y1 == y2 && x2 - x1 >= minStaffLineLength)
                    parsed.staffLines.push_back({x1, x2, lineOrigin.y() + y1});
                haveLineOrigin = false;
                continue;
            }
            if (depth == 0 && xml.name() == QLatin1String("a")) {
                QString path;
                const QString href =
                    xml.attributes().value(xlink, QLatin1String("href")).toString();
                if (parseTextEdit(href, path, line, column) && path == scorePath) {
                    inLink = true;
                    state = State::None;
                    depth = 1;
                    continue;
                }
                depth = 1; // another link: skip its content
                continue;
            }
            if (depth > 0)
                ++depth;
            if (!inLink)
                continue;
            if (state == State::None && xml.name() == QLatin1String("g")) {
                const auto match = translate.match(xml.attributes().value("transform").toString());
                if (match.hasMatch()) {
                    origin = {match.captured(1).toDouble(), match.captured(2).toDouble()};
                    state = State::Translated;
                }
            } else if (state == State::Translated) {
                QPointF point = origin;
                if (xml.name() == QLatin1String("rect")) {
                    const auto a = xml.attributes();
                    point += QPointF(a.value("x").toDouble() + a.value("width").toDouble() / 2,
                                     a.value("y").toDouble() + a.value("height").toDouble() / 2);
                }
                finish(point);
            }
        } else if (token == QXmlStreamReader::EndElement && depth > 0) {
            if (--depth == 0 && inLink) {
                // A link without any transform: nothing to point at.
                inLink = false;
                state = State::None;
            }
        }
    }
    return parsed;
}

} // namespace

// The SVG, as wide as the view (but at most twice its own size, so a short score is not blown
// up), with the height that keeps its proportions.
class SvgCanvas : public QWidget {
public:
    explicit SvgCanvas(QWidget* parent = nullptr) : QWidget(parent), renderer_(this) {
        QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
    }

    // The links of the loaded SVG (set after load()). None is selectable until setSelectable().
    void setLinks(ParsedScore parsed) {
        // A press or drag in flight points into the old list (a build can finish while the
        // button is down): it is over.
        pressed_ = dragging_ = false;
        pressLink_ = dragLink_ = nullptr;
        links_ = std::move(parsed.links);
        staves_ = groupStaves(parsed.staffLines);
        linkStaff_.clear();
        for (const NoteLink& link : links_)
            linkStaff_.push_back(staffIndexOf(link.point));
        linkCopy_.assign(links_.size(), 0);
        highlighted_.clear();
        sounding_.clear();
        selectable_.clear();
        caret_.reset();
        update();
    }
    // Texts that are printed several times: how often, by {line, column}. Each such link gets the
    // number of its copy in reading order (-1: it cannot be told, it stands for all of them).
    // `stavesPerSystem`: the staves the score has, to know which ones are side by side.
    void setCopies(const std::map<std::pair<int, int>, int>& counts, int stavesPerSystem) {
        linkCopy_.assign(links_.size(), 0);
        const auto perSystem = static_cast<std::size_t>(std::max(0, stavesPerSystem));
        const bool systems = perSystem > 0 && staves_.size() % perSystem == 0;
        std::map<std::pair<int, int>, std::vector<std::size_t>> groups;
        for (std::size_t i = 0; i < links_.size(); ++i)
            if (counts.contains({links_[i].line, links_[i].column}))
                groups[{links_[i].line, links_[i].column}].push_back(i);
        for (auto& [position, members] : groups)
            numberCopies(members, static_cast<std::size_t>(counts.at(position)),
                         systems ? perSystem : 0);
        update();
    }
    int copyOf(const NoteLink& link) const {
        return linkCopy_[static_cast<std::size_t>(&link - links_.data())];
    }
    // The links that are notes of the music (clicks, drags and the caret only know these).
    void setSelectable(const std::vector<std::pair<int, int>>& positions) {
        selectable_ = std::set<std::pair<int, int>>(positions.begin(), positions.end());
    }
    // A click on the score (shift: extend the selection), a drag over it and a double-click, like
    // in a text: the note is the one at the mouse (pickAt), `after` tells on which side of it the
    // mouse is (right of the note: the text cursor goes behind it).
    std::function<void(const NoteLink& link, bool after, bool extend)> onNoteClicked;
    std::function<void(const NoteLink& anchor, bool anchorAfter, const NoteLink& current,
                       bool currentAfter)>
        onNotesDragged;
    std::function<void(const NoteLink& link)> onNoteDoubleClicked;
    std::function<void(const QPoint& globalPosition)> onContextMenu;
    // Keys that edit like a text cursor (see ScorePreviewPane::KeyCommand): `extend` is Shift,
    // `wholeScore` is Ctrl.
    std::function<void(int command, bool extend, bool wholeScore)> onKeyCommand;
    std::function<void(const QString& text)> onInputKey;

    // The leftmost (rightmost) selectable note on the staff the caret is on; none without a caret
    // or when it is not on a staff.
    const NoteLink* staffEdge(bool right) const {
        if (!caret_)
            return nullptr;
        const NoteLink* caretLink = findLink(caret_->first, caret_->second, caretCopy_);
        if (!caretLink || staffOf(*caretLink) < 0)
            return nullptr;
        const int staff = staffOf(*caretLink);
        const NoteLink* best = nullptr;
        for (std::size_t i = 0; i < links_.size(); ++i) {
            if (linkStaff_[i] != staff || !isSelectable(links_[i]))
                continue;
            if (!best || (right ? links_[i].point.x() > best->point.x()
                                : links_[i].point.x() < best->point.x()))
                best = &links_[i];
        }
        return best;
    }

    // The score cursor: a vertical line before (or after) the note linked at {line, column}, at
    // this printed copy of it; none clears it.
    void setCaret(std::optional<std::pair<int, int>> position, bool after = false, int copy = 0) {
        if (position == caret_ && after == caretAfter_ && copy == caretCopy_)
            return;
        caret_ = position;
        caretCopy_ = copy;
        caretAfter_ = after;
        update();
    }
    bool hasCaret() const { return caret_.has_value(); }

    // The links that get a highlight box (the notes inside the editor's selection).
    void setHighlighted(const std::vector<std::pair<int, int>>& positions) {
        const std::set<std::pair<int, int>> next(positions.begin(), positions.end());
        if (next == highlighted_)
            return;
        highlighted_ = next;
        update();
    }
    // The links of everything that sounds now, in every part (notes, chord names, lyrics): drawn
    // in an accent colour of their own, apart from the selection.
    // {line, column} -> {printed copy (-1: all) -> 0 for a note (boxed around its point), else
    // the characters of the chord name or syllable that starts at its point (boxed over its
    // text)}.
    using Sounding = std::map<std::pair<int, int>, std::map<int, int>>;
    void setSounding(const Sounding& positions) {
        if (positions == sounding_)
            return;
        sounding_ = positions;
        update();
    }
    int soundingCount() const {
        return static_cast<int>(std::ranges::count_if(
            links_, [this](const NoteLink& link) { return soundingAt(link) != nullptr; }));
    }
    const std::vector<NoteLink>& links() const { return links_; }
    int highlightedCount() const {
        return static_cast<int>(std::ranges::count_if(links_, [this](const NoteLink& link) {
            return highlighted_.contains({link.line, link.column});
        }));
    }

    // The widget position of a link's point, null when it is not drawn.
    QPointF toWidget(const QPointF& svgPoint) const {
        const QRectF box = renderer_.viewBoxF();
        if (!hasImage() || box.isEmpty())
            return {};
        const int width = shownWidth(this->width());
        const int height = heightForWidth(this->width()) - 2 * margin;
        return {margin + (svgPoint.x() - box.x()) / box.width() * width,
                margin + (svgPoint.y() - box.y()) / box.height() * height};
    }
    // The note a click at `position` means, like a click in a text: on the staff nearest to the
    // mouse (one under or beside it horizontally first), the selectable note nearest in x; of notes
    // that stand above each other (two voices of a drum staff) the one nearest in y. Without
    // staff lines, the nearest selectable note. Null when nothing is selectable.
    const NoteLink* pickAt(const QPoint& position) const {
        const QPointF at = toSvg(QPointF(position));
        std::vector<bool> hasNotes(staves_.size(), false);
        for (std::size_t i = 0; i < links_.size(); ++i) {
            if (linkStaff_[i] >= 0 && isSelectable(links_[i]))
                hasNotes[static_cast<std::size_t>(linkStaff_[i])] = true;
        }
        int staff = -1;
        double bestDistance = 0;
        for (std::size_t i = 0; i < staves_.size(); ++i) {
            if (!hasNotes[i])
                continue;
            const Staff& s = staves_[i];
            const double dx = at.x() < s.x1 ? s.x1 - at.x() : at.x() > s.x2 ? at.x() - s.x2 : 0;
            const double dy = at.y() < s.top      ? s.top - at.y()
                              : at.y() > s.bottom ? at.y() - s.bottom
                                                  : 0;
            const double distance = 10 * dx + dy; // a staff beside the mouse loses to one above it
            if (staff < 0 || distance < bestDistance) {
                staff = static_cast<int>(i);
                bestDistance = distance;
            }
        }
        if (staff < 0)
            return nearestLink(position);
        const NoteLink* best = nullptr;
        for (std::size_t i = 0; i < links_.size(); ++i) {
            if (linkStaff_[i] != staff || !isSelectable(links_[i]))
                continue;
            if (!best ||
                std::abs(links_[i].point.x() - at.x()) < std::abs(best->point.x() - at.x()))
                best = &links_[i];
        }
        if (!best)
            return nullptr;
        // Heads of one moment are a little apart in x (a cross, a half note); a note's head is
        // about 1.3 units wide, so the next moment's note is further away.
        constexpr double sameMoment = 0.7;
        const double x = best->point.x();
        for (std::size_t i = 0; i < links_.size(); ++i) {
            if (linkStaff_[i] == staff && isSelectable(links_[i]) &&
                std::abs(links_[i].point.x() - x) <= sameMoment &&
                std::abs(links_[i].point.y() - at.y()) < std::abs(best->point.y() - at.y()))
                best = &links_[i];
        }
        return best;
    }
    // Is `position` right of the note's centre (the caret goes behind it)?
    bool isAfter(const NoteLink& link, const QPoint& position) const {
        return position.x() > toWidget(link.point).x();
    }
    // The selectable note nearest to `position`, however far.
    const NoteLink* nearestLink(const QPoint& position) const {
        const NoteLink* best = nullptr;
        double bestDistance = 0;
        for (const NoteLink& link : links_) {
            if (!isSelectable(link))
                continue;
            const QPointF at = toWidget(link.point);
            const double dx = at.x() - position.x(), dy = at.y() - position.y();
            if (!best || dx * dx + dy * dy < bestDistance) {
                bestDistance = dx * dx + dy * dy;
                best = &link;
            }
        }
        return best;
    }
    // The link at this printed copy of the text; the first one when it has no such copy.
    const NoteLink* findLink(int line, int column, int copy = 0) const {
        const NoteLink* first = nullptr;
        for (const NoteLink& link : links_) {
            if (link.line != line || link.column != column)
                continue;
            if (copyOf(link) == copy)
                return &link;
            if (!first)
                first = &link;
        }
        return first;
    }

    bool load(const QByteArray& svg) {
        QSvgRenderer probe;
        if (!probe.load(svg) || !probe.isValid() || probe.defaultSize().isEmpty())
            return false;
        svg_ = svg;
        renderer_.load(recolored(svg_));
        updateGeometry();
        update();
        return true;
    }
    void clear() {
        pressed_ = dragging_ = false; // as in setLinks
        pressLink_ = dragLink_ = nullptr;
        links_.clear();
        staves_.clear();
        linkStaff_.clear();
        linkCopy_.clear();
        highlighted_.clear();
        selectable_.clear();
        caret_.reset();
        svg_.clear();
        renderer_.load(QByteArray());
        updateGeometry();
        update();
    }
    bool hasImage() const { return renderer_.isValid() && !renderer_.defaultSize().isEmpty(); }

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override {
        if (!hasImage())
            return 0;
        const QSize size = renderer_.defaultSize();
        return shownWidth(width) * size.height() / size.width() + 2 * margin;
    }
    QSize sizeHint() const override {
        return hasImage() ? renderer_.defaultSize() + QSize(2 * margin, 2 * margin) : QSize(0, 0);
    }

protected:
    // Like a text: a press and release without moving far is a click (the text cursor goes before
    // the note at the mouse, Shift: the selection extends to it); moving further selects the
    // notes from the one pressed to the one at the mouse.
    void mouseMoveEvent(QMouseEvent* event) override {
        const QPoint position = event->position().toPoint();
        if (pressed_ && pressLink_ &&
            (position - pressAt_).manhattanLength() >= QApplication::startDragDistance())
            dragging_ = true;
        if (dragging_) {
            const NoteLink* nearest = pickAt(position);
            const bool after = nearest && isAfter(*nearest, position);
            if (nearest && (nearest != dragLink_ || after != dragAfter_) && onNotesDragged) {
                dragLink_ = nearest;
                dragAfter_ = after;
                onNotesDragged(*pressLink_, pressAfter_, *nearest, after);
            }
            return;
        }
        setCursor(selectable_.empty() ? Qt::ArrowCursor : Qt::IBeamCursor);
    }
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton)
            return;
        setFocus(Qt::MouseFocusReason); // the keys edit the score from here
        pressed_ = true;
        dragging_ = false;
        dragLink_ = nullptr;
        pressAt_ = event->position().toPoint();
        pressLink_ = pickAt(pressAt_);
        pressAfter_ = pressLink_ && isAfter(*pressLink_, pressAt_);
        pressExtend_ = event->modifiers().testFlag(Qt::ShiftModifier);
    }
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton || !pressed_)
            return;
        const bool wasDragging = dragging_;
        const NoteLink* link = pressLink_;
        pressed_ = dragging_ = false;
        pressLink_ = dragLink_ = nullptr;
        if (!wasDragging && link && onNoteClicked)
            onNoteClicked(*link, pressAfter_, pressExtend_);
    }
    // Like a word in a text: a double-click selects the note at the mouse.
    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton)
            return;
        pressed_ = dragging_ = false;
        pressLink_ = dragLink_ = nullptr;
        if (const NoteLink* link = pickAt(event->position().toPoint()); link && onNoteDoubleClicked)
            onNoteDoubleClicked(*link);
    }
    void keyPressEvent(QKeyEvent* event) override {
        const Qt::KeyboardModifiers mods = event->modifiers();
        const bool shift = mods.testFlag(Qt::ShiftModifier);
        const bool ctrl = mods.testFlag(Qt::ControlModifier);
        const bool others = mods.testFlag(Qt::AltModifier) || mods.testFlag(Qt::MetaModifier);
        int command = -1;
        if (event->matches(QKeySequence::Undo))
            command = static_cast<int>(ScorePreviewPane::KeyCommand::Undo);
        else if (event->matches(QKeySequence::Redo))
            command = static_cast<int>(ScorePreviewPane::KeyCommand::Redo);
        else if (!others && event->key() == Qt::Key_Left)
            command = static_cast<int>(ScorePreviewPane::KeyCommand::Left);
        else if (!others && event->key() == Qt::Key_Right)
            command = static_cast<int>(ScorePreviewPane::KeyCommand::Right);
        else if (!others && event->key() == Qt::Key_Home)
            command = static_cast<int>(ScorePreviewPane::KeyCommand::Home);
        else if (!others && event->key() == Qt::Key_End)
            command = static_cast<int>(ScorePreviewPane::KeyCommand::End);
        else if (!others && !shift && !ctrl && event->key() == Qt::Key_Backspace)
            command = static_cast<int>(ScorePreviewPane::KeyCommand::Backspace);
        else if (!others && !shift && !ctrl && event->key() == Qt::Key_Delete)
            command = static_cast<int>(ScorePreviewPane::KeyCommand::Delete);
        if (command < 0 && onInputKey && ScoreInputBar::isInputKey(event)) {
            event->accept();
            onInputKey(event->text());
            return;
        }
        if (command < 0 || !onKeyCommand) {
            QWidget::keyPressEvent(event);
            return;
        }
        event->accept();
        onKeyCommand(command, shift, ctrl);
    }
    void focusInEvent(QFocusEvent* event) override {
        QWidget::focusInEvent(event);
        update();
    }
    void focusOutEvent(QFocusEvent* event) override {
        QWidget::focusOutEvent(event);
        update();
    }
    void contextMenuEvent(QContextMenuEvent* event) override {
        if (onContextMenu)
            onContextMenu(event->globalPos());
    }

    void changeEvent(QEvent* event) override {
        // A new colour scheme: the score follows it.
        if (event->type() == QEvent::PaletteChange && !svg_.isEmpty()) {
            renderer_.load(recolored(svg_));
            update();
        }
        QWidget::changeEvent(event);
    }

    void paintEvent(QPaintEvent*) override {
        if (!hasImage())
            return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const int width = shownWidth(this->width());
        renderer_.render(&painter,
                         QRectF(margin, margin, width, heightForWidth(this->width()) - 2 * margin));
        QColor fill = palette().color(QPalette::Highlight);
        QColor edge = fill;
        fill.setAlpha(80);
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        paintSelection(painter);
        paintSounding(painter);
        if (caret_) {
            if (const NoteLink* link = findLink(caret_->first, caret_->second, caretCopy_)) {
                const QPointF at = toWidget(link->point);
                const auto [top, bottom] = staffSpan(*link);
                painter.setPen(QPen(edge, 2, Qt::SolidLine, Qt::FlatCap));
                const double x = at.x() + (caretAfter_ ? 1 : -1) * highlightSize / 2;
                painter.drawLine(QPointF(x, top), QPointF(x, bottom));
            }
        }
        if (hasFocus()) { // the keys go to the score
            edge.setAlpha(140);
            painter.setPen(QPen(edge, 2));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(rect().adjusted(1, 1, -1, -1));
        }
    }

private:
    static constexpr int margin = 12;           // space around the score
    static constexpr double highlightSize = 20; // pixels: the box around a selected note

    bool isSelectable(const NoteLink& link) const {
        return selectable_.contains({link.line, link.column});
    }
    // The characters of what sounds at the link (0: a note), null when it is silent.
    const int* soundingAt(const NoteLink& link) const {
        const auto found = sounding_.find({link.line, link.column});
        if (found == sounding_.end())
            return nullptr;
        const auto& copies = found->second;
        const int copy = copyOf(link);
        auto one = copy < 0 ? copies.begin() : copies.find(copy);
        if (one == copies.end())
            one = copies.find(-1);
        return one == copies.end() ? nullptr : &one->second;
    }
    // Numbers the links of one text that is printed `count` times, in reading order. A copy may
    // have several links (a note and its accidental): the widest gaps lie between the copies.
    void numberCopies(std::vector<std::size_t>& members, std::size_t count,
                      std::size_t stavesPerSystem) {
        const bool onStaves = stavesPerSystem > 0 && std::ranges::all_of(members, [this](auto i) {
                                  return linkStaff_[i] >= 0;
                              });
        std::map<std::size_t, int> row; // of each link: its system
        if (onStaves) {
            for (const std::size_t i : members)
                row[i] = linkStaff_[i] / static_cast<int>(stavesPerSystem);
        } else { // chord names, lyrics: those of one system are at one height
            constexpr double otherSystem = 4; // SVG units (a staff space is 1.5)
            std::ranges::sort(members, {}, [this](auto i) { return links_[i].point.y(); });
            int current = 0;
            for (std::size_t k = 0; k < members.size(); ++k) {
                if (k > 0 &&
                    links_[members[k]].point.y() - links_[members[k - 1]].point.y() > otherSystem)
                    ++current;
                row[members[k]] = current;
            }
        }
        std::ranges::sort(members, {},
                          [&](auto i) { return std::pair(row[i], links_[i].point.x()); });
        std::vector<std::pair<double, std::size_t>> gaps; // {width, the member after it}
        for (std::size_t k = 1; k < members.size(); ++k)
            gaps.emplace_back(row[members[k]] != row[members[k - 1]]
                                  ? 1e9
                                  : links_[members[k]].point.x() - links_[members[k - 1]].point.x(),
                              k);
        if (members.size() < count) {
            for (const std::size_t i : members)
                linkCopy_[i] = -1;
            return;
        }
        std::ranges::sort(gaps, std::greater<>{});
        std::set<std::size_t> starts;
        for (std::size_t k = 0; k + 1 < count; ++k)
            starts.insert(gaps[k].second);
        int copy = 0;
        for (std::size_t k = 0; k < members.size(); ++k) {
            copy += starts.contains(k) ? 1 : 0;
            linkCopy_[members[k]] = copy;
        }
    }
    int staffOf(const NoteLink& link) const {
        return linkStaff_[static_cast<std::size_t>(&link - links_.data())];
    }
    QPointF toSvg(const QPointF& widgetPoint) const {
        const QRectF box = renderer_.viewBoxF();
        if (!hasImage() || box.isEmpty())
            return {};
        const int width = shownWidth(this->width());
        const int height = heightForWidth(this->width()) - 2 * margin;
        return {box.x() + (widgetPoint.x() - margin) / width * box.width(),
                box.y() + (widgetPoint.y() - margin) / height * box.height()};
    }

    // The staves: staff lines that overlap horizontally, each no further than `gap` below the
    // previous one.
    static std::vector<Staff> groupStaves(std::vector<StaffLine> lines) {
        constexpr double gap = 2.5; // SVG units (a staff space is 1.5)
        std::ranges::sort(lines, {}, &StaffLine::y);
        std::vector<Staff> staves;
        for (const StaffLine& line : lines) {
            const auto staff = std::ranges::find_if(staves, [&line](const Staff& s) {
                return line.y - s.bottom <= gap && line.x1 < s.x2 && s.x1 < line.x2;
            });
            if (staff == staves.end()) {
                staves.push_back({line.y, line.y, line.x1, line.x2});
            } else {
                staff->bottom = std::max(staff->bottom, line.y);
                staff->x1 = std::min(staff->x1, line.x1);
                staff->x2 = std::max(staff->x2, line.x2);
            }
        }
        return staves;
    }
    // The staff a note drawn at `svgPoint` is on: the nearest one under it horizontally, no
    // further than a few ledger lines away; -1 for none (chord names, lyrics, no staff lines).
    int staffIndexOf(const QPointF& svgPoint) const {
        constexpr double reach = 3.5; // SVG units
        int best = -1;
        double bestDistance = reach;
        for (std::size_t i = 0; i < staves_.size(); ++i) {
            const Staff& s = staves_[i];
            if (svgPoint.x() < s.x1 - 0.5 || svgPoint.x() > s.x2 + 0.5)
                continue;
            const double distance = svgPoint.y() < s.top      ? s.top - svgPoint.y()
                                    : svgPoint.y() > s.bottom ? svgPoint.y() - s.bottom
                                                              : 0;
            if (distance <= bestDistance) {
                bestDistance = distance;
                best = static_cast<int>(i);
            }
        }
        return best;
    }
    // The widget heights of the staff (a little beyond its top and bottom line).
    std::pair<double, double> staffSpan(const Staff& staff) const {
        return {toWidget(QPointF(staff.x1, staff.top)).y() - 4,
                toWidget(QPointF(staff.x1, staff.bottom)).y() + 4};
    }
    // The widget heights of the staff the note is on; without one, a span around the note.
    std::pair<double, double> staffSpan(const NoteLink& link) const {
        if (const int staff = staffOf(link); staff >= 0)
            return staffSpan(staves_[static_cast<std::size_t>(staff)]);
        const double y = toWidget(link.point).y();
        return {y - highlightSize * 1.5, y + highlightSize * 1.5};
    }

    // What sounds now: a box around each link, in orange (the selection and the caret use the
    // palette's highlight colour, which is blue or the like in every scheme) with a solid edge.
    void paintSounding(QPainter& painter) const {
        if (sounding_.empty())
            return;
        const QColor accent(230, 126, 34);
        QColor fill = accent;
        fill.setAlpha(90);
        painter.setPen(QPen(accent, 2));
        painter.setBrush(fill);
        for (const NoteLink& link : links_) {
            if (const int* characters = soundingAt(link))
                painter.drawRoundedRect(soundingRect(link, *characters), 4, 4);
        }
    }
    // The box of a sounding link in widget coordinates. `characters` > 0: a chord name or lyric,
    // whose point is the left end of its baseline: the box reaches the right end of the rendered
    // text (an estimate from the character count without one).
    QRectF soundingRect(const NoteLink& link, int characters) const {
        const QPointF at = toWidget(link.point);
        if (characters <= 0)
            return {at.x() - highlightSize / 2, at.y() - highlightSize / 2, highlightSize,
                    highlightSize};
        const double width =
            link.textRight > link.point.x()
                ? std::max(highlightSize,
                           toWidget(QPointF(link.textRight, link.point.y())).x() - at.x() + 6)
                : std::max(highlightSize, characters * 8.0 + 6);
        return {at.x() - 3, at.y() - 16, width, 22};
    }

public:
    std::optional<QRectF> soundingBox(int line, int column) const {
        for (const NoteLink& link : links_)
            if (link.line == line && link.column == column)
                if (const int* characters = soundingAt(link))
                    return soundingRect(link, *characters);
        return std::nullopt;
    }

private:
    // The selection like selected text: on each staff one band from its first to its last
    // selected note, over the whole staff height; a staff that the selection goes on from or to
    // another staff gets the band to its start or end. Notes off any staff get a box each. A text
    // that is printed several times has a band at each copy.
    void paintSelection(QPainter& painter) const {
        using Position = std::pair<int, int>; // {line, column}: the text order
        std::optional<Position> first, last;
        std::map<std::pair<int, int>, std::vector<const NoteLink*>> perStaff; // and copy
        for (const NoteLink& link : links_) {
            const Position position{link.line, link.column};
            if (!highlighted_.contains(position))
                continue;
            first = first ? std::min(*first, position) : position;
            last = last ? std::max(*last, position) : position;
            perStaff[{staffOf(link), copyOf(link)}].push_back(&link);
        }
        for (const auto& [place, notes] : perStaff) {
            const int staff = place.first;
            if (staff < 0) {
                for (const NoteLink* link : notes) {
                    const QPointF at = toWidget(link->point);
                    painter.drawRoundedRect(QRectF(at.x() - highlightSize / 2,
                                                   at.y() - highlightSize / 2, highlightSize,
                                                   highlightSize),
                                            4, 4);
                }
                continue;
            }
            const Staff& s = staves_[static_cast<std::size_t>(staff)];
            double left = 0, right = 0;
            Position staffFirst{}, staffLast{};
            bool any = false;
            for (const NoteLink* link : notes) {
                const double x = toWidget(link->point).x();
                const Position position{link->line, link->column};
                if (!any) {
                    left = right = x;
                    staffFirst = staffLast = position;
                    any = true;
                }
                left = std::min(left, x);
                right = std::max(right, x);
                staffFirst = std::min(staffFirst, position);
                staffLast = std::max(staffLast, position);
            }
            left -= highlightSize / 2;
            right += highlightSize / 2;
            if (staffFirst > *first)
                left = toWidget(QPointF(s.x1, s.top)).x();
            if (staffLast < *last)
                right = toWidget(QPointF(s.x2, s.top)).x();
            const auto [top, bottom] = staffSpan(s);
            painter.drawRoundedRect(QRectF(QPointF(left, top), QPointF(right, bottom)), 3, 3);
        }
    }
    int shownWidth(int available) const {
        return std::max(1, std::min(available - 2 * margin, renderer_.defaultSize().width() * 2));
    }

    // The score in the colours of the pane: LilyPond draws everything in currentColor (black by
    // default) except the white patches it puts behind tablature fret numbers so the staff line
    // does not cross them. Those get the background colour and currentColor the text colour, so
    // a dark colour scheme shows a light score without white squares.
    QByteArray recolored(const QByteArray& svg) const {
        const QByteArray ink = palette().color(QPalette::WindowText).name().toLatin1();
        const QByteArray paper = palette().color(QPalette::Window).name().toLatin1();
        QByteArray out = svg;
        for (const char* white : {"color=\"rgb(100.0000%, 100.0000%, 100.0000%)\"",
                                  "color=\"#ffffff\"", "color=\"white\""})
            out.replace(white, "color=\"" + paper + "\"");
        if (const auto root = out.indexOf("<svg"); root >= 0)
            out.insert(root + 4, " color=\"" + ink + "\"");
        return out;
    }

    std::vector<NoteLink> links_;
    std::set<std::pair<int, int>> highlighted_; // {line, column} of the links to highlight
    Sounding sounding_;                         // the links that sound now (setSounding)
    std::set<std::pair<int, int>> selectable_;  // {line, column} of the links that are notes
    std::vector<Staff> staves_;
    std::vector<int> linkStaff_; // for each link, the index of its staff in staves_ (-1: none)
    std::vector<int> linkCopy_;  // ... and which printed copy of its text it is (setCopies)
    std::optional<std::pair<int, int>> caret_; // the link the score cursor is before or after
    int caretCopy_ = 0;                        // ... which printed copy of it
    bool caretAfter_ = false;                  // ... after it
    bool pressAfter_ = false;                  // the press was right of the pressed note
    bool dragAfter_ = false;                   // the last reported drag position was right of it
    bool pressed_ = false;                     // the left button is down on the score
    bool dragging_ = false;                    // ... and has moved far enough: a selection
    bool pressExtend_ = false;                 // Shift was down at the press
    const NoteLink* pressLink_ = nullptr;      // the note pressed at (none: nothing selectable)
    const NoteLink* dragLink_ = nullptr;       // the note last reported while dragging
    QPoint pressAt_;
    QByteArray svg_; // as LilyPond wrote it
    QSvgRenderer renderer_;
};

namespace {

// The texts of the instrument ids of zub::midi::instruments().
QString instrumentText(const QString& id) {
    static const QHash<QString, QString> texts = {
        {QStringLiteral("nylon"), ScorePreviewPane::tr("Classical guitar (nylon)")},
        {QStringLiteral("steel"), ScorePreviewPane::tr("Acoustic guitar (steel)")},
        {QStringLiteral("twelve"), ScorePreviewPane::tr("12-string guitar")},
        {QStringLiteral("jazz"), ScorePreviewPane::tr("Jazz guitar")},
        {QStringLiteral("clean"), ScorePreviewPane::tr("Electric guitar (clean)")},
        {QStringLiteral("amp"), ScorePreviewPane::tr("Distorted electric guitar")},
        {QStringLiteral("banjo"), ScorePreviewPane::tr("Banjo")},
        {QStringLiteral("piano"), ScorePreviewPane::tr("Piano")},
        {QStringLiteral("whistle"), ScorePreviewPane::tr("Tin whistle")},
        {QStringLiteral("flute"), ScorePreviewPane::tr("Flute")},
        {QStringLiteral("harmonica"), ScorePreviewPane::tr("Harmonica")},
        {QStringLiteral("voice"), ScorePreviewPane::tr("Voice")},
        {QStringLiteral("bass"), ScorePreviewPane::tr("Bass guitar")},
    };
    return texts.value(id, id);
}

} // namespace

// One staff's instrument: its name, a combo of the instruments and "Save to file".
class StaffInstrumentRow : public QWidget {
public:
    // Not a QObject class: the context is fixed, so lupdate finds these texts as its own.
    static QString tr(const char* text) {
        return QCoreApplication::translate("StaffInstrumentRow", text);
    }

    enum class Kind { Staff, Drums, Chords, Melody };
    // The row of the chord names or of the hidden melody: "Silent" first, no "Save to file".
    StaffInstrumentRow(const QString& label, const QString& fileInstrument, bool showLabel,
                       Kind kind, QWidget* parent)
        : QWidget(parent), combo_(new QComboBox), save_(new QPushButton) {
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        if (showLabel) {
            auto* name = new QLabel(label);
            name->setMinimumWidth(130);
            layout->addWidget(name);
        }
        combo_->setObjectName(QStringLiteral("scoreInstrument"));
        combo_->setToolTip(tr("The instrument of %1 when the score is played").arg(label));
        if (kind == Kind::Chords) {
            combo_->setToolTip(tr("The instrument that plays the chord names when the score is "
                                  "played (their chords in their rhythm)"));
            combo_->addItem(tr("Silent"), QStringLiteral("silent"));
            combo_->setItemData(0, tr("The chord names make no sound"), Qt::ToolTipRole);
        } else if (kind == Kind::Melody) {
            combo_->setToolTip(tr("The instrument that plays the melody the lyrics follow (the "
                                  "hidden \\new Devnull staff; the printed score stays as it is)"));
            combo_->addItem(tr("Silent"), QStringLiteral("silent"));
            combo_->setItemData(0, tr("The melody makes no sound"), Qt::ToolTipRole);
        } else if (kind == Kind::Drums) {
            combo_->setToolTip(tr("A drum staff always plays the drum kit"));
            combo_->addItem(tr("Drum kit"), QStringLiteral("auto"));
            combo_->setEnabled(false);
        } else {
            combo_->addItem(fileInstrument.isEmpty() ? tr("Automatic")
                                                     : tr("From the file: %1").arg(fileInstrument),
                            QStringLiteral("auto"));
            combo_->setItemData(0,
                                fileInstrument.isEmpty()
                                    ? tr("The guitar for tablature, the banjo and the bass for "
                                         "their tunings, the whistle for tin whistle scores")
                                    : tr("The instrument the score file sets for this staff"),
                                Qt::ToolTipRole);
        }
        if (kind != Kind::Drums) {
            for (const auto& instrument : zub::midi::instruments())
                combo_->addItem(instrumentText(QString::fromLatin1(instrument.id)),
                                QString::fromLatin1(instrument.id));
            combo_->setItemData(combo_->findData(QStringLiteral("amp")),
                                tr("The clean electric guitar through a distortion applied to "
                                   "everything played together: chords sound rougher than their "
                                   "notes alone."),
                                Qt::ToolTipRole);
        }
        save_->setObjectName(QStringLiteral("scoreInstrumentSave"));
        save_->setText(tr("Save to file"));
        layout->addWidget(combo_);
        layout->addWidget(save_);
        save_->setVisible(kind == Kind::Staff);
        connect(combo_, &QComboBox::currentIndexChanged, this, [this] {
            updateSave();
            if (!quiet_ && onChanged)
                onChanged();
        });
        connect(save_, &QPushButton::clicked, this, [this] {
            const auto* instrument = zub::midi::findInstrument(choice().toStdString());
            // The amp sound is saved as General MIDI's distorted guitar (read back as amp), the
            // 12-string as the steel guitar with its comment (read back as the 12-string).
            const bool twelve = choice() == QStringLiteral("twelve");
            const std::string_view name =
                twelve ? std::string_view("acoustic guitar (steel)")
                : instrument && instrument->amp ? zub::midi::ampFileName
                : instrument                    ? std::string_view(instrument->name)
                                                : std::string_view();
            if (!name.empty() && onSave)
                onSave(QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())), twelve);
        });
        updateSave();
    }

    QString choice() const { return combo_->currentData().toString(); }
    void setChoice(const QString& id) {
        quiet_ = true;
        combo_->setCurrentIndex(std::max(0, combo_->findData(id)));
        quiet_ = false;
        updateSave();
    }

    std::function<void()> onChanged;
    std::function<void(const QString&, bool twelveString)> onSave;

private:
    void updateSave() {
        const QString id = choice();
        const bool saveable = id != QStringLiteral("auto") && id != QStringLiteral("silent");
        save_->setEnabled(saveable);
        save_->setToolTip(
            id == QStringLiteral("twelve")
                ? tr("Write the 12-string guitar into the score file as the steel guitar with the "
                     "comment \"% 12-string guitar\" (General MIDI has no 12-string: other "
                     "programs play a steel guitar, this app the 12-string). One undo step; save "
                     "the file as usual.")
            : id == QStringLiteral("amp")
                ? tr("Write the distorted guitar into the score file as \\set "
                     "Staff.midiInstrument = \"distorted guitar\" (General MIDI's; this app plays "
                     "it with its own amp sound). One undo step; save the file as usual.")
            : id == QStringLiteral("auto")
                ? tr("Choose an instrument first.")
                : tr("Write this instrument into the score file as \\set Staff.midiInstrument "
                     "(one undo step; save the file as usual). The songbook's PDF ignores it."));
    }

    QComboBox* combo_;
    QPushButton* save_;
    bool quiet_ = false;
};

void ScorePreviewPane::rebuildStaffRows() {
    for (StaffInstrumentRow* row : std::as_const(staffRows_)) {
        row->hide();
        row->deleteLater();
    }
    staffRows_.clear();
    const qsizetype rows = staves_.size() + (chords_ ? 1 : 0) + (melody_ ? 1 : 0);
    const bool single = rows == 1;
    instrumentsButton_->setVisible(rows >= 2);
    if (rows < 2)
        instrumentsPopup_->hide();
    for (qsizetype i = 0; i < rows; ++i) {
        // The staves, then the chord names, then the melody.
        using Kind = StaffInstrumentRow::Kind;
        const bool staff = i < staves_.size();
        const Kind kind = staff ? (staves_[i].drums ? Kind::Drums : Kind::Staff)
                          : chords_ && i == staves_.size() ? Kind::Chords
                                                           : Kind::Melody;
        const StaffInfo info = staff                  ? staves_[i]
                               : kind == Kind::Chords ? StaffInfo{tr("Chord names"), {}}
                                                      : StaffInfo{tr("Melody (lyrics)"), {}};
        auto* row = new StaffInstrumentRow(info.label, info.fileInstrument, !single, kind,
                                           single ? static_cast<QWidget*>(this)
                                                  : static_cast<QWidget*>(instrumentsPopup_));
        row->onChanged = [this] {
            markStaffChoicesFromRows();
            emit instrumentChanged();
        };
        row->onSave = [this, i](const QString& gmName, bool twelveString) {
            emit saveInstrumentRequested(static_cast<int>(i), gmName, twelveString);
        };
        (single ? static_cast<QLayout*>(instrumentSlot_) : static_cast<QLayout*>(popupLayout_))
            ->addWidget(row);
        staffRows_.append(row);
    }
}

void ScorePreviewPane::markStaffChoicesFromRows() {
    staffChoices_.clear();
    chordChoice_ = QStringLiteral("silent");
    melodyChoice_ = QStringLiteral("voice");
    for (qsizetype i = 0; i < staffRows_.size(); ++i) {
        if (i < staves_.size())
            staffChoices_.append(staffRows_[i]->choice());
        else if (chords_ && i == staves_.size())
            chordChoice_ = staffRows_[i]->choice();
        else
            melodyChoice_ = staffRows_[i]->choice();
    }
}

void ScorePreviewPane::setStaves(const QList<StaffInfo>& staves, const QStringList& choices,
                                 bool chords, const QString& chordChoice, bool melody,
                                 const QString& melodyChoice) {
    const bool same = staves == staves_ && chords == chords_ && melody == melody_;
    staves_ = staves;
    chords_ = chords;
    melody_ = melody;
    if (!same)
        rebuildStaffRows();
    for (qsizetype i = 0; i < staffRows_.size(); ++i) {
        if (i < staves_.size())
            staffRows_[i]->setChoice(i < choices.size() ? choices[i] : QStringLiteral("auto"));
        else if (chords_ && i == staves_.size())
            staffRows_[i]->setChoice(chordChoice);
        else
            staffRows_[i]->setChoice(melodyChoice);
    }
    markStaffChoicesFromRows();
}

ScorePreviewPane::ScorePreviewPane(QWidget* parent)
    : QWidget(parent), rebuild_(new QToolButton), logButton_(new QToolButton),
      play_(new QToolButton), tempo_(new QComboBox), instrumentsButton_(new QToolButton),
      status_(new QLabel), scroll_(new QScrollArea), canvas_(new SvgCanvas),
      errors_(new QListWidget) {
    rebuild_->setText(tr("Rebuild"));
    if (QIcon::hasThemeIcon(QStringLiteral("view-refresh"))) {
        rebuild_->setIcon(QIcon::fromTheme(QStringLiteral("view-refresh")));
        rebuild_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    }
    rebuild_->setToolTip(tr("Rebuild the score"));

    logButton_->setText(tr("Log"));
    logButton_->setEnabled(false);

    play_->setObjectName(QStringLiteral("scorePlay"));
    tempo_->setObjectName(QStringLiteral("scoreTempo"));
    tempo_->setToolTip(tr("Playback speed, as a share of the song's tempo"));
    for (const int percent : {50, 75, 100, 125})
        tempo_->addItem(tr("%1 %").arg(percent), percent);
    tempo_->setCurrentIndex(std::max(
        0,
        tempo_->findData(QSettings().value(QStringLiteral("playback/tempoPercent"), 100).toInt())));
    instrumentsButton_->setObjectName(QStringLiteral("scoreInstruments"));
    instrumentsButton_->setText(tr("Instruments…"));
    instrumentsButton_->setToolTip(tr("The instrument of each staff of the score"));
    instrumentsButton_->hide();
    instrumentsPopup_ = new QFrame(this, Qt::Popup);
    instrumentsPopup_->setObjectName(QStringLiteral("scoreInstrumentsPopup"));
    instrumentsPopup_->setFrameShape(QFrame::StyledPanel);
    popupLayout_ = new QVBoxLayout(instrumentsPopup_);
    instrumentSlot_ = new QHBoxLayout;
    instrumentSlot_->setContentsMargins(0, 0, 0, 0);
    setPlayState(PlayState::Idle);

    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    status_->setMinimumWidth(0);

    auto* toolbar = new QHBoxLayout;
    toolbar->setContentsMargins(4, 4, 4, 0);
    toolbar->addWidget(rebuild_);
    toolbar->addSpacing(8);
    for (int i = 0; i < 4; ++i) {
        auto* button = new QToolButton(this);
        button->setAutoRaise(true);
        transport_.append(button);
    }
    transport_[0]->setObjectName(QStringLiteral("scorePlayFromStart"));
    transport_[1]->setObjectName(QStringLiteral("scorePreviousBar"));
    transport_[2]->setObjectName(QStringLiteral("scoreNextBar"));
    transport_[3]->setObjectName(QStringLiteral("scoreRepeat"));
    toolbar->addWidget(transport_[0]);
    toolbar->addWidget(transport_[1]);
    toolbar->addWidget(play_);
    toolbar->addWidget(transport_[2]);
    toolbar->addWidget(transport_[3]);
    toolbar->addWidget(tempo_);
    toolbar->addLayout(instrumentSlot_);
    toolbar->addWidget(instrumentsButton_);
    toolbar->addWidget(status_, 1);
    toolbar->addWidget(logButton_);

    scroll_->setWidget(canvas_);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setFrameShape(QFrame::NoFrame);

    errors_->setWordWrap(true);
    errors_->setMaximumHeight(errors_->fontMetrics().lineSpacing() * 6 + 8);
    errors_->hide();

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(toolbar);
    layout->addWidget(scroll_, 1);
    layout->addWidget(errors_);

    canvas_->onNoteClicked = [this](const NoteLink& link, bool after, bool extend) {
        emit noteClicked(QPoint(link.column, link.line), canvas_->copyOf(link), after, extend);
    };
    canvas_->onNotesDragged = [this](const NoteLink& anchor, bool anchorAfter,
                                     const NoteLink& current, bool currentAfter) {
        emit notesDragged(QPoint(anchor.column, anchor.line), canvas_->copyOf(anchor), anchorAfter,
                          QPoint(current.column, current.line), canvas_->copyOf(current),
                          currentAfter);
    };
    canvas_->onNoteDoubleClicked = [this](const NoteLink& link) {
        emit noteDoubleClicked(QPoint(link.column, link.line), canvas_->copyOf(link));
    };
    canvas_->onKeyCommand = [this](int command, bool extend, bool wholeScore) {
        emit keyCommand(static_cast<KeyCommand>(command), extend, wholeScore);
    };
    canvas_->onInputKey = [this](const QString& text) { emit inputKey(text); };
    canvas_->onContextMenu = [this](const QPoint& at) {
        if (regionActions_.isEmpty())
            return;
        QMenu menu(this);
        menu.addActions(regionActions_);
        menu.exec(at);
    };
    connect(rebuild_, &QToolButton::clicked, this, &ScorePreviewPane::rebuildRequested);
    connect(play_, &QToolButton::clicked, this, &ScorePreviewPane::pressPlay);
    connect(tempo_, &QComboBox::currentIndexChanged, this, [this] {
        QSettings().setValue(QStringLiteral("playback/tempoPercent"), tempo_->currentData());
        emit tempoChanged();
    });
    connect(instrumentsButton_, &QToolButton::clicked, this, [this] {
        instrumentsPopup_->adjustSize();
        instrumentsPopup_->move(
            instrumentsButton_->mapToGlobal(QPoint(0, instrumentsButton_->height())));
        instrumentsPopup_->show();
    });
    connect(logButton_, &QToolButton::clicked, this, [this] { showLog(); });
    connect(errors_, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
        const QVariant position = item->data(Qt::UserRole);
        if (position.isValid())
            emit errorActivated(position.toPoint().y(), position.toPoint().x());
    });
}

void ScorePreviewPane::showNotice(const QString& text, int line, int column) {
    auto* item =
        new QListWidgetItem(QIcon::fromTheme(QStringLiteral("dialog-warning"),
                                             style()->standardIcon(QStyle::SP_MessageBoxWarning)),
                            tr("Line %1: %2").arg(line).arg(text), errors_);
    item->setData(Qt::UserRole, QPoint(column, line));
    item->setToolTip(tr("Double-click to jump to the line"));
    errors_->show();
}

void ScorePreviewPane::showBuilding() {
    buildStatus_ = tr("Building…");
    buildStatusError_ = false;
    showPlaybackMessage({}, false);
    errors_->clear();
    errors_->hide();
}

void ScorePreviewPane::showResult(const ScoreResult& result) {
    log_ = result.log;
    logButton_->setEnabled(!log_.isEmpty());

    bool success = result.success;
    QString message = result.message;
    if (success && !canvas_->load(result.svg)) {
        success = false;
        message = tr("The build produced an image that cannot be displayed.");
    }
    if (success)
        canvas_->setLinks(parseLinks(result.svg, toQString(result.scoreCopy)));
    if (success) {
        buildStatus_ =
            tr("Built in %1 s").arg(static_cast<double>(result.elapsedMs) / 1000.0, 0, 'f', 1);
        buildStatusError_ = false;
        showPlaybackMessage({}, false);
        errors_->clear();
        errors_->hide();
        return;
    }

    QString text = tr("Build failed");
    if (canvas_->hasImage())
        text += tr(" — showing the last successful build");
    buildStatus_ = text;
    buildStatusError_ = true;
    showPlaybackMessage({}, false);

    errors_->clear();
    for (const zub::score::Error& error : result.errors) {
        const bool located = error.file == result.scoreCopy;
        const QString head = located
                                 ? tr("Line %1: %2").arg(error.line).arg(toQString(error.message))
                                 : QStringLiteral("%1:%2: %3")
                                       .arg(toQString(error.file))
                                       .arg(error.line)
                                       .arg(toQString(error.message));
        auto* item = new QListWidgetItem(head, errors_);
        if (located) {
            item->setData(Qt::UserRole, QPoint(error.column, error.line));
            item->setToolTip(tr("Double-click to jump to the line"));
        }
    }
    if (errors_->count() == 0)
        new QListWidgetItem(message, errors_);
    errors_->show();
}

QPoint ScorePreviewPane::noteViewPosition(int line, int column, int copy) const {
    const NoteLink* link = canvas_->findLink(line, column, copy);
    return link ? canvas_->toWidget(link->point).toPoint() : QPoint();
}

QList<QPoint> ScorePreviewPane::notePositions() const {
    QList<QPoint> positions;
    for (const NoteLink& link : canvas_->links())
        positions.append(QPoint(link.column, link.line));
    return positions;
}

void ScorePreviewPane::setCopies(const QList<PrintedCopies>& copies, int stavesPerSystem) {
    std::map<std::pair<int, int>, int> counts;
    for (const PrintedCopies& c : copies)
        counts[{c.position.y(), c.position.x()}] = c.count;
    canvas_->setCopies(counts, stavesPerSystem);
}

std::optional<std::pair<QPoint, int>> ScorePreviewPane::staffEdgeNote(bool right) const {
    const NoteLink* edge = canvas_->staffEdge(right);
    if (!edge)
        return std::nullopt;
    return std::pair(QPoint(edge->column, edge->line), canvas_->copyOf(*edge));
}

QWidget* ScorePreviewPane::canvasWidget() const {
    return canvas_;
}

void ScorePreviewPane::setHighlightedNotes(const QList<QPoint>& positions) {
    std::vector<std::pair<int, int>> list;
    for (const QPoint& position : positions)
        list.emplace_back(position.y(), position.x());
    canvas_->setHighlighted(list);
}

void ScorePreviewPane::setSoundingNotes(const QList<SoundingNote>& notes,
                                        const QList<SoundingText>& texts) {
    SvgCanvas::Sounding list;
    for (const SoundingText& text : texts)
        list[{text.position.y(), text.position.x()}][text.copy] = std::max(1, text.characters);
    for (const SoundingNote& note : notes)
        list[{note.position.y(), note.position.x()}].try_emplace(note.copy, 0);
    canvas_->setSounding(list);
}

std::optional<QRectF> ScorePreviewPane::soundingBox(const QPoint& position) const {
    return canvas_->soundingBox(position.y(), position.x());
}

int ScorePreviewPane::soundingNoteCount() const {
    return canvas_->soundingCount();
}

void ScorePreviewPane::setSelectableNotes(const QList<QPoint>& positions) {
    std::vector<std::pair<int, int>> list;
    for (const QPoint& position : positions)
        list.emplace_back(position.y(), position.x());
    canvas_->setSelectable(list);
}

void ScorePreviewPane::setCaretNote(const QPoint& position, bool after, int copy) {
    if (position.isNull())
        canvas_->setCaret(std::nullopt);
    else
        canvas_->setCaret(std::make_pair(position.y(), position.x()), after, copy);
}

bool ScorePreviewPane::hasCaret() const {
    return canvas_->hasCaret();
}

int ScorePreviewPane::highlightedNoteCount() const {
    return canvas_->highlightedCount();
}

void ScorePreviewPane::setRegionActions(const QList<QAction*>& actions) {
    regionActions_ = actions;
}

QWidget* ScorePreviewPane::scoreView() const {
    return canvas_;
}

void ScorePreviewPane::showBlocked(const QString& message) {
    canvas_->clear();
    log_.clear();
    logButton_->setEnabled(false);
    buildStatus_ = tr("Not built");
    buildStatusError_ = false;
    showPlaybackMessage({}, false);
    errors_->clear();
    new QListWidgetItem(message, errors_);
    errors_->show();
}

void ScorePreviewPane::clear() {
    canvas_->clear();
    status_->setStyleSheet({});
    status_->clear();
    errors_->clear();
    errors_->hide();
    log_.clear();
    logButton_->setEnabled(false);
}

void ScorePreviewPane::setPlaybackAvailable(bool available, const QString& reason) {
    playbackAvailable_ = available;
    unavailableReason_ = reason;
    setPlayState(playState_);
}

void ScorePreviewPane::setPlayState(PlayState state) {
    playState_ = state;
    const bool idle = state == PlayState::Idle;
    // As wide as the wider of its two texts: the row does not jump when it toggles.
    play_->setMinimumWidth(0);
    play_->setText(idle ? tr("Pause") : tr("Play"));
    const int otherWidth = play_->sizeHint().width();
    const QString text = idle ? tr("Play") : tr("Pause");
    play_->setText(text);
    // The theme's icon, Qt's own without one (Windows), like the transport buttons beside it.
    play_->setIcon(idle ? QIcon::fromTheme(QStringLiteral("media-playback-start"),
                                           style()->standardIcon(QStyle::SP_MediaPlay))
                        : QIcon::fromTheme(QStringLiteral("media-playback-pause"),
                                           style()->standardIcon(QStyle::SP_MediaPause)));
    play_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    const bool wasEnabled = play_->isEnabled();
    play_->setEnabled(playbackAvailable_ || !idle);
    const QString key = playAction_ && !playAction_->shortcut().isEmpty()
                            ? QStringLiteral(" (%1)").arg(
                                  playAction_->shortcut().toString(QKeySequence::NativeText))
                            : QString();
    if (idle && !playbackAvailable_)
        play_->setToolTip(unavailableReason_);
    else
        play_->setToolTip(idle ? tr("Play the score%1").arg(key) : tr("Pause%1").arg(key));
    play_->setMinimumWidth(std::max(otherWidth, play_->sizeHint().width()));
    // Always shown (greyed out until there is something to play): the row does not change.
    for (QToolButton* button : transport_)
        button->setVisible(button->defaultAction() != nullptr);
    if (wasEnabled != play_->isEnabled())
        emit playEnabledChanged();
}

void ScorePreviewPane::setKeyActions(QAction* play, QAction* rebuild) {
    playAction_ = play;
    rebuildAction_ = rebuild;
    const QString key =
        rebuild && !rebuild->shortcut().isEmpty()
            ? QStringLiteral(" (%1)").arg(rebuild->shortcut().toString(QKeySequence::NativeText))
            : QString();
    rebuild_->setToolTip(tr("Rebuild the score%1").arg(key));
    setPlayState(playState_);
}

bool ScorePreviewPane::playEnabled() const {
    return play_->isEnabled();
}

void ScorePreviewPane::pressPlay() {
    if (!play_->isEnabled())
        return;
    if (playState_ == PlayState::Idle)
        emit playRequested();
    else
        emit stopRequested();
}

void ScorePreviewPane::showPlaybackMessage(const QString& message, bool error) {
    const bool build = message.isEmpty();
    status_->setStyleSheet((build ? buildStatusError_ : error) ? QStringLiteral("color: #c0392b;")
                                                               : QString());
    status_->setText(build ? buildStatus_ : message);
}

void ScorePreviewPane::setTransportActions(QAction* fromStart, QAction* previousBar,
                                           QAction* nextBar, QAction* repeat) {
    const QList<QAction*> actions{fromStart, previousBar, nextBar, repeat};
    for (int i = 0; i < transport_.size(); ++i) {
        transport_[i]->setDefaultAction(actions[i]);
        // Icons; a theme without one (and no Qt fallback: Repeat) shows the text.
        transport_[i]->setToolButtonStyle(actions[i]->icon().isNull() ? Qt::ToolButtonTextOnly
                                                                      : Qt::ToolButtonIconOnly);
    }
    setPlayState(playState_);
}

double ScorePreviewPane::tempoFactor() const {
    return tempo_->currentData().toInt() / 100.0;
}

QStringList ScorePreviewPane::staffChoices() const {
    return staffChoices_;
}

QString ScorePreviewPane::chordChoice() const {
    return chordChoice_;
}

QString ScorePreviewPane::melodyChoice() const {
    return melodyChoice_;
}

QWidget* ScorePreviewPane::playButton() const {
    return play_;
}

void ScorePreviewPane::showLog() {
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Build log"));
    dialog->resize(800, 600);

    auto* text = new QPlainTextEdit;
    text->setReadOnly(true);
    text->setLineWrapMode(QPlainTextEdit::NoWrap);
    text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    text->setPlainText(log_);

    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(text);
    dialog->show();
}
