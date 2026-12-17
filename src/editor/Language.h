#pragma once

#include <QList>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include <cstdint>

enum class TokenKind : std::uint8_t {
    Keyword,
    Builtin,
    Comment,
    String,
    Number,
    Preprocessor,
    Function,
};
inline constexpr int TokenKindCount = 7;

struct HighlightRule {
    QRegularExpression pattern;
    TokenKind kind;
};

// Multi-line construct delimited by literal start/end tokens
// (block comments, Python docstrings, JS template literals).
struct BlockRule {
    QString start;
    QString end;
    TokenKind kind;
};

struct Language {
    QString id;
    QString name;
    QStringList extensions; // lower-case, without dot
    QStringList fileNames;  // exact matches, e.g. "CMakeLists.txt"
    QList<HighlightRule> rules;
    QList<BlockRule> blockRules;
    QString lineComment; // starts a line comment, such as "//"; empty: the language has none
};

class LanguageRegistry {
public:
    static const LanguageRegistry &instance();

    const QList<Language> &all() const
    {
        return m_languages;
    }
    const Language *byId(const QString &id) const;
    // Never null; falls back to plain text.
    const Language *forFile(const QString &path) const;
    const Language *plainText() const;

private:
    LanguageRegistry();

    QList<Language> m_languages;
};
