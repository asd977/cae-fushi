#pragma once
#include <QDialog>
#include <atomic>
#include <memory>
class QComboBox;
class QPushButton;
class QLabel;
class QThread;
class ResultExportDialog final:public QDialog {
public:
    explicit ResultExportDialog(QWidget* parent=nullptr);
    ~ResultExportDialog()override;
    void reject()override;
    void refreshSources();
private:
    void start();
    QComboBox* m_file;
    QComboBox* m_format;
    QPushButton* m_export;
    QPushButton* m_stop;
    QLabel* m_status;
    QThread* m_thread=nullptr;
    std::shared_ptr<std::atomic_bool> m_cancel;
    bool m_closePending=false;
};
