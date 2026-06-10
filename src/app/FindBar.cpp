#include "FindBar.h"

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
#include <QVBoxLayout>

FindBar::FindBar(QWidget *parent)
    : QWidget(parent)
    , m_find(new QLineEdit(this))
    , m_replace(new QLineEdit(this))
    , m_caseButton(new QToolButton(this))
    , m_wholeWordButton(new QToolButton(this))
    , m_regexButton(new QToolButton(this))
    , m_matches(new QLabel(this))
    , m_replaceRow(new QWidget(this))
{
    setObjectName(QStringLiteral("findBar"));

    m_find->setPlaceholderText(tr("Find"));
    m_find->setClearButtonEnabled(true);
    m_replace->setPlaceholderText(tr("Replace"));

    const auto toggle = [](QToolButton *button, const QString &text, const QString &tip) {
        button->setObjectName(QStringLiteral("findToggle"));
        button->setText(text);
        button->setCheckable(true);
        button->setToolTip(tip);
    };
    toggle(m_caseButton, QStringLiteral("Aa"), tr("Match case"));
    toggle(m_wholeWordButton, QStringLiteral("W"), tr("Match whole word"));
    toggle(m_regexButton, QStringLiteral(".*"), tr("Use regular expression"));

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

    m_matches->setObjectName(QStringLiteral("findMatches"));
    m_matches->setMinimumWidth(90);

    auto *findRow = new QHBoxLayout;
    findRow->setContentsMargins(0, 0, 0, 0);
    findRow->setSpacing(6);
    findRow->addWidget(m_find, 1);
    findRow->addWidget(m_caseButton);
    findRow->addWidget(m_wholeWordButton);
    findRow->addWidget(m_regexButton);
    findRow->addWidget(previousButton);
    findRow->addWidget(nextButton);
    findRow->addWidget(m_matches);
    findRow->addWidget(closeButton);

    auto *replaceButton = new QPushButton(tr("Replace"), m_replaceRow);
    auto *replaceAllButton = new QPushButton(tr("Replace All"), m_replaceRow);
    auto *replaceLayout = new QHBoxLayout(m_replaceRow);
    replaceLayout->setContentsMargins(0, 0, 0, 0);
    replaceLayout->setSpacing(6);
    replaceLayout->addWidget(m_replace, 1);
    replaceLayout->addWidget(replaceButton);
    replaceLayout->addWidget(replaceAllButton);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 6, 8, 6);
    layout->setSpacing(6);
    layout->addLayout(findRow);
    layout->addWidget(m_replaceRow);

    connect(m_find, &QLineEdit::textChanged, this, &FindBar::emitSearchChanged);
    connect(m_caseButton, &QToolButton::toggled, this, &FindBar::emitSearchChanged);
    connect(m_wholeWordButton, &QToolButton::toggled, this, &FindBar::emitSearchChanged);
    connect(m_regexButton, &QToolButton::toggled, this, &FindBar::emitSearchChanged);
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
    return m_caseButton->isChecked();
}

bool FindBar::wholeWord() const
{
    return m_wholeWordButton->isChecked();
}

bool FindBar::regex() const
{
    return m_regexButton->isChecked();
}

void FindBar::emitSearchChanged()
{
    // Flag an invalid regex so the field can show it (and so the editor isn't
    // handed a pattern that matches nothing without explanation).
    bool invalid = false;
    if (m_regexButton->isChecked() && !m_find->text().isEmpty())
        invalid = !QRegularExpression(m_find->text()).isValid();
    m_find->setProperty("invalid", invalid);
    m_find->style()->unpolish(m_find);
    m_find->style()->polish(m_find);

    emit searchChanged(m_find->text(), m_caseButton->isChecked(), m_wholeWordButton->isChecked(),
                       m_regexButton->isChecked());
}

void FindBar::open(bool withReplace, const QString &initialText)
{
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
    if (total < 0 || m_find->text().isEmpty())
        m_matches->setText(QString());
    else if (total == 0)
        m_matches->setText(tr("No results"));
    else if (current > 0)
        m_matches->setText(tr("%1 of %2").arg(current).arg(total)); // on a match
    else
        m_matches->setText(total == 1 ? tr("1 match") : tr("%1 matches").arg(total));
}

void FindBar::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        emit closeRequested();
        return;
    }
    QWidget::keyPressEvent(event);
}
