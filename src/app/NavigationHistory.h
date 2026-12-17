#pragma once

#include <QList>
#include <QString>

#include <optional>

// A place in a file: zero-based line and column.
struct NavigationPlace {
    QString path;
    int line = 0;
    int column = 0;

    bool operator==(const NavigationPlace &) const = default;
};

// The places of back and forward navigation, without any widget.
//
// The caller records the place the user leaves on each jump. back() and
// forward() take the place the user is at now, so that the way back
// returns there.
class NavigationHistory
{
public:
    static constexpr int kMaxPlaces = 50;
    // A place this many lines or fewer from the last one in the same file
    // replaces it instead of adding a new one.
    static constexpr int kNearLines = 5;

    // Records a place the user leaves. After going back, the places ahead
    // are dropped.
    void record(const NavigationPlace &place);

    // The place to go to, or nothing. current is the place the user is at.
    std::optional<NavigationPlace> back(const NavigationPlace &current);
    std::optional<NavigationPlace> forward(const NavigationPlace &current);

    bool canGoBack() const;
    bool canGoForward() const;

    // Drops the places in a deleted file, or in a deleted folder and below.
    void removeFile(const QString &path);
    // Moves the places of a renamed file, or of a renamed folder and below.
    void renameFile(const QString &oldPath, const QString &newPath);
    // Follows an edit at line of path that removed removedLines line breaks
    // and added addedLines. Places in removed lines move to line.
    void adjustLines(const QString &path, int line, int removedLines, int addedLines);

    void clear();

private:
    static bool isNear(const NavigationPlace &a, const NavigationPlace &b);
    // Drops the entries not in keep, merges near neighbours and moves m_index.
    void compact(const QList<bool> &keep);
    void trim();

    QList<NavigationPlace> m_places;
    // With m_onPlace, the entry the user is at. Without it, the user stands
    // before this entry: at the end at a place not stored yet, else between
    // two entries because the one the user was at was removed.
    int m_index = 0;
    bool m_onPlace = false;
};
