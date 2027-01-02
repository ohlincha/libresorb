#pragma once
// The administrator's window: Usage log | Users | Problems | Settings, and Export CSV. A row of the usage log (or a
// problem) opens that session's whole log.
#include "core/usage.h"

#include <QDialog>

class QButtonGroup;
class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSettings;
class QStackedWidget;
class QTableWidget;

class AdminWindow : public QDialog {
    Q_OBJECT
public:
    AdminWindow(sorb::Session* session, QSettings* settings, QWidget* parent = nullptr);
    void showTab(int i);
    bool instrumentsChanged() const { return m_instrumentsChanged; }   // the serial ports were changed in Settings
    bool controlChanged() const { return m_controlChanged; }           // "Control" was switched in Settings

private:
    QWidget* buildUsage();
    QWidget* buildUsers();
    QWidget* buildProblems();
    QWidget* buildSettings();
    void reload();
    void reloadUsers();
    void filterUsage();
    void openSession(const sorb::UsageRow& r);
    void exportCsv();
    QString selectedUser() const;

    sorb::Session* m_session;
    QSettings* m_settings;
    QVector<sorb::UsageRow> m_rows;   // newest first
    bool m_usageReadable = true;      // logs/usage.csv could be read
    QVector<sorb::UsageRow> m_problemRows;
    QButtonGroup* m_tabGroup = nullptr;
    QPushButton *m_problemsTab = nullptr, *m_retire = nullptr;
    QStackedWidget* m_stack = nullptr;
    QTableWidget *m_usage = nullptr, *m_users = nullptr, *m_problems = nullptr;
    QCheckBox* m_showRetired = nullptr;
    QLabel *m_dataDir = nullptr, *m_usageTotal = nullptr;
    QLineEdit* m_usageFilter = nullptr;
    bool m_instrumentsChanged = false;
    bool m_controlChanged = false;
};
