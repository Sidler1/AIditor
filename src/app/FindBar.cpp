#include "FindBar.h"

#include <QAction>
#include <QGraphicsDropShadowEffect>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QStyle>
#include <QToolButton>

FindBar::FindBar(QWidget *parent)
    : QWidget(parent)
    , m_find(new QLineEdit(this))
    , m_replace(new QLineEdit(this))
    , m_matches(new QLabel(m_find))
    , m_replaceRow(new QWidget(this))
{
    setObjectName(QStringLiteral("findBar"));
    // The bar overlays the editor, so the stylesheet background must paint
    // (plain QWidget subclasses skip it otherwise).
    setAttribute(Qt::WA_StyledBackground, true);
    // Soft elevation so the bar reads as floating over the code (IntelliJ's
    // search). Shadow tone from the palette; alpha keeps it subtle.
    auto *shadow = new QGraphicsDropShadowEffect(this);
    shadow->setBlurRadius(12);
    shadow->setOffset(0, 2);
    QColor shadowColor = palette().color(QPalette::Shadow);
    shadowColor.setAlpha(90);
    shadow->setColor(shadowColor);
    setGraphicsEffect(shadow);

    m_find->setPlaceholderText(tr("Find"));
    m_replace->setPlaceholderText(tr("Replace"));

    // Case / whole-word / regex toggles live inside the field's trailing edge
    // (IntelliJ-style); the checked state swaps in the accent icon variant.
    const auto toggle = [this](const char *iconName, const QString &tip) {
        QIcon icon(QStringLiteral(":/theme/icons/") + QLatin1String(iconName) +
                   QStringLiteral(".svg"));
        icon.addFile(QStringLiteral(":/theme/icons/") + QLatin1String(iconName) +
                         QStringLiteral("-on.svg"),
                     QSize(), QIcon::Normal, QIcon::On);
        QAction *action = m_find->addAction(icon, QLineEdit::TrailingPosition);
        action->setCheckable(true);
        action->setToolTip(tip);
        return action;
    };
    // Added in reverse: the first trailing action sits rightmost, and the
    // expected reading order is Aa | ab| | .* left-to-right.
    m_regexAction = toggle("regex", tr("Use regular expression"));
    m_wholeWordAction = toggle("whole-word", tr("Match whole word"));
    m_caseAction = toggle("match-case", tr("Match case"));

    auto *previousButton = new QToolButton(this);
    previousButton->setIcon(QIcon(QStringLiteral(":/theme/icons/arrow-up.svg")));
    previousButton->setToolTip(tr("Previous match (Shift+F3)"));
    auto *nextButton = new QToolButton(this);
    nextButton->setIcon(QIcon(QStringLiteral(":/theme/icons/arrow-down.svg")));
    nextButton->setToolTip(tr("Next match (F3)"));
    auto *closeButton = new QToolButton(this);
    closeButton->setIcon(QIcon(QStringLiteral(":/theme/icons/close.svg")));
    closeButton->setToolTip(tr("Close (Escape)"));
    const QSize iconSize(12, 12);
    previousButton->setIconSize(iconSize);
    nextButton->setIconSize(iconSize);
    closeButton->setIconSize(iconSize);

    // The match counter lives inside the find field's right end, just before
    // the in-field toggles (IntelliJ-style); positionMatchCounter() keeps it
    // glued there and reserves text margins for it.
    m_matches->setObjectName(QStringLiteral("findMatches"));
    m_matches->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_matches->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_find->installEventFilter(this);

    // Trailing controls of the find row: the prev/next pair as one unit, then
    // close pushed to the right edge.
    auto *findTrailer = new QWidget(this);
    auto *trailerLayout = new QHBoxLayout(findTrailer);
    trailerLayout->setContentsMargins(0, 0, 0, 0);
    trailerLayout->setSpacing(0);
    trailerLayout->addWidget(previousButton);
    trailerLayout->addWidget(nextButton);
    trailerLayout->addStretch(1);
    trailerLayout->addWidget(closeButton);

    // Right-aligned so Replace All's outer edge shares the close button's
    // grid column edge above.
    auto *replaceButton = new QPushButton(tr("Replace"), m_replaceRow);
    auto *replaceAllButton = new QPushButton(tr("Replace all"), m_replaceRow);
    auto *replaceLayout = new QHBoxLayout(m_replaceRow);
    replaceLayout->setContentsMargins(0, 0, 0, 0);
    replaceLayout->setSpacing(6);
    replaceLayout->addStretch(1);
    replaceLayout->addWidget(replaceButton);
    replaceLayout->addWidget(replaceAllButton);

    // Column 0 holds both fields, so their edges align exactly; the trailing
    // clusters share column 1.
    auto *grid = new QGridLayout(this);
    grid->setContentsMargins(8, 5, 8, 5);
    grid->setHorizontalSpacing(4); // count visually attached to the field
    grid->setVerticalSpacing(5);
    grid->addWidget(m_find, 0, 0);
    grid->addWidget(findTrailer, 0, 1);
    grid->addWidget(m_replace, 1, 0);
    grid->addWidget(m_replaceRow, 1, 1);
    grid->setColumnStretch(0, 1);

    connect(m_find, &QLineEdit::textChanged, this, &FindBar::emitSearchChanged);
    connect(m_caseAction, &QAction::toggled, this, &FindBar::emitSearchChanged);
    connect(m_wholeWordAction, &QAction::toggled, this, &FindBar::emitSearchChanged);
    connect(m_regexAction, &QAction::toggled, this, &FindBar::emitSearchChanged);
    // Enter = next, Shift+Enter = previous (returnPressed fires for both).
    connect(m_find, &QLineEdit::returnPressed, this, [this] {
        const bool backward = QGuiApplication::keyboardModifiers() & Qt::ShiftModifier;
        emit findRequested(backward);
    });
    connect(previousButton, &QToolButton::clicked, this, [this] { emit findRequested(true); });
    connect(nextButton, &QToolButton::clicked, this, [this] { emit findRequested(false); });
    connect(closeButton, &QToolButton::clicked, this, &FindBar::closeRequested);
    connect(m_replace, &QLineEdit::returnPressed, this,
            [this] { emit replaceRequested(m_replace->text()); });
    connect(replaceButton, &QPushButton::clicked, this,
            [this] { emit replaceRequested(m_replace->text()); });
    connect(replaceAllButton, &QPushButton::clicked, this,
            [this] { emit replaceAllRequested(m_replace->text()); });

    setMatchCount(0, -1);
}

QString FindBar::searchTerm() const
{
    return m_find->text();
}

bool FindBar::caseSensitive() const
{
    return m_caseAction->isChecked();
}

bool FindBar::wholeWord() const
{
    return m_wholeWordAction->isChecked();
}

bool FindBar::regex() const
{
    return m_regexAction->isChecked();
}

void FindBar::emitSearchChanged()
{
    // Flag an invalid regex so the field can show it (and so the editor isn't
    // handed a pattern that matches nothing without explanation).
    bool invalid = false;
    if (m_regexAction->isChecked() && !m_find->text().isEmpty())
        invalid = !QRegularExpression(m_find->text()).isValid();
    // Repolish only when the property flips — it restyles the whole widget
    // and this runs on every find-field keystroke.
    if (m_find->property("invalid").toBool() != invalid) {
        m_find->setProperty("invalid", invalid);
        m_find->style()->unpolish(m_find);
        m_find->style()->polish(m_find);
    }

    emit searchChanged(m_find->text(), m_caseAction->isChecked(), m_wholeWordAction->isChecked(),
                       m_regexAction->isChecked());
}

void FindBar::open(bool withReplace, const QString &initialText)
{
    m_replace->setVisible(withReplace);
    m_replaceRow->setVisible(withReplace);
    show();
    if (!initialText.isEmpty()) {
        // Quietly: textChanged would emit searchChanged a first time,
        // doubling the document scan with the emit below.
        const QSignalBlocker blocker(m_find);
        m_find->setText(initialText);
    }
    m_find->selectAll();
    m_find->setFocus();
    emitSearchChanged();
}

void FindBar::setMatchCount(int current, int total)
{
    const bool none = total == 0 && !m_find->text().isEmpty();
    if (total < 0 || m_find->text().isEmpty())
        m_matches->setText(QString());
    else if (none)
        m_matches->setText(tr("No results"));
    else if (current > 0)
        m_matches->setText(QStringLiteral("%1/%2").arg(current).arg(total)); // on a match
    else
        m_matches->setText(total == 1 ? tr("1 match") : tr("%1 matches").arg(total));
    // "No results" turns danger-red (styled via the dynamic property).
    if (m_matches->property("noResults").toBool() != none) {
        m_matches->setProperty("noResults", none);
        m_matches->style()->unpolish(m_matches);
        m_matches->style()->polish(m_matches);
    }
    positionMatchCounter();
}

void FindBar::positionMatchCounter()
{
    const bool hasText = !m_matches->text().isEmpty();
    m_matches->setVisible(hasText);
    if (!hasText) {
        if (!m_find->textMargins().isNull())
            m_find->setTextMargins(0, 0, 0, 0);
        return;
    }
    // The three trailing toggle actions reserve their own text space; the
    // counter sits immediately left of them. Their footprint matches
    // QLineEdit's side-widget metrics (icon + 6px frame each).
    const int toggleWidth =
        3 * (m_find->style()->pixelMetric(QStyle::PM_SmallIconSize, nullptr, m_find) + 6);
    m_matches->adjustSize();
    const int x = m_find->width() - toggleWidth - m_matches->width() - 2;
    const int y = (m_find->height() - m_matches->height()) / 2;
    m_matches->move(qMax(8, x), y);
    // Reserve the counter's own footprint so a long term can't run under it
    // (only when it changes — setTextMargins relayouts unconditionally).
    const QMargins margins(0, 0, m_matches->width() + 4, 0);
    if (m_find->textMargins() != margins)
        m_find->setTextMargins(margins);
}

bool FindBar::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_find && event->type() == QEvent::Resize)
        positionMatchCounter();
    return QWidget::eventFilter(watched, event);
}

void FindBar::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        emit closeRequested();
        return;
    }
    QWidget::keyPressEvent(event);
}
