#pragma once

class CodeTextEdit;

namespace KSyntaxHighlighting {
class Repository;
class SyntaxHighlighter;
} // namespace KSyntaxHighlighting

// The syntax colours of a text editor: KSyntaxHighlighting's theme for the palette (Breeze Light or
// Dark), and its line numbers' colours. `follow` applies them now and again whenever the palette
// changes (Settings → Appearance, the desktop switching light and dark), rehighlighting the text.
namespace editortheme {

void follow(CodeTextEdit* edit, KSyntaxHighlighting::SyntaxHighlighter* highlighter,
            KSyntaxHighlighting::Repository& repository);

} // namespace editortheme
