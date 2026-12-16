#pragma once

#include <QDialog>
#include <QList>
#include <QSet>

#include <optional>

#include "ai/ActionRegistry.h"

class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

// Shows the actions of a foreign file and lets the user choose some. Nothing is
// chosen at the start, and the choice is next to the full template, so that
// nobody imports text unseen.
class ActionImportDialog : public QDialog {
    Q_OBJECT

public:
    // The ids that each layer, or one below it, already knows. Without a project
    // projectIds is empty.
    ActionImportDialog(const QList<ParsedAction> &actions, const QSet<QString> &globalIds,
                       const std::optional<QSet<QString>> &projectIds, ActionLayer layer,
                       QWidget *parent = nullptr);

    ActionLayer layer() const;
    QList<ActionRegistry::ImportChoice> choices() const;

    // LineDiff::markHidden() for text of several lines.
    static QString markHidden(const QString &text, bool *hidden = nullptr);
    // What the action asks for, as one sentence per right.
    static QString rightsText(const Action &action);

private:
    enum class Choice { None, Import, Replace, Copy };

    bool isKnown(const QString &id) const;
    void forgetChoices(); // the other layer knows other ids
    void showAction(int index);
    void setChoice(int index, Choice choice);
    void updateRow(int index);

    QList<ParsedAction> m_actions;
    QList<Choice> m_choices; // one per action
    QSet<QString> m_globalIds;
    QSet<QString> m_projectIds;

    QComboBox *m_layer;
    QListWidget *m_list;
    QLabel *m_title;
    QLabel *m_id;
    QLabel *m_note;
    QPlainTextEdit *m_template;
    QLabel *m_rights;
    QComboBox *m_choice;
    QPushButton *m_import;
};
