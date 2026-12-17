#pragma once

#include <QJsonObject>
#include <QString>

#include <optional>

// The editor/* settings as the JSON text of the settings page "Advanced".
namespace SettingsJson {

struct Range {
    int min;
    int max;
};
inline constexpr Range kFontSize{8, 32};
inline constexpr Range kTabWidth{2, 8};

struct Problem {
    QString text;
    int line; // both count from 1
    int column;
};

// The stored settings. Known ones have their type and range, because settings
// read from disk are strings.
QJsonObject stored();

// The first reason not to save the text, or nothing if it is valid. Unknown
// names are allowed.
std::optional<Problem> check(const QString &text);

} // namespace SettingsJson
