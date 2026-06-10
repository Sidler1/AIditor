#pragma once

#include <QSyntaxHighlighter>
#include <QTextCharFormat>

#include <array>

#include "Language.h"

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
