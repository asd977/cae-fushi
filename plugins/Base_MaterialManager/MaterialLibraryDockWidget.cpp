#include "MaterialLibraryDockWidget.h"
#include "CorrosionMaterialStore.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSet>
#include <QVBoxLayout>

namespace Corrosion
{

namespace
{
constexpr int kRoleKind = Qt::UserRole + 1;   // "catalog_metal", "project_metal", "catalog_elec"
constexpr int kRoleId = Qt::UserRole + 2;
constexpr int kRoleHint = Qt::UserRole + 3;
} // namespace

MaterialLibraryDockWidget::MaterialLibraryDockWidget(CorrosionMaterialStore* store, QWidget* parent)
    : QWidget(parent)
    , m_store(store)
{
    setProperty("visualControlPanel", true);
    setProperty("dockForceNoScrollArea", true);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索材料名称"));
    m_searchEdit->setClearButtonEnabled(true);
    root->addWidget(m_searchEdit);

    auto* catLabel = new QLabel(QStringLiteral("材料分类"), this);
    m_categoryCombo = new QComboBox(this);
    root->addWidget(catLabel);
    root->addWidget(m_categoryCombo);

    auto* newMetalBtn = new QPushButton(QStringLiteral("新建自定义材料"), this);
    newMetalBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background: #ffffff; border: 1px solid #c7cfd6; padding: 5px 8px; border-radius: 2px; }"
        "QPushButton:hover { background: #e9f2fb; }"));
    root->addWidget(newMetalBtn);

    auto* extraRow = new QHBoxLayout();
    extraRow->setSpacing(4);
    auto* newElecBtn = new QPushButton(QStringLiteral("＋ 电解液"), this);
    auto* newFilmBtn = new QPushButton(QStringLiteral("＋ 大气液膜"), this);
    extraRow->addWidget(newElecBtn);
    extraRow->addWidget(newFilmBtn);
    root->addLayout(extraRow);

    m_listWidget = new QListWidget(this);
    m_listWidget->setAlternatingRowColors(false);
    m_listWidget->setStyleSheet(QStringLiteral(
        "QListWidget { border: 1px solid #e1e5e8; background: #ffffff; }"
        "QListWidget::item { padding: 5px 6px; border-bottom: 1px solid #f0f2f4; }"
        "QListWidget::item:selected { background: #dce9f6; color: #174b7d; }"));
    root->addWidget(m_listWidget, 1);

    m_sourceLabel = new QLabel(QStringLiteral("单击材料预览极化参数，双击或点“确认选择”加入工程。"), this);
    m_sourceLabel->setWordWrap(true);
    m_sourceLabel->setStyleSheet(QStringLiteral("color: #526675; font-size: 12px;"));
    root->addWidget(m_sourceLabel);

    connect(m_searchEdit, &QLineEdit::textChanged, this, &MaterialLibraryDockWidget::rebuildFilteredList);
    connect(m_categoryCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MaterialLibraryDockWidget::rebuildFilteredList);
    connect(m_listWidget, &QListWidget::itemClicked, this, &MaterialLibraryDockWidget::onListItemClicked);
    connect(m_listWidget, &QListWidget::itemDoubleClicked, this, &MaterialLibraryDockWidget::onListItemDoubleClicked);

    connect(newMetalBtn, &QPushButton::clicked, this, &MaterialLibraryDockWidget::newCustomMetalRequested);
    connect(newElecBtn, &QPushButton::clicked, this, &MaterialLibraryDockWidget::newElectrolyteRequested);
    connect(newFilmBtn, &QPushButton::clicked, this, &MaterialLibraryDockWidget::newThinFilmRequested);

    refreshLibrary();
}

void MaterialLibraryDockWidget::focusSearch()
{
    if (m_searchEdit)
    {
        m_searchEdit->setFocus();
        m_searchEdit->selectAll();
    }
}

void MaterialLibraryDockWidget::refreshLibrary()
{
    if (!m_store || !m_categoryCombo)
        return;

    const QString prevCat = m_categoryCombo->currentData().toString();
    m_categoryCombo->blockSignals(true);
    m_categoryCombo->clear();
    m_categoryCombo->addItem(QStringLiteral("全部分类"), QString());
    m_categoryCombo->addItem(QStringLiteral("自定义材料"), QStringLiteral("__custom__"));

    QSet<QString> seenCats;
    for (const auto& m : m_store->catalogMetals())
    {
        if (!m.category.isEmpty() && !seenCats.contains(m.category))
        {
            seenCats.insert(m.category);
            m_categoryCombo->addItem(m.category, m.category);
        }
    }
    m_categoryCombo->addItem(QStringLiteral("标准电解质"), QStringLiteral("__elec__"));

    const int idx = m_categoryCombo->findData(prevCat);
    m_categoryCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    m_categoryCombo->blockSignals(false);

    rebuildFilteredList();
}

void MaterialLibraryDockWidget::rebuildFilteredList()
{
    if (!m_store || !m_listWidget)
        return;

    const QString search = m_searchEdit ? m_searchEdit->text().trimmed() : QString();
    const QString cat = m_categoryCombo ? m_categoryCombo->currentData().toString() : QString();

    m_listWidget->clear();

    // 1. Custom project metals first when matching
    if (cat.isEmpty() || cat == QStringLiteral("__custom__"))
    {
        for (const auto& pm : m_store->projectMetals())
        {
            if (!pm.custom)
                continue;
            if (!search.isEmpty() && !pm.name.contains(search, Qt::CaseInsensitive))
                continue;
            auto* item = new QListWidgetItem(QStringLiteral("▤ %1 (自定义)").arg(pm.name), m_listWidget);
            QFont f = item->font();
            f.setBold(true);
            item->setFont(f);
            item->setForeground(QColor(QStringLiteral("#174b7d")));
            item->setData(kRoleKind, QStringLiteral("project_metal"));
            item->setData(kRoleId, pm.id);
            item->setData(kRoleHint, QStringLiteral("%1 · 工程自定义材料").arg(pm.category));
        }
    }

    // 2. Built-in 37 catalog metals
    if (cat != QStringLiteral("__elec__") && cat != QStringLiteral("__custom__"))
    {
        for (const auto& cm : m_store->catalogMetals())
        {
            if (!cat.isEmpty() && cm.category != cat)
                continue;
            if (!search.isEmpty() && !cm.name.contains(search, Qt::CaseInsensitive))
                continue;
            auto* item = new QListWidgetItem(QStringLiteral("▤ %1").arg(cm.name), m_listWidget);
            item->setData(kRoleKind, QStringLiteral("catalog_metal"));
            item->setData(kRoleId, cm.id);
            item->setData(kRoleHint, QStringLiteral("%1 · %2").arg(cm.category, cm.source));
            item->setToolTip(QStringLiteral("%1 | %2 | %3").arg(cm.name, cm.category, cm.source));
        }
    }

    // 3. Built-in electrolytes
    if (cat.isEmpty() || cat == QStringLiteral("__elec__"))
    {
        for (const auto& ce : m_store->catalogElectrolytes())
        {
            if (!search.isEmpty() && !ce.name.contains(search, Qt::CaseInsensitive))
                continue;
            auto* item = new QListWidgetItem(QStringLiteral("◇ %1 (电解液 %2 S/m)").arg(ce.name).arg(ce.conductivitySm), m_listWidget);
            item->setData(kRoleKind, QStringLiteral("catalog_elec"));
            item->setData(kRoleId, ce.id);
            item->setData(kRoleHint, QStringLiteral("标准电解质 · σ = %1 S/m, pH = %2").arg(ce.conductivitySm).arg(ce.ph));
        }
    }
}

void MaterialLibraryDockWidget::onListItemClicked()
{
    auto* item = m_listWidget->currentItem();
    if (!item)
        return;

    const QString kind = item->data(kRoleKind).toString();
    const QString id = item->data(kRoleId).toString();
    const QString hint = item->data(kRoleHint).toString();
    if (m_sourceLabel && !hint.isEmpty())
        m_sourceLabel->setText(hint + QStringLiteral("（双击直接加入工程）"));

    if (kind == QStringLiteral("catalog_metal"))
        emit catalogMetalSelected(id);
    else if (kind == QStringLiteral("project_metal"))
        emit projectMetalSelected(id);
}

void MaterialLibraryDockWidget::onListItemDoubleClicked()
{
    auto* item = m_listWidget->currentItem();
    if (!item)
        return;

    const QString kind = item->data(kRoleKind).toString();
    const QString id = item->data(kRoleId).toString();
    if (kind == QStringLiteral("catalog_metal"))
        emit catalogMetalAddRequested(id);
    else if (kind == QStringLiteral("project_metal"))
        emit projectMetalSelected(id);
    else if (kind == QStringLiteral("catalog_elec"))
        emit catalogElectrolyteSelected(id);
}

} // namespace Corrosion
