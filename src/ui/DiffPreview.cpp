#include "DiffPreview.h"

#include "app/DockTitleBar.h"
#include "app/FileIconProvider.h"
#include "app/SettingsDialog.h"
#include "editor/OverlayScrollBar.h"

#include <QAction>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStyle>
#include <QTextBlock>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {

// How long a new diff has to be on screen before the buttons work, so that a
// click meant for the one before it (or a double click) does not decide.
constexpr int kSettleMs = 500;

// A single line that keeps both ends of a long path visible.
class PathLabel : public QLabel {
public:
    using QLabel::QLabel;

    QSize minimumSizeHint() const override
    {
        return {0, QLabel::minimumSizeHint().height()};
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setPen(palette().color(foregroundRole()));
        painter.drawText(contentsRect(), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                         fontMetrics().elidedText(text(), Qt::ElideMiddle, contentsRect().width()));
    }
};

QString counted(int count, const QString &one, const QString &many)
{
    return QStringLiteral("%1 %2").arg(QString::number(count), count == 1 ? one : many);
}

} // namespace

// The unified diff: read-only text with a row color per kind and a gutter with
// the line numbers before and after. Paints visible rows only. The colors come
// from the stylesheet.
class DiffView : public QPlainTextEdit {
    Q_OBJECT
    Q_PROPERTY(QColor addedColor MEMBER m_addedColor)
    Q_PROPERTY(QColor removedColor MEMBER m_removedColor)

public:
    explicit DiffView(QWidget *parent)
        : QPlainTextEdit(parent)
        , m_gutter(new Gutter(this))
    {
        setObjectName(QStringLiteral("diffPreviewText"));
        setVerticalScrollBar(new OverlayScrollBar(Qt::Vertical, this));
        setHorizontalScrollBar(new OverlayScrollBar(Qt::Horizontal, this));
        setReadOnly(true);
        setUndoRedoEnabled(false);
        setFrameShape(QFrame::NoFrame);
        setLineWrapMode(QPlainTextEdit::NoWrap);
        connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &rect, int dy) {
            if (dy != 0)
                m_gutter->scroll(0, dy);
            else
                m_gutter->update(0, rect.y(), m_gutter->width(), rect.height());
        });
    }

    void setDiff(const LineDiff &diff)
    {
        m_lines = diff.lines;
        int last = 1;
        for (const LineDiff::Line &line : std::as_const(m_lines))
            last = std::max({last, line.oldLine, line.newLine});
        setFont(SettingsDialog::editorFont());
        const int digit = fontMetrics().horizontalAdvance(QLatin1Char('9'));
        setTabStopDistance(digit * SettingsDialog::editorTabWidth());
        m_numberWidth = digit * int(QString::number(last).size());
        m_signWidth = digit * 2;
        setViewportMargins(gutterWidth(), 0, 0, 0);
        setPlainText(diff.text);
        placeGutter();
        m_gutter->update();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QPlainTextEdit::resizeEvent(event);
        placeGutter();
    }

    void paintEvent(QPaintEvent *event) override
    {
        {
            QPainter painter(viewport());
            forEachRow(event->rect(), [&](const LineDiff::Line &line, int top, int height) {
                fillRow(painter, line.kind, QRect(0, top, viewport()->width(), height));
            });
        }
        QPlainTextEdit::paintEvent(event); // the text goes on top
    }

private:
    class Gutter : public QWidget {
    public:
        explicit Gutter(DiffView *view)
            : QWidget(view)
            , m_view(view)
        {}

    protected:
        void paintEvent(QPaintEvent *event) override
        {
            m_view->paintGutter(event);
        }

    private:
        DiffView *m_view;
    };

    static constexpr int kGap = 8;

    int gutterWidth() const
    {
        return kGap + m_numberWidth + kGap + m_numberWidth + kGap + m_signWidth;
    }

    void placeGutter()
    {
        const QRect area = contentsRect();
        m_gutter->setGeometry(area.left(), area.top(), gutterWidth(), area.height());
    }

    template <typename Visit>
    void forEachRow(const QRect &area, Visit visit) const
    {
        QTextBlock block = firstVisibleBlock();
        qreal top = blockBoundingGeometry(block).translated(contentOffset()).top();
        while (block.isValid() && block.blockNumber() < m_lines.size() && top <= area.bottom()) {
            const qreal bottom = top + blockBoundingRect(block).height();
            if (bottom >= area.top())
                visit(m_lines.at(block.blockNumber()), qRound(top), qRound(bottom) - qRound(top));
            block = block.next();
            top = bottom;
        }
    }

    void fillRow(QPainter &painter, LineDiff::Kind kind, const QRect &row) const
    {
        if (kind == LineDiff::Kind::Added)
            painter.fillRect(row, m_addedColor);
        else if (kind == LineDiff::Kind::Removed)
            painter.fillRect(row, m_removedColor);
        else if (kind == LineDiff::Kind::Gap)
            painter.fillRect(row, QGuiApplication::palette().alternateBase());
    }

    void paintGutter(QPaintEvent *event)
    {
        QPainter painter(m_gutter);
        painter.setFont(font());
        const QColor quiet = QGuiApplication::palette().color(QPalette::PlaceholderText);
        const QColor strong = QGuiApplication::palette().color(QPalette::Text);
        const int newLeft = kGap + m_numberWidth + kGap;
        const int signLeft = newLeft + m_numberWidth + kGap;
        forEachRow(event->rect(), [&](const LineDiff::Line &line, int top, int height) {
            fillRow(painter, line.kind, QRect(0, top, m_gutter->width(), height));
            painter.setPen(quiet);
            if (line.oldLine > 0)
                painter.drawText(QRect(kGap, top, m_numberWidth, height), Qt::AlignRight,
                                 QString::number(line.oldLine));
            if (line.newLine > 0)
                painter.drawText(QRect(newLeft, top, m_numberWidth, height), Qt::AlignRight,
                                 QString::number(line.newLine));
            // Signs too, since colors alone do not tell everybody enough.
            QChar sign;
            if (line.kind == LineDiff::Kind::Added)
                sign = QLatin1Char('+');
            else if (line.kind == LineDiff::Kind::Removed)
                sign = QChar(0x2212);
            else if (line.kind == LineDiff::Kind::Gap)
                sign = QChar(0x22EF);
            if (sign.isNull())
                return;
            if (line.kind != LineDiff::Kind::Gap)
                painter.setPen(strong);
            painter.drawText(QRect(signLeft, top, m_signWidth, height), Qt::AlignLeft, sign);
        });
    }

    Gutter *m_gutter;
    QList<LineDiff::Line> m_lines; // one per block
    QColor m_addedColor;
    QColor m_removedColor;
    int m_numberWidth = 0;
    int m_signWidth = 0;
};

DiffPreview::DiffPreview(EditApproval *approval, QWidget *parent)
    : QDockWidget(tr("Suggested changes"), parent)
    , m_approval(approval)
    , m_summary(new QLabel(this))
    , m_files(new QListWidget(this))
    , m_pathLabel(new PathLabel(this))
    , m_details(new QLabel(this))
    , m_note(new QLabel(this))
    , m_view(new DiffView(this))
    , m_reject(new QPushButton(tr("Reject"), this))
    , m_update(new QPushButton(tr("Update"), this))
    , m_accept(new QPushButton(tr("Accept"), this))
    , m_settle(new QTimer(this))
{
    setObjectName(QStringLiteral("DiffPreview"));
    setFeatures(features() & ~QDockWidget::DockWidgetFloatable);
    auto *titleBar =
        new DockTitleBar(this, tr("Suggested changes"), QStringLiteral("chevron-down"));
    titleBar->setProperty("roundedTop", true); // no switcher above it
    setTitleBarWidget(titleBar);
    m_summary->setObjectName(QStringLiteral("diffPreviewMeta"));
    titleBar->addWidget(m_summary);

    m_files->setObjectName(QStringLiteral("diffPreviewFiles"));
    m_files->setFixedWidth(200);
    m_files->setTextElideMode(Qt::ElideMiddle);
    m_files->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_files->setIconSize(QSize(16, 16));

    // Paths and plugin ids come from outside: never interpret them as HTML.
    for (QLabel *label : {m_summary, m_pathLabel, m_details, m_note})
        label->setTextFormat(Qt::PlainText);
    m_pathLabel->setObjectName(QStringLiteral("diffPreviewPath"));
    m_details->setObjectName(QStringLiteral("diffPreviewMeta"));
    m_note->setObjectName(QStringLiteral("diffPreviewNote"));
    m_note->setWordWrap(true);

    m_reject->setObjectName(QStringLiteral("diffPreviewReject"));
    m_reject->setToolTip(tr("Discard everything suggested for this file"));
    m_update->setObjectName(QStringLiteral("diffPreviewUpdate"));
    m_update->setToolTip(tr("Fit the suggestion to the changed file and show the new diff"));
    m_accept->setObjectName(QStringLiteral("accentButton"));
    m_accept->setToolTip(tr("Put the change in the editor; you save it yourself"));
    for (QPushButton *button : {m_reject, m_update, m_accept})
        button->setFocusPolicy(Qt::TabFocus); // a click leaves the focus in the editor

    auto *header = new QHBoxLayout;
    header->setSpacing(8);
    header->addWidget(m_pathLabel);
    header->addWidget(m_details);
    header->addStretch(1);
    header->addWidget(m_reject);
    header->addWidget(m_update);
    header->addWidget(m_accept);

    auto *frame = new QFrame(this);
    frame->setObjectName(QStringLiteral("diffPreviewFrame"));
    auto *frameLayout = new QVBoxLayout(frame);
    frameLayout->setContentsMargins(1, 4, 1, 4); // keeps the rounded corners
    frameLayout->addWidget(m_view);

    auto *right = new QVBoxLayout;
    right->setSpacing(8);
    right->addLayout(header);
    right->addWidget(m_note);
    right->addWidget(frame, 1);

    auto *body = new QWidget(this);
    body->setObjectName(QStringLiteral("dockIsland"));
    body->setAttribute(Qt::WA_StyledBackground, true);
    auto *layout = new QHBoxLayout(body);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(8);
    layout->addWidget(m_files);
    layout->addLayout(right, 1);
    setWidget(body);

    m_settle->setSingleShot(true);
    m_settle->setInterval(kSettleMs);
    connect(m_settle, &QTimer::timeout, this, &DiffPreview::updateButtons);
    connect(m_files, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < m_changes.size())
            showChange(m_changes.at(row));
    });
    connect(m_reject, &QPushButton::clicked, this, [this] { m_approval->reject(m_path); });
    connect(m_update, &QPushButton::clicked, this, [this] { m_approval->update(m_path); });
    connect(m_accept, &QPushButton::clicked, this,
            [this] { m_approval->accept(m_path, m_revision); });
    connect(m_approval, &EditApproval::changed, this, &DiffPreview::refresh);
    refresh();
}

void DiffPreview::refresh()
{
    const bool wasEmpty = m_changes.isEmpty();
    const int oldRow = m_files->currentRow();
    m_changes = m_approval->pending();
    // With nothing to decide the panel has nothing to show either.
    toggleViewAction()->setEnabled(!m_changes.isEmpty());
    if (m_changes.isEmpty()) {
        hide();
        const QSignalBlocker blocker(m_files);
        m_files->clear();
        m_path.clear();
        m_view->setDiff({}); // frees the text
        return;
    }

    int blocks = 0;
    int row = -1;
    {
        const QSignalBlocker blocker(m_files);
        m_files->clear();
        for (qsizetype i = 0; i < m_changes.size(); ++i) {
            const EditApproval::Change &change = m_changes.at(i);
            blocks += std::max(1, change.diff.blocks); // a new file may be empty
            const QString path = LineDiff::markHidden(change.path);
            auto *item = new QListWidgetItem(FileIconProvider::fileIcon(change.path), path);
            item->setToolTip(path.toHtmlEscaped());
            m_files->addItem(item);
            if (change.path == m_path)
                row = int(i);
        }
        if (row < 0) // decided: go on with the one that took its place
            row = std::clamp(oldRow, 0, int(m_changes.size()) - 1);
        m_files->setCurrentRow(row);
    }
    m_files->setVisible(m_changes.size() > 1);
    m_summary->setText(tr("%1 in %2").arg(counted(blocks, tr("change"), tr("changes")),
                                          counted(int(m_changes.size()), tr("file"), tr("files"))));
    showChange(m_changes.at(row));
    if (wasEmpty)
        show();
}

void DiffPreview::showChange(const EditApproval::Change &change)
{
    using State = EditApproval::State;
    if (change.revision != m_revision || change.path != m_path) {
        m_path = change.path;
        m_revision = change.revision;
        m_view->setDiff(change.diff);
        m_settle->start();
    }

    bool hidden = change.diff.hiddenCharacters;
    const QString path = LineDiff::markHidden(change.path, &hidden);
    m_pathLabel->setText(path);
    m_pathLabel->setToolTip(path.toHtmlEscaped());
    m_details->setText(tr("+%1 −%2 by %3")
                           .arg(QString::number(change.diff.added),
                                QString::number(change.diff.removed), change.pluginId));

    QStringList notes;
    if (change.state == State::Blocked)
        notes << tr("This path can no longer be used.");
    else if (change.state == State::Conflict)
        notes << (change.canUpdate
                      ? tr("The file has changed.")
                      : tr("The file has changed and the suggestion no longer fits."));
    if (change.affectsTools)
        notes << tr("This file can change how tools behave.");
    if (hidden)
        notes << tr("Hidden characters are shown as [U+…].");
    const bool warning = !notes.isEmpty();
    if (change.newFile)
        notes.prepend(tr("New file."));
    m_note->setText(notes.join(QLatin1Char(' ')));
    m_note->setVisible(!notes.isEmpty());
    if (m_note->property("warning").toBool() != warning) {
        m_note->setProperty("warning", warning);
        m_note->style()->unpolish(m_note);
        m_note->style()->polish(m_note);
    }

    m_accept->setVisible(change.state == State::Ready);
    m_update->setVisible(change.state == State::Conflict && change.canUpdate);
    updateButtons();
}

void DiffPreview::updateButtons()
{
    const bool settled = !m_settle->isActive();
    for (QPushButton *button : {m_reject, m_update, m_accept})
        button->setEnabled(settled);
}

#include "DiffPreview.moc"
