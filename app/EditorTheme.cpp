#include "EditorTheme.hpp"

#include "CodeTextEdit.hpp"

#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/SyntaxHighlighter>
#include <KSyntaxHighlighting/Theme>
#include <QEvent>
#include <QObject>
#include <QPointer>

namespace editortheme {

namespace {

void apply(CodeTextEdit* edit, KSyntaxHighlighting::SyntaxHighlighter* highlighter,
           KSyntaxHighlighting::Repository& repository) {
    const auto theme = repository.themeForPalette(edit->palette());
    if (highlighter->theme().name() != theme.name()) {
        highlighter->setTheme(theme);
        highlighter->rehighlight();
    }
    using Theme = KSyntaxHighlighting::Theme;
    edit->setLineNumberColors(QColor::fromRgba(theme.editorColor(Theme::IconBorder)),
                              QColor::fromRgba(theme.editorColor(Theme::LineNumbers)),
                              QColor::fromRgba(theme.editorColor(Theme::CurrentLineNumber)));
}

// Re-applies the theme when the editor's palette changes.
class Follower : public QObject {
public:
    Follower(CodeTextEdit* edit, KSyntaxHighlighting::SyntaxHighlighter* highlighter,
             KSyntaxHighlighting::Repository& repository)
        : QObject(edit), edit_(edit), highlighter_(highlighter), repository_(repository) {}

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == edit_ && event->type() == QEvent::PaletteChange && highlighter_)
            apply(edit_, highlighter_, repository_);
        return QObject::eventFilter(watched, event);
    }

private:
    CodeTextEdit* edit_;
    QPointer<KSyntaxHighlighting::SyntaxHighlighter> highlighter_;
    KSyntaxHighlighting::Repository& repository_;
};

} // namespace

void follow(CodeTextEdit* edit, KSyntaxHighlighting::SyntaxHighlighter* highlighter,
            KSyntaxHighlighting::Repository& repository) {
    apply(edit, highlighter, repository);
    edit->installEventFilter(new Follower(edit, highlighter, repository));
}

} // namespace editortheme
