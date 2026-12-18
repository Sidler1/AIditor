#pragma once

#include <QDateTime>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextEdit>

#include <functional>
#include <optional>

#include "DiagnosticMarks.h"

class CompletionPopup;
class QFileSystemWatcher;
class QMenu;
class QTimer;
struct Language;
class SyntaxHighlighter;
class SyntaxService;

// Where the user was in a file: kept with the session and closed tabs.
// Lines and columns count from 0.
struct EditorPlace {
    int line = 0;
    int column = 0;
    int firstVisibleLine = 0;
    int group = 0; // index of the editor group, set by the window
};

// Core text editing widget. Currently backed by QPlainTextEdit; the public
// surface (load/save, file path, display name) is what the rest of the app
// depends on, so the backing implementation can be swapped later without
// touching callers.
class EditorWidget : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit EditorWidget(QWidget *parent = nullptr);

    QString filePath() const
    {
        return m_filePath;
    }
    QString displayName() const;
    // Distinguishes unsaved tabs in the tab bar (Untitled-1, Untitled-2…).
    void setUntitledNumber(int n)
    {
        m_untitledNumber = n;
    }

    bool loadFile(const QString &path);
    // Shows content as the file at path, which is not read and may be missing.
    void loadContent(const QString &path, const QByteArray &content);
    // The file was renamed or moved on disk to path: shows it under the new path
    // (title, language, file watch) without reading it, so unsaved edits and
    // the undo history stay.
    void setPathAfterRename(const QString &path);
    // Saves to the given path, or to the current file path if empty. Over its
    // own file it refuses if diskChangedSinceSync(), unless told to overwrite.
    enum class DiskChange { Refuse, Overwrite };
    bool saveFile(const QString &path = {}, DiskChange diskChange = DiskChange::Refuse);
    // True if the file at its own path is not what the tab last loaded or saved:
    // other bytes, or the file is back after it was deleted. A missing file is
    // no change.
    bool diskChangedSinceSync() const;
    // The user is asked about the file as it is on disk now: the watcher does
    // not ask about the same bytes again. Saving over them still asks.
    void noteDiskChangeAsked();
    // The file on disk when the tab last loaded, reloaded or saved it: its time of
    // change (invalid if there was no file) and its size (-1 then).
    QDateTime diskModifiedAtSync() const
    {
        return m_diskModified;
    }
    qint64 diskSizeAtSync() const
    {
        return m_diskSize;
    }
    // Asked with the target right before each save; false cancels it.
    using SaveCheck = std::function<bool(const QString &target)>;
    void setSaveCheck(SaveCheck check)
    {
        m_saveCheck = std::move(check);
    }

    // The text with "\n" at line ends. toPlainText() turns no-break spaces into
    // spaces, so it cannot tell whether two texts are the same.
    QString exactText() const;
    // Changes the text to newText in one undo step, where the two differ.
    void replaceText(const QString &newText);
    // False when the file exists but is write-protected; editing is still
    // allowed (the user can Save As), only in-place saving will fail.
    bool isFileWritable() const;

    // True for very large or minified files: syntax highlighting and word wrap
    // are disabled to keep the editor responsive (the file stays editable).
    bool isLargeFileMode() const { return m_degraded; }
    // Re-reads the file and marks it unmodified. The changed part is replaced in
    // one undo step, so undo gives the text before back as an unsaved change, and
    // the cursor stays on its line. Large-file mode and text that is not valid
    // UTF-8, before or after, load the text anew without undo.
    void reloadFromDisk();
    // The file was deleted on disk and has not come back. The tab counts as
    // modified meanwhile, so closing asks to save; whether the text itself was
    // edited is kept apart and decides what happens when the file comes back.
    bool isMissingOnDisk() const
    {
        return m_missingOnDisk;
    }

    // Line endings are detected on load and preserved on save (UTF-8 only).
    // In a file with more than one kind (LF, CRLF, lone CR) the lines keep
    // their ending; crlfLineEndings() is then true if CRLF is the most frequent.
    bool crlfLineEndings() const
    {
        return m_crlf;
    }
    bool mixedLineEndings() const
    {
        return m_mixedEndings;
    }
    // Converts all lines on the next save and ends the mixed state.
    void setCrlfLineEndings(bool crlf);
    void setWordWrap(bool enabled);

    // True when the file on disk was not valid UTF-8. The text is shown
    // (invalid bytes as U+FFFD) but the editor is read-only and saveFile()
    // refuses to write the mangled text back over the original.
    bool hasDecodeError() const
    {
        return m_decodeError;
    }
    // A UTF-8 BOM is stripped on load and restored on save.
    bool utf8Bom() const
    {
        return m_utf8Bom;
    }

    const Language *language() const
    {
        return m_language;
    }
    void setLanguage(const Language *language);

    // Indent width in columns; the pixel tab-stop distance is derived from it
    // and kept in step with the font (zoom, settings changes).
    void setTabWidth(int columns);

    // Indent style, used by Tab, Enter after an opener and indenting a selection.
    // In this order: the override of the file, tabs for a Makefile, the style the
    // first indented lines clearly use on load, and the "Indent with spaces" setting.
    void setIndentWithSpaces(bool spaces);
    void setIndentSpaces(int width); // override: spaces, width columns per level
    void setIndentTabs();            // override: tabs
    void clearIndentOverride();
    bool indentsWithSpaces() const
    {
        return m_indentSpaces;
    }
    // Columns of one indent level: the width of the override, else for a file
    // that indents with spaces the step it clearly uses most, else the tab width.
    int indentWidth() const
    {
        return m_indentWidth;
    }
    // The text that indents from column to the next level: one tab, or spaces up
    // to the next multiple of indentWidth().
    QString indentText(int column = 0) const;

    // Comments out the cursor line or the selected lines with the line comment
    // marker of the language, or, if all non-empty ones are commented, removes
    // the marker and one space after it. One undo step; does nothing in a
    // read-only file or a language without a marker.
    void toggleLineComment();

    // Line commands on the cursor line or all lines of the selection; a
    // selection that ends at the start of a line leaves that line out. Each is
    // one undo step, leaves the clipboard alone and does nothing in a read-only
    // file. The empty end after a final line break is no line for them.
    // Move: swap the lines with the one above or below, the selection moving
    // along; nothing at the start or end of the file.
    void moveLinesUp();
    void moveLinesDown();
    // Puts a copy of the lines below them; the selection moves to the copy.
    void duplicateLines();
    // Removes the lines; the cursor goes to the same column of the line below,
    // or of the line above if they were the last.
    void deleteLines();

    // Zoom is a window-wide point-size delta over the configured base font;
    // the window owns the level and applies it to every editor.
    void setBaseFont(const QFont &font);
    void setZoom(int steps);
    int zoom() const
    {
        return m_zoom;
    }

    // Search/replace, driven by the find bar. An empty term clears search.
    void setSearchTerm(const QString &term, bool caseSensitive, bool wholeWord = false,
                       bool regex = false);
    bool findNextMatch(bool backward = false);
    bool replaceCurrent(const QString &replacement);
    int replaceAll(const QString &replacement);
    void gotoLine(int line);
    void gotoPosition(LspPosition position);
    // Cursor and first visible line (group stays 0). applyPlace() clamps
    // them to the text, which may be shorter than when the place was taken.
    EditorPlace place() const;
    void applyPlace(const EditorPlace &place);

    // Language features, driven by the window's LanguageFeatures. An editor that
    // never gets these calls behaves as if they did not exist.
    //
    // Replaces all earlier diagnostics; the positions are those of the current text.
    void setDiagnostics(const QList<LspDiagnostic> &diagnostics);
    // Moves the cursor to the next diagnostic and returns its text, or an empty one.
    QString gotoNextDiagnostic();
    // Whether the signals hoverRequested() and definitionRequested() get an answer.
    void setCodeNavigation(bool available);
    // The answer to hoverRequested(); ignored if the mouse has moved on.
    void showHover(int offset, const LspHover &hover);
    // The characters after which typing asks for completions.
    void setCompletionTriggers(const QStringList &triggers);
    // Asks for completions at the caret with completionRequested(). Nothing
    // happens without code navigation or in a read-only file.
    void requestCompletion();
    // The answer to completionRequested(); ignored if the caret has left the
    // word since. Typing on filters the list here, without asking again.
    void showCompletion(int offset, const LspCompletion &completion);
    // The answer to completionRequested() was for an older text: asks again
    // if the list is still wanted.
    void retryCompletion(int offset);

    // Free space in pixels above the text and the line numbers, for a bar the
    // window lays over the top of the editor (the find bar). Scrolled text
    // stays where it is on screen; at the top of the file it moves down, so
    // the first line shows below the bar.
    void setTopMargin(int pixels);
    int topMargin() const
    {
        return m_topMargin;
    }

    int lineNumberAreaWidth() const;
    void lineNumberAreaPaintEvent(QPaintEvent *event);

signals:
    void filePathChanged(const QString &path);
    void languageChanged(const Language *language);
    // current = 1-based index of the match the cursor is on (0 if none).
    void searchMatchesChanged(int current, int total);
    // External (on-disk) changes; auto-reload happens only when the
    // document has no unsaved edits.
    void reloadedFromDisk();
    void externalChangeConflict();
    void fileRemovedFromDisk();
    // File/folder drops are an app concern (open them), not a text insert.
    void urlsDropped(const QList<QUrl> &urls);
    void lineEndingChanged(bool crlf);
    // indentsWithSpaces() or indentWidth() changed.
    void indentStyleChanged();
    // BOM presence or decode-error state changed (load, reload).
    void encodingChanged();
    // Ctrl+wheel over this editor; the window applies the delta to all tabs.
    void zoomRequested(int steps);
    // Escape pressed in the editor; the window closes the find bar if open.
    void escapePressed();
    // The mouse rests on the character at offset.
    void hoverRequested(int offset);
    // Ctrl+click on the character at offset.
    void definitionRequested(int offset);
    // Completions are wanted for the caret at offset.
    void completionRequested(int offset);
    // The context menu is about to open; receivers may append entries.
    void contextMenuRequested(QMenu *menu);

protected:
    bool viewportEvent(QEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void changeEvent(QEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    bool canInsertFromMimeData(const QMimeData *source) const override;
    void insertFromMimeData(const QMimeData *source) override;

private:
    void setFilePath(const QString &path);
    QString decodeDiskContent();
    void noteLineEndings(QStringView text);
    void setLineEndingState(bool crlf, bool mixed, char newEnding);
    QString withKeptLineEndings(const QString &text) const;
    void applyDegradedMode();
    static bool exceedsDegradedThreshold(const QByteArray &bytes);
    void trimTrailingWhitespace();
    void updateLineNumberAreaWidth();
    void updateLineNumberAreaGeometry();
    void updateLineNumberArea(const QRect &rect, int dy);
    QTextBlock lastVisibleBlock() const;
    void updateSyntaxText(int position, int removed, int added);
    void updateSyntaxColors();
    void updateVisibleMarks();
    void updateDiagnosticSelections();
    int offsetUnder(QPoint point) const;
    void showCodeTooltip(const LspHover &hover);
    void updateLinkCursor(QPoint point, Qt::KeyboardModifiers modifiers);
    bool handleCompletionKey(QKeyEvent *event);
    void requestCompletionAfter(const QString &typed);
    void updateCompletion();
    void placeCompletion();
    void acceptCompletion();
    void cancelCompletion();
    void updateSearchHighlights();
    void recountSearchMatches();
    QString plainTextSnapshot();
    void applyExtraSelections();
    void rebuildSearchPattern();
    bool searchActive() const;
    QString expandReplacement(const QRegularExpressionMatch &match,
                              const QString &replacement) const;
    bool handleAutoPair(QKeyEvent *event);
    bool handleAutoIndent(QKeyEvent *event);
    bool handleIndent(QKeyEvent *event);
    void indentSelection(bool outdent);
    // The lines of the line commands; false if none or the file is read-only.
    bool selectedLines(QTextBlock *first, QTextBlock *last) const;
    // Replaces from..to with text in one undo step and moves the selection by shift.
    void replaceLines(int from, int to, const QString &text, int shift);
    void updateBracketMatch();
    enum class IndentChoice { None, Spaces, Tabs };
    void detectIndentStyle();
    void updateIndentStyle();
    int columnAfter(const QString &text) const;
    void applyTabStopDistance();
    void watchCurrentFile();
    void handleExternalChange();
    void clearMissingOnDisk();
    void noteDiskState(const QString &path);

    QString m_filePath;
    QWidget *m_lineNumberArea;
    int m_topMargin = 0;
    SyntaxHighlighter *m_highlighter;
    SyntaxService *m_syntax = nullptr; // created for the first language with a grammar
    int m_syntaxLength = -1;           // of the text m_syntax knows; -1: no grammar
    const Language *m_language = nullptr;
    QString m_searchTerm;
    bool m_searchCaseSensitive = false;
    bool m_searchWholeWord = false;
    bool m_searchRegex = false;
    QRegularExpression m_searchRe; // compiled from term + flags; invalid = no matches
    QList<QTextEdit::ExtraSelection> m_searchSelections;
    QList<QTextEdit::ExtraSelection> m_bracketSelections;
    QList<QTextEdit::ExtraSelection> m_diagnosticSelections; // visible lines only
    DiagnosticMarks m_diagnostics;
    bool m_codeNavigation = false;
    int m_hoverOffset = -1; // the character the tooltip is about; -1: none
    QPoint m_hoverPoint;    // in the viewport
    CompletionPopup *m_completion = nullptr; // created for the first answer
    QStringList m_completionTriggers;
    // Completion runs while the caret stays behind m_completionStart on its line,
    // with only identifier characters between them.
    int m_completionStart = -1; // -1: no completion
    int m_completionAsked = -1; // the caret of the request on its way; -1: none
    int m_completionLine = 0;   // length of the line when the shown list was asked for
    int m_completionCaret = 0;  // the caret then
    QFileSystemWatcher *m_watcher;
    QTimer *m_externalChangeTimer;
    QTimer *m_diagnosticTimer; // marks again after the changes of one key
    QTimer *m_searchCountTimer = nullptr;
    QTimer *m_searchHighlightTimer = nullptr;
    // One exactText() copy shared by the search paths (find, count, replace),
    // so all of them see U+00A0 as it is; walking the fragment tree costs
    // ~8ms on a 200k-line file. Invalidated on every document change.
    // Positions line up with document positions.
    QString m_plainTextCache;
    bool m_plainTextCacheValid = false;
    // Raw bytes as last synced with disk; distinguishes real external edits
    // from our own atomic saves and spurious watcher events.
    QByteArray m_diskContent;
    QDateTime m_diskModified; // see diskModifiedAtSync()
    qint64 m_diskSize = -1;
    // Bytes on disk the user was asked about on Save; none until then.
    std::optional<QByteArray> m_askedDiskContent;
    SaveCheck m_saveCheck;
    QFont m_baseFont;
    qreal m_gutterAscent = 0; // of the font of the gutter, which is the code font
    int m_lastCursorBlock = -1; // gutter repaints only on line changes
    int m_zoom = 0;
    int m_untitledNumber = 0;
    bool m_crlf = false;
    bool m_mixedEndings = false;
    // Ending of new and changed lines in a mixed file: 'n' LF, 'c' CRLF, 'r' CR.
    char m_newLineEnding = 'n';
    int m_tabWidth = 4;
    bool m_spacesSetting = true;
    IndentChoice m_detectedIndent = IndentChoice::None;
    int m_detectedWidth = 0; // of one level of spaces in the file; 0: unclear
    IndentChoice m_indentOverride = IndentChoice::None;
    int m_overrideWidth = 4;
    bool m_indentSpaces = true; // in effect
    int m_indentWidth = 4;      // in effect
    bool m_utf8Bom = false;
    bool m_decodeError = false;
    bool m_degraded = false;
    // While the file is missing: whether the text was edited before it went,
    // and else the text then, to tell edits made meanwhile.
    bool m_missingOnDisk = false;
    bool m_editedBeforeMissing = false;
    QString m_textWhenMissing;
};
