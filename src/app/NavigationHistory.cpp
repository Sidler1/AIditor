#include "app/NavigationHistory.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace {

bool isInside(const QString &path, const QString &fileOrFolder)
{
    return path == fileOrFolder || path.startsWith(fileOrFolder + QLatin1Char('/'));
}

QString withoutTrailingSlash(QString path)
{
    while (path.size() > 1 && path.endsWith(QLatin1Char('/')))
        path.chop(1);
    return path;
}

} // namespace

bool NavigationHistory::isNear(const NavigationPlace &a, const NavigationPlace &b)
{
    return a.path == b.path && std::abs(a.line - b.line) <= kNearLines;
}

void NavigationHistory::record(const NavigationPlace &place)
{
    m_places.resize(m_onPlace ? m_index + 1 : m_index);
    if (!m_places.isEmpty() && isNear(m_places.last(), place))
        m_places.last() = place;
    else
        m_places.append(place);
    m_index = m_places.size();
    m_onPlace = false;
    trim();
}

std::optional<NavigationPlace> NavigationHistory::back(const NavigationPlace &current)
{
    if (!m_onPlace && m_index == m_places.size()) {
        // Store the place the user is at, so that forward returns there.
        if (!m_places.isEmpty() && isNear(m_places.last(), current))
            m_places.last() = current;
        else
            m_places.append(current);
        trim();
        m_index = m_places.size() - 1;
        m_onPlace = true;
    } else if (m_onPlace && isNear(m_places[m_index], current)) {
        m_places[m_index] = current;
    }
    if (m_index == 0)
        return std::nullopt;
    --m_index;
    m_onPlace = true;
    return m_places[m_index];
}

std::optional<NavigationPlace> NavigationHistory::forward(const NavigationPlace &current)
{
    if (!m_onPlace) {
        if (m_index >= m_places.size())
            return std::nullopt;
        m_onPlace = true;
        return m_places[m_index];
    }
    if (m_index + 1 >= m_places.size())
        return std::nullopt;
    if (isNear(m_places[m_index], current))
        m_places[m_index] = current;
    ++m_index;
    return m_places[m_index];
}

bool NavigationHistory::canGoBack() const
{
    return m_index > 0;
}

bool NavigationHistory::canGoForward() const
{
    return m_onPlace ? m_index + 1 < m_places.size() : m_index < m_places.size();
}

void NavigationHistory::removeFile(const QString &path)
{
    const QString removed = withoutTrailingSlash(path);
    QList<bool> keep;
    keep.reserve(m_places.size());
    for (const NavigationPlace &place : std::as_const(m_places))
        keep.append(!isInside(place.path, removed));
    compact(keep);
}

void NavigationHistory::renameFile(const QString &oldPath, const QString &newPath)
{
    const QString from = withoutTrailingSlash(oldPath);
    const QString to = withoutTrailingSlash(newPath);
    for (NavigationPlace &place : m_places) {
        if (isInside(place.path, from))
            place.path = to + place.path.mid(from.size());
    }
    compact(QList<bool>(m_places.size(), true));
}

void NavigationHistory::adjustLines(const QString &path, int line, int removedLines,
                                    int addedLines)
{
    for (NavigationPlace &place : m_places) {
        if (place.path != path || place.line <= line)
            continue;
        if (place.line <= line + removedLines)
            place.line = line;
        else
            place.line += addedLines - removedLines;
    }
    compact(QList<bool>(m_places.size(), true));
}

void NavigationHistory::clear()
{
    m_places.clear();
    m_index = 0;
    m_onPlace = false;
}

void NavigationHistory::compact(const QList<bool> &keep)
{
    // If the place the user is at goes, the user stands between the kept
    // places before and after it.
    const bool between = !m_onPlace || !keep[m_index];
    int index = -1;
    QList<NavigationPlace> places;
    for (int i = 0; i < m_places.size(); ++i) {
        if (!keep[i])
            continue;
        // No merge across the place where the user stands between two.
        const bool boundary = between && index < 0 && i >= m_index;
        if (boundary)
            index = places.size();
        if (!boundary && !places.isEmpty() && isNear(places.last(), m_places[i]))
            places.last() = m_places[i];
        else
            places.append(m_places[i]);
        if (!between && i == m_index)
            index = places.size() - 1;
    }
    m_places = places;
    m_index = index < 0 ? m_places.size() : index;
    m_onPlace = !between;
}

void NavigationHistory::trim()
{
    const int extra = m_places.size() - kMaxPlaces;
    if (extra <= 0)
        return;
    m_places.remove(0, extra);
    m_index = std::max(0, m_index - extra);
}
