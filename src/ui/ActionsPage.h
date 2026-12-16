#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QThreadPool>
#include <QWidget>

#include <functional>
#include <optional>

#include "ai/ActionRegistry.h"
#include "ai/TemplateRenderer.h"

class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QTimer;
class QGridLayout;

// Settings page for the AI actions, for all projects or for the open one.
//
// Edits are kept until save(). Reset, delete, new and import are saved at once.
// All files are read and written on another thread.
class ActionsPage : public QWidget {
    Q_OBJECT

public:
    explicit ActionsPage(QWidget *parent = nullptr);
    ~ActionsPage() override;

    // Reads the actions. The preview uses the values of current.
    void setContext(const TemplateContext &current);

    // Whether all edits can be saved. Otherwise shows the first that cannot.
    bool checkEdits();
    void save(const std::function<void(bool saved)> &done);

    // Without the dialogs that ask for a file.
    void exportTo(const QString &path, const QStringList &ids);
    void importFrom(const QString &path);

private:
    struct Registries {
        ActionRegistry global; // without the project
        std::optional<ActionRegistry> project;

        ActionRegistry &of(ActionLayer layer)
        {
            return layer == ActionLayer::Global ? global : *project;
        }
    };
    struct Field {
        QString name; // in the JSON of an action
        QWidget *editor;
        QPushButton *origin; // "Reset", or where the value comes from
        QLabel *problem;
        std::function<QJsonValue()> read;
        std::function<void(const QJsonValue &)> write;
    };
    using Work = std::function<QString(Registries &)>; // returns what went wrong
    using Done = std::function<void(const QString &problem)>;

    QWidget *createForm();
    void addField(QGridLayout *form, const QString &name, const QString &label, QWidget *editor,
                  const std::function<QJsonValue()> &read,
                  const std::function<void(const QJsonValue &)> &write);

    // Runs work on copies of the registries on another thread, then shows the result.
    void run(const Work &work, const Done &done = {});
    void dropSavedEdits();

    const ActionRegistry *registry() const; // of the shown layer
    const ActionRegistry::Entry *currentEntry() const;
    QString currentId() const;
    bool isCustomHere(const ActionRegistry::Entry &entry) const;
    QStringList changedHere(const ActionRegistry::Entry &entry) const; // with unsaved ones
    // The fields as they are shown, with unsaved edits.
    QJsonObject shownFields(ActionLayer layer, const ActionRegistry::Entry &entry) const;
    ActionProblems problemsOf(const ActionRegistry::Entry &entry) const;

    void setLayer(ActionLayer layer);
    void fillList(const QString &selectedId);
    void updateListRow(int row);
    void showAction();
    void fieldEdited();
    void updateState();
    void updatePreview();
    void showNotice(const QString &text, bool warning = false);

    void resetField(const Field &field);
    void resetAction();
    void resetAll();
    void addAction(const QString &title, const QJsonObject &fields);
    void chooseExport(const QStringList &ids);

    TemplateContext m_current;
    std::optional<Registries> m_registries; // empty until they have been read
    ActionLayer m_layer = ActionLayer::Global;
    // Per layer: id to the fields that differ from the saved ones.
    QHash<ActionLayer, QHash<QString, QJsonObject>> m_edits;
    bool m_loading = false; // the form is being filled

    QRadioButton *m_global;
    QRadioButton *m_project;
    QListWidget *m_list;
    QWidget *m_formRows = nullptr;
    QList<Field> m_fields;
    QPlainTextEdit *m_template = nullptr;
    QString m_writtenTemplate; // exact, unlike what the widget returns
    QPlainTextEdit *m_preview = nullptr;
    QLabel *m_previewNote = nullptr;
    QLabel *m_state;
    QPushButton *m_reset;
    QWidget *m_newDefault; // "The default has changed"
    QPushButton *m_resetAll;
    QPushButton *m_export;
    QLabel *m_notice;
    QTimer *m_previewTimer;
    QThreadPool m_pool; // one thread, so that changes are saved in their order
};
