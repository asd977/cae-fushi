#pragma once
#include <QDialog>
#include <QJsonArray>
#include <QStringList>
#include <QMap>
class QListWidget;
class QTreeWidget;
class QLineEdit;
class QTreeWidgetItem;

class GeometryDomainGroupsDialog : public QDialog
{
    Q_OBJECT
public:
    GeometryDomainGroupsDialog(const QJsonArray& solids, const QJsonArray& groups,
                               const QStringList& selected, QWidget* parent = nullptr);
    QJsonArray groups() const { return m_groups; }
    void refreshHighlight();
    void setSolids(const QJsonArray& solids);
signals:
    void highlightObjects(const QStringList& uuids);
private:
    void rebuildMembers();
    void filterMembers();
    void applyChecks(const QList<QTreeWidgetItem*>& items, Qt::CheckState state);
    QListWidget* m_list;
    QTreeWidget* m_members;
    QLineEdit* m_filter;
    QJsonArray m_groups;
    QJsonArray m_solids;
    QMap<QString, QString> m_objects;
    QStringList m_objectOrder;
    QMap<QString, int> m_solidCounts;
    QStringList m_selected;
};
