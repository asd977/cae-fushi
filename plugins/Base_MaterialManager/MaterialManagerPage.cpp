#include "MaterialManagerPage.h"
#include "CorrosionMaterialStore.h"
#include "PolarizationChartWidget.h"

#include <ServiceRegistry.h>
#include <services/MeshModuleControllerService.h>

#include <QAbstractItemView>
#include <QColor>
#include <QComboBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSet>
#include <QTableWidget>
#include <QVBoxLayout>

namespace Corrosion
{

MaterialManagerPage::MaterialManagerPage(CorrosionMaterialStore* store, QWidget* parent)
    : BasePage(QStringLiteral("MaterialManagerPage"))
    , m_store(store)
{
    Q_UNUSED(parent);
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(8);

    // Quick create bar
    auto* createRow = new QHBoxLayout;
    auto* newMetalBtn = new QPushButton(QStringLiteral("新建金属材料"), this);
    auto* newElecBtn = new QPushButton(QStringLiteral("新建电解液"), this);
    auto* newFilmBtn = new QPushButton(QStringLiteral("新建大气液膜"), this);
    createRow->addWidget(newMetalBtn);
    createRow->addWidget(newElecBtn);
    createRow->addWidget(newFilmBtn);
    mainLayout->addLayout(createRow);

    // 3D Domain Material Assignment Overview
    auto* domBox = new QGroupBox(QStringLiteral("三维计算域材料分配一览（点击行在 3D 视口高亮对应体域）"), this);
    auto* domLayout = new QVBoxLayout(domBox);
    m_domainTable = new QTableWidget(0, 3, domBox);
    m_domainTable->setHorizontalHeaderLabels({
        QStringLiteral("域编号"), QStringLiteral("几何域名称"), QStringLiteral("已分配材料")
    });
    m_domainTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_domainTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_domainTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_domainTable->verticalHeader()->setVisible(false);
    m_domainTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_domainTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_domainTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_domainTable->setMaximumHeight(135);
    domLayout->addWidget(m_domainTable);
    mainLayout->addWidget(domBox);

    // Built-in Catalog browser
    auto* catBox = new QGroupBox(QStringLiteral("内置材料库（37 种金属 + 电解液）"), this);
    auto* catLayout = new QVBoxLayout(catBox);

    auto* filterRow = new QHBoxLayout;
    m_searchEdit = new QLineEdit(catBox);
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索材料名称..."));
    m_categoryCombo = new QComboBox(catBox);
    filterRow->addWidget(m_searchEdit, 1);
    filterRow->addWidget(m_categoryCombo);
    catLayout->addLayout(filterRow);

    m_catalogList = new QListWidget(catBox);
    m_catalogList->setMinimumHeight(140);
    catLayout->addWidget(m_catalogList);

    m_catalogInfoLabel = new QLabel(catBox);
    m_catalogInfoLabel->setWordWrap(true);
    catLayout->addWidget(m_catalogInfoLabel);

    auto* addBtn = new QPushButton(QStringLiteral("添加到当前工程"), catBox);
    catLayout->addWidget(addBtn);

    m_previewChart = new PolarizationChartWidget(catBox);
    catLayout->addWidget(m_previewChart);

    mainLayout->addWidget(catBox, 1);

    // Project Materials summary
    auto* projBox = new QGroupBox(QStringLiteral("当前工程材料"), this);
    auto* projLayout = new QVBoxLayout(projBox);
    m_projectList = new QListWidget(projBox);
    m_projectList->setMaximumHeight(120);
    auto* delBtn = new QPushButton(QStringLiteral("从工程移除选中材料"), projBox);
    projLayout->addWidget(m_projectList);
    projLayout->addWidget(delBtn);
    mainLayout->addWidget(projBox);

    connect(newMetalBtn, &QPushButton::clicked, this, [this]() {
        emit createNewMaterialRequested(MaterialKind::Metal);
    });
    connect(newElecBtn, &QPushButton::clicked, this, [this]() {
        emit createNewMaterialRequested(MaterialKind::Electrolyte);
    });
    connect(newFilmBtn, &QPushButton::clicked, this, [this]() {
        emit createNewMaterialRequested(MaterialKind::ThinFilm);
    });
    connect(m_searchEdit, &QLineEdit::textChanged, this, &MaterialManagerPage::onSearchOrCategoryChanged);
    connect(m_categoryCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, &MaterialManagerPage::onSearchOrCategoryChanged);
    connect(m_catalogList, &QListWidget::currentItemChanged, this, &MaterialManagerPage::onCatalogSelectionChanged);
    connect(addBtn, &QPushButton::clicked, this, &MaterialManagerPage::onAddSelectedToProject);
    connect(delBtn, &QPushButton::clicked, this, &MaterialManagerPage::onRemoveProjectMaterial);
    auto highlightRow = [this](int row) {
        auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>();
        if (!mesh)
            return;
        if (row >= 0 && row < m_domainTable->rowCount())
        {
            if (auto* idItem = m_domainTable->item(row, 0))
                mesh->highlightBoundaryTag(3, idItem->data(Qt::UserRole).toInt());
        }
        else
        {
            mesh->highlightBoundaryTag(3, -1);
        }
    };
    connect(m_domainTable, &QTableWidget::cellClicked, this, [highlightRow](int row, int) {
        highlightRow(row);
    });
    connect(m_domainTable, &QTableWidget::currentCellChanged, this, [highlightRow](int row, int, int, int) {
        highlightRow(row);
    });

    refreshLists();
}

void MaterialManagerPage::beforeLoad()
{
    refreshLists();
    if (m_domainTable && m_domainTable->rowCount() > 0)
    {
        if (m_domainTable->currentRow() < 0)
            m_domainTable->selectRow(0);
        if (auto* idItem = m_domainTable->item(m_domainTable->currentRow(), 0))
        {
            if (auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>())
                mesh->highlightBoundaryTag(3, idItem->data(Qt::UserRole).toInt());
        }
    }
}

void MaterialManagerPage::beforeUnload()
{
    if (auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        mesh->highlightBoundaryTag(3, -1);
}

void MaterialManagerPage::focusCatalogSearch()
{
    if (m_searchEdit)
        m_searchEdit->setFocus();
}

void MaterialManagerPage::refreshLists()
{
    if (!m_store)
        return;

    const QString prevCat = m_categoryCombo->currentData().toString();
    m_categoryCombo->blockSignals(true);
    m_categoryCombo->clear();
    m_categoryCombo->addItem(QStringLiteral("全部分类"), QString());
    m_categoryCombo->addItem(QStringLiteral("电解液介质"), QStringLiteral("__electrolyte__"));

    QSet<QString> seen;
    for (const auto& m : m_store->catalogMetals())
    {
        if (!m.category.isEmpty() && !seen.contains(m.category))
        {
            seen.insert(m.category);
            m_categoryCombo->addItem(m.category, m.category);
        }
    }
    const int idx = m_categoryCombo->findData(prevCat);
    m_categoryCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    m_categoryCombo->blockSignals(false);

    onSearchOrCategoryChanged();

    m_projectList->clear();
    for (const auto& m : m_store->projectMetals())
    {
        auto* item = new QListWidgetItem(QStringLiteral("[金属] %1 (%2)").arg(m.name, m.category));
        item->setData(Qt::UserRole, m.id);
        m_projectList->addItem(item);
    }
    for (const auto& e : m_store->projectElectrolytes())
    {
        auto* item = new QListWidgetItem(QStringLiteral("[电解液] %1 (σ=%2 S/m)").arg(e.name).arg(e.conductivitySm));
        item->setData(Qt::UserRole, e.id);
        m_projectList->addItem(item);
    }
    for (const auto& f : m_store->projectThinFilms())
    {
        auto* item = new QListWidgetItem(QStringLiteral("[液膜] %1 (%2)").arg(f.name, f.regionName));
        item->setData(Qt::UserRole, f.id);
        m_projectList->addItem(item);
    }

    if (m_domainTable)
    {
        m_domainTable->blockSignals(true);
        m_domainTable->setRowCount(0);
        auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>();
        const auto domains = mesh ? mesh->domainTagSets() : QVector<MeshTagSet>{};
        const auto ownership = m_store->domainMaterialOwnership();
        m_domainTable->setRowCount(domains.size());
        for (int r = 0; r < domains.size(); ++r)
        {
            const auto& dom = domains[r];
            const int physId = dom.key.id;
            const qsizetype count = dom.cellIds.isEmpty() ? dom.faceKeys.size() : dom.cellIds.size();
            const QString domName = dom.name.trimmed().isEmpty()
                ? QStringLiteral("Domain_%1").arg(physId)
                : dom.name.trimmed();

            auto* idItem = new QTableWidgetItem(QStringLiteral("Tag %1").arg(physId));
            idItem->setData(Qt::UserRole, physId);
            auto* nameItem = new QTableWidgetItem(QStringLiteral("%1 (%2 单元)").arg(domName).arg(count));

            QString ownerLabel = QStringLiteral("未分配（请在下方/材料页勾选适用计算域）");
            QColor ownerColor(QStringLiteral("#8b540f"));
            const auto it = ownership.constFind(physId);
            if (it != ownership.constEnd() && !it.value().first.isEmpty())
            {
                MetalMaterialData m;
                ElectrolyteMaterialData e;
                if (m_store->findMetal(it.value().first, m))
                    ownerLabel = QStringLiteral("[金属] %1").arg(m.name);
                else if (m_store->findElectrolyte(it.value().first, e))
                    ownerLabel = QStringLiteral("[电解液] %1 (σ=%2 S/m)").arg(e.name).arg(e.conductivitySm);
                else
                    ownerLabel = QStringLiteral("[液膜] %1").arg(it.value().second);
                ownerColor = QColor(QStringLiteral("#216141"));
            }
            auto* matItem = new QTableWidgetItem(ownerLabel);
            matItem->setForeground(ownerColor);

            m_domainTable->setItem(r, 0, idItem);
            m_domainTable->setItem(r, 1, nameItem);
            m_domainTable->setItem(r, 2, matItem);
        }
        m_domainTable->blockSignals(false);
    }
}

void MaterialManagerPage::onSearchOrCategoryChanged()
{
    if (!m_store)
        return;
    const QString query = m_searchEdit->text().trimmed();
    const QString cat = m_categoryCombo->currentData().toString();

    m_catalogList->clear();
    if (cat.isEmpty() || cat != QLatin1String("__electrolyte__"))
    {
        for (const auto& m : m_store->catalogMetals())
        {
            if (!cat.isEmpty() && m.category != cat)
                continue;
            if (!query.isEmpty() && !m.name.contains(query, Qt::CaseInsensitive) &&
                !m.category.contains(query, Qt::CaseInsensitive))
                continue;
            auto* item = new QListWidgetItem(QStringLiteral("[金属/%1] %2").arg(m.category, m.name));
            item->setData(Qt::UserRole, m.id);
            item->setData(Qt::UserRole + 1, QStringLiteral("metal"));
            m_catalogList->addItem(item);
        }
    }
    if (cat.isEmpty() || cat == QLatin1String("__electrolyte__"))
    {
        for (const auto& e : m_store->catalogElectrolytes())
        {
            if (!query.isEmpty() && !e.name.contains(query, Qt::CaseInsensitive))
                continue;
            auto* item = new QListWidgetItem(QStringLiteral("[电解液] %1 (σ=%2 S/m)").arg(e.name).arg(e.conductivitySm));
            item->setData(Qt::UserRole, e.id);
            item->setData(Qt::UserRole + 1, QStringLiteral("electrolyte"));
            m_catalogList->addItem(item);
        }
    }
}

void MaterialManagerPage::onCatalogSelectionChanged()
{
    auto* item = m_catalogList->currentItem();
    if (!item || !m_store)
        return;
    const QString id = item->data(Qt::UserRole).toString();
    const QString kind = item->data(Qt::UserRole + 1).toString();
    if (kind == QLatin1String("metal"))
    {
        MetalMaterialData m;
        if (m_store->ensureCatalogMetalLoaded(id, m))
        {
            m_catalogInfoLabel->setText(
                QStringLiteral("%1 | 密度 %2 g/cm³ | M=%3 g/mol | n=%4 | %5")
                    .arg(m.name).arg(m.densityGCm3).arg(m.molarMassGMol).arg(m.electrons).arg(m.source));
            m_previewChart->setCurveData(m.name, m.rawPoints, m.analysisResult);
        }
    }
    else
    {
        ElectrolyteMaterialData e;
        if (m_store->findElectrolyte(id, e))
        {
            m_catalogInfoLabel->setText(
                QStringLiteral("%1 | 电导率 %2 S/m | 密度 %3 kg/m³ | pH %4")
                    .arg(e.name).arg(e.conductivitySm).arg(e.densityKgM3).arg(e.ph));
            m_previewChart->clear();
        }
    }
}

void MaterialManagerPage::onAddSelectedToProject()
{
    auto* item = m_catalogList->currentItem();
    if (!item)
        return;
    const QString id = item->data(Qt::UserRole).toString();
    const QString kind = item->data(Qt::UserRole + 1).toString();
    if (kind == QLatin1String("metal"))
        emit addCatalogMetalRequested(id);
    else
        emit addCatalogElectrolyteRequested(id);
}

void MaterialManagerPage::onRemoveProjectMaterial()
{
    auto* item = m_projectList->currentItem();
    if (!item)
        return;
    emit removeProjectMaterialRequested(item->data(Qt::UserRole).toString());
}

} // namespace Corrosion
