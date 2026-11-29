#include "PathLabel.hpp"

#include <QEvent>
#include <QFontMetrics>
#include <QResizeEvent>

PathLabel::PathLabel(QWidget* parent) : QLabel(parent) {
    setObjectName(QStringLiteral("songPath"));
    setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    // Whatever room the toolbar leaves (sizeHint asks for little, Expanding takes the rest): the
    // text is shortened to it, never the other way round.
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    setMinimumWidth(40);
    setTextFormat(Qt::RichText);
    setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    connect(this, &QLabel::linkActivated, this,
            [this] { emit menuRequested(mapToGlobal(rect().bottomLeft())); });
}

QSize PathLabel::sizeHint() const {
    return {minimumWidth(), QLabel::sizeHint().height()};
}

QSize PathLabel::minimumSizeHint() const {
    return sizeHint();
}

void PathLabel::setPath(const QString& text, const QString& toolTip) {
    text_ = text;
    setToolTip(toolTip);
    showElided();
}

void PathLabel::resizeEvent(QResizeEvent* event) {
    QLabel::resizeEvent(event);
    showElided();
}

void PathLabel::changeEvent(QEvent* event) {
    QLabel::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::FontChange)
        showElided();
}

void PathLabel::showElided() {
    if (text_.isEmpty()) {
        setText({});
        return;
    }
    const QString arrow = QStringLiteral(" ▾");
    const QFontMetrics metrics(font());
    const int room = std::max(0, width() - metrics.horizontalAdvance(arrow) - 8);
    const QString shown = metrics.elidedText(text_, Qt::ElideMiddle, room);
    // A link in the text's own colour: a place to click, not a web link.
    const QString colour = palette().color(QPalette::WindowText).name();
    setText(QStringLiteral("<a href=\"menu\" style=\"color:%1; text-decoration:none;\">%2%3</a>")
                .arg(colour, shown.toHtmlEscaped(), arrow));
}
