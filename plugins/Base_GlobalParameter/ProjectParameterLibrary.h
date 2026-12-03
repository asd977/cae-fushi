#pragma once
#include <BasePage.h>
#include <QVariantMap>
class QTableWidget;
class QLabel;
class ProjectParameterLibrary final:public BasePage {
public:
    ProjectParameterLibrary();
    void beforeLoad()override;
    void beforeUnload()override{}
    bool canLeave()override;
private:
    bool collect(QVariantMap& values,QString& error)const;
    bool apply();
    void populate(const QVariantMap& values);
    void importLibrary();
    void exportLibrary();
    QTableWidget* m_table;
    QLabel* m_status;
    QString m_path;
    bool m_dirty=false;
};
