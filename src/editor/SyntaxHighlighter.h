#pragma once

#include <QSyntaxHighlighter>
#include <QTextCharFormat>

#include <array>

#include "Language.h"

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
} // namespace EditorTheme

class SyntaxHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    explicit SyntaxHighlighter(QTextDocument *parent);

    void setLanguage(const Language *language);

protected:
    void highlightBlock(const QString &text) override;

private:
    const QTextCharFormat &formatFor(TokenKind kind) const
    {
        return m_formats[static_cast<size_t>(kind)];
    }

    const Language *m_language = nullptr;
    std::array<QTextCharFormat, TokenKindCount> m_formats;
};
