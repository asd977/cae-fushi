#pragma once
#include <QDialog>
#include <QStringList>
#include <atomic>
#include <memory>
class QCheckBox;class QLabel;class QLineEdit;class QPushButton;class QTableWidget;class QThread;
class ProjectArchiveDialog final:public QDialog {
public:
    ProjectArchiveDialog(const QString& root,const QString& manifest,QWidget* parent=nullptr);
    ~ProjectArchiveDialog()override;
    void reject()override;
private:
    void start(bool package);void exportReport();
    QString m_root,m_manifest;QLineEdit* m_name;QCheckBox* m_results;QPushButton* m_check;QPushButton* m_package;QPushButton* m_stop;QPushButton* m_export;QLabel* m_status;QTableWidget* m_table;
    QThread* m_thread=nullptr;std::shared_ptr<std::atomic_bool> m_cancel;bool m_closePending=false;
};
