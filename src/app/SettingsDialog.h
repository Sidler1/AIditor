#pragma once

#include <QDialog>

class QListWidget;

class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    explicit SettingsDialog(QWidget *parent = nullptr);

    void accept() override;

private:
    void addPath();
    void removeSelectedPaths();

    QListWidget *m_paths;
};
