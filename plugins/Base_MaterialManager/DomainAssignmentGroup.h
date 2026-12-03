#pragma once

#include <QGroupBox>
#include <QMap>
#include <QPair>
#include <QString>
#include <QVector>

class QComboBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;

namespace Corrosion
{

/**
 * @brief Reusable 3D domain-assignment click-to-pick widget shared by metal,
 * electrolyte, and thin-film material property pages (no checkboxes).
 */
class DomainAssignmentGroup : public QGroupBox
{
    Q_OBJECT
public:
    explicit DomainAssignmentGroup(QWidget* parent = nullptr);

    void setMaterialIdentity(const QString& materialId);
    void setAssignedDomains(const QVector<int>& domainIds);
    QVector<int> assignedDomains() const;

    void setOwnershipMap(const QMap<int, QPair<QString, QString>>& ownership);

    void refreshMeshDomains();
    void highlightAssigned() const;
    void clearHighlight() const;
    void startViewportPick();
    void stopViewportPick();

signals:
    void domainsChanged(const QVector<int>& domainIds);

private slots:
    void onItemClicked(QListWidgetItem* item);
    void onViewportPickToggled(bool checked);
    void onViewportDomainPicked(int physId);
    void onAddCandidateClicked();
    void onRemoveSelectedClicked();
    void onClearDomainsClicked();

private:
    void rebuildList();
    void emitDomainsUpdated();

    QString m_selfId;
    QVector<int> m_assignedIds;
    QMap<int, QPair<QString, QString>> m_ownership;
    bool m_updating = false;

    QLabel* m_hintLabel = nullptr;
    QPushButton* m_pick3dBtn = nullptr;
    QComboBox* m_candidateCombo = nullptr;
    QListWidget* m_list = nullptr;
    QPushButton* m_refreshBtn = nullptr;
    QPushButton* m_highlightBtn = nullptr;
};

} // namespace Corrosion
