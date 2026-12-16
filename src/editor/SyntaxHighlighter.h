#pragma once

#include <QSyntaxHighlighter>
#include <QTextCharFormat>

#include <array>

#include "Language.h"

class SyntaxTree;

// Dracula constants for the few places that cannot take a color from QSS or
// the QPalette (QTextCharFormat work, ExtraSelections). Keep in sync with the
// dark scheme in SyntaxHighlighter.cpp and resources/theme/dark.qss; replaced
// by proper theme loading later.
namespace EditorTheme {
// Dracula orange (#ffb86c) — current find match; deliberately outside the
// purple accent budget so it stays distinct from selection/focus chrome.
inline const QColor kCurrentMatch{0xff, 0xb8, 0x6c};
// Recessed surface (#1a1b23 in dark.qss) — inline-code background in the
// assistant transcript (set via QTextCharFormat, unreachable from QSS).
inline const QColor kRecessedSurface{0x1a, 0x1b, 0x23};
// Dracula red (#ff5555) and orange (#ffb86c) — underline and gutter mark of
// errors and warnings (ExtraSelections, unreachable from QSS).
inline const QColor kError{0xff, 0x55, 0x55};
inline const QColor kWarning{0xff, 0xb8, 0x6c};
} // namespace EditorTheme

class SyntaxHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    explicit SyntaxHighlighter(QTextDocument *parent);

    // Colors the text with the regex rules of the language.
    void setLanguage(const Language *language);

    // Replaces the colors of the blocks from first to last with those of tree,
    // which must match the text. When such a block changes, only the changed
    // part goes back to the regex rules until the next call.
    void applyTree(const SyntaxTree &tree, const QTextBlock &first, const QTextBlock &last);

protected:
    void highlightBlock(const QString &text) override;

private:
    void applyRules(const QString &text);
    void restoreTreeColors(const QString &text);

    const QTextCharFormat &formatFor(TokenKind kind) const
    {
        return m_formats[static_cast<size_t>(kind)];
    }

    const Language *m_language = nullptr;
    bool m_hasTreeColors = false;
    std::array<QTextCharFormat, TokenKindCount> m_formats;
};
