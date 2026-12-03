#pragma once

#include <QVector>
#include <QString>
#include <QSet>

#include <ServiceRegistry.h>
#include <PickManager.h>
#include <services/MeshModuleControllerService.h>
#include <services/VisualWidgetService.h>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

struct BCGroup
{
    std::string name;
    int physId = 0;
};

enum class SolverType
{
    PrimaryCurrent,
    SecondaryCurrent
};

enum class BCSelectMode
{
    Volume, // dim = 3，体域分组
    Face    // dim = 2，边界分组，不是网格面片 faceKey
};

struct BCSolverParam
{
    std::map<std::string, double> scalars;
};

struct BCSolverEntry
{
    int dim = -1;
    int physId = 0;
    SolverType solver = SolverType::PrimaryCurrent;
    std::string bcId;
    std::map<std::string, double> scalars;
};

using BCSolverRecord = BCSolverEntry;

class BoundaryConditions
{
  public:
    static BoundaryConditions& instance()
    {
        static BoundaryConditions s;
        return s;
    }

           // dim = 3：返回体域分组
           // dim = 2：返回边界分组
    std::vector<BCGroup> getGroupsForDim(int dim) const
    {
        std::vector<BCGroup> out;

        auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
        if (meshSvc)
        {
            QVector<MeshTagSet> sets;

            if (dim == 3)
                sets = meshSvc->domainTagSets();        // 体域
            else
                sets = meshSvc->boundaryTagSets(dim);   // 边界 / 边 / 点

            for (const auto& set : sets)
            {
                if (set.key.dim != dim)
                    continue;

                if (set.key.id <= 0)
                    continue;

                QString name = set.name;
                if (name.trimmed().isEmpty())
                    name = QString("group_%1").arg(set.key.id);

                out.push_back(BCGroup{
                    name.toStdString(),
                    set.key.id
                });
            }

            if (!out.empty())
                return out;
        }

        std::set<int> ids;
        for (const auto& [key, _] : m_solverParams)
        {
            if (std::get<0>(key) == dim)
                ids.insert(std::get<1>(key));
        }

        for (int id : ids)
        {
            out.push_back(BCGroup{
                std::string("group_") + std::to_string(id),
                id
            });
        }

        return out;
    }

    std::vector<int> getPhysIdsForBc(const std::string& bcId,
                                     SolverType solver,
                                     int dim) const
    {
        std::vector<int> out;

        for (const auto& [key, _] : m_solverParams)
        {
            if (std::get<0>(key) == dim &&
                std::get<2>(key) == solver &&
                std::get<3>(key) == bcId)
            {
                out.push_back(std::get<1>(key));
            }
        }

        return out;
    }

    bool getSolverParam(int dim,
                        int physId,
                        SolverType solver,
                        BCSolverParam& out) const
    {
        for (const auto& [key, val] : m_solverParams)
        {
            if (std::get<0>(key) == dim &&
                std::get<1>(key) == physId &&
                std::get<2>(key) == solver)
            {
                out = val;
                return true;
            }
        }

        return false;
    }

    void clearSolverParamsForPage(const std::string& bcId,
                                  SolverType solver,
                                  int dim)
    {
        for (auto it = m_solverParams.begin(); it != m_solverParams.end();)
        {
            const auto& key = it->first;

            if (std::get<0>(key) == dim &&
                std::get<2>(key) == solver &&
                std::get<3>(key) == bcId)
            {
                it = m_solverParams.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    void setSolverParamsBulk(const std::vector<BCSolverRecord>& records,
                             bool /*merge*/)
    {
        for (const auto& r : records)
        {
            if (r.dim < 0)
                continue;

            if (r.physId <= 0)
                continue;

            if (r.bcId.empty())
                continue;

            Key key{r.dim, r.physId, r.solver, r.bcId};
            m_solverParams[key] = BCSolverParam{r.scalars};
        }
    }

    std::vector<BCSolverEntry> exportForSolver(SolverType solver,
                                               int dim) const
    {
        std::vector<BCSolverEntry> out;

        for (const auto& [key, val] : m_solverParams)
        {
            if (std::get<0>(key) != dim)
                continue;

            if (std::get<2>(key) != solver)
                continue;

            out.push_back(BCSolverEntry{
                dim,
                std::get<1>(key),
                solver,
                std::get<3>(key),
                val.scalars
            });
        }

        return out;
    }

           // 下拉框选中时调用
    void addSelection(BCSelectMode mode, int physId)
    {
        if (physId <= 0)
            return;

        if (mode == BCSelectMode::Volume)
            m_selectedVolumePhysIds.insert(physId);
        else if (mode == BCSelectMode::Face)
            m_selectedFacePhysIds.insert(physId);

        syncPickSelection();
        requestRender();
    }

    void removeSelection(BCSelectMode mode, int physId)
    {
        if (mode == BCSelectMode::Volume)
            m_selectedVolumePhysIds.erase(physId);
        else if (mode == BCSelectMode::Face)
            m_selectedFacePhysIds.erase(physId);

        syncPickSelection();
        requestRender();
    }

           // 单选下拉框推荐用这个
    void setSingleSelection(BCSelectMode mode, int physId)
    {
        if (mode == BCSelectMode::Volume)
            m_selectedVolumePhysIds.clear();
        else if (mode == BCSelectMode::Face)
            m_selectedFacePhysIds.clear();

        if (physId > 0)
        {
            if (mode == BCSelectMode::Volume)
                m_selectedVolumePhysIds.insert(physId);
            else if (mode == BCSelectMode::Face)
                m_selectedFacePhysIds.insert(physId);
        }

        syncPickSelection();
        requestRender();
    }

           // 多选列表 / 多选下拉框推荐用这个
    void setSelection(BCSelectMode mode, const std::set<int>& physIds)
    {
        if (mode == BCSelectMode::Volume)
        {
            m_selectedVolumePhysIds.clear();
            for (int id : physIds)
            {
                if (id > 0)
                    m_selectedVolumePhysIds.insert(id);
            }
        }
        else if (mode == BCSelectMode::Face)
        {
            m_selectedFacePhysIds.clear();
            for (int id : physIds)
            {
                if (id > 0)
                    m_selectedFacePhysIds.insert(id);
            }
        }

        syncPickSelection();
        requestRender();
    }

    void clearSelection(BCSelectMode mode)
    {
        if (mode == BCSelectMode::Volume)
            m_selectedVolumePhysIds.clear();
        else if (mode == BCSelectMode::Face)
            m_selectedFacePhysIds.clear();

        syncPickSelection();
        requestRender();
    }

    void clearAllSelection()
    {
        m_selectedVolumePhysIds.clear();
        m_selectedFacePhysIds.clear();
        m_previewVolumePhysId = -1;
        m_previewFacePhysId = -1;
        m_preDeleteVolumePhysId = -1;
        m_preDeleteFacePhysId = -1;

        syncPickSelection();
        syncPickPreview();
        requestRender();
    }

           // 下拉框 hover / 鼠标悬浮预览时调用
    void previewSelection(BCSelectMode mode, int physId)
    {
        if (mode == BCSelectMode::Volume)
            m_previewVolumePhysId = physId;
        else if (mode == BCSelectMode::Face)
            m_previewFacePhysId = physId;

        syncPickPreview();
        requestRender();
    }

           // 下拉框离开 / 关闭时调用，避免残留预览色
    void clearPreview()
    {
        m_previewVolumePhysId = -1;
        m_previewFacePhysId = -1;
        m_preDeleteVolumePhysId = -1;
        m_preDeleteFacePhysId = -1;

        syncPickPreview();
        requestRender();
    }

    void previewRemoveSelection(BCSelectMode mode, int physId)
    {
        if (mode == BCSelectMode::Volume)
            m_preDeleteVolumePhysId = physId;
        else if (mode == BCSelectMode::Face)
            m_preDeleteFacePhysId = physId;

        syncPickPreview();
        requestRender();
    }

           // 兼容旧调用：dim=3 体域，dim=2 边界
    void highlightForPage(int dim, const std::vector<int>& physIds)
    {
        if (dim == 3)
        {
            m_selectedVolumePhysIds.clear();
            for (int id : physIds)
            {
                if (id > 0)
                    m_selectedVolumePhysIds.insert(id);
            }
        }
        else if (dim == 2)
        {
            m_selectedFacePhysIds.clear();
            for (int id : physIds)
            {
                if (id > 0)
                    m_selectedFacePhysIds.insert(id);
            }
        }

        syncPickSelection();
        requestRender();
    }

    void clearHighlight()
    {
        clearAllSelection();

        auto& pm = PickManager::instance();

        pm.setAppliedDomains(domainName(), ownerUuid(), {});
        pm.setPreviewDomain(domainName(), ownerUuid(), DomainKey{});
        pm.setPreDeleteDomain(domainName(), ownerUuid(), DomainKey{});

               // 这里不要设置 click/box enabled，避免影响别的页面拾取
        requestRender();
    }

    const std::set<int>& selectedVolumePhysIds() const
    {
        return m_selectedVolumePhysIds;
    }

    const std::set<int>& selectedFacePhysIds() const
    {
        return m_selectedFacePhysIds;
    }

    int previewVolumePhysId() const
    {
        return m_previewVolumePhysId;
    }

    int previewFacePhysId() const
    {
        return m_previewFacePhysId;
    }

    int preDeleteVolumePhysId() const
    {
        return m_preDeleteVolumePhysId;
    }

    int preDeleteFacePhysId() const
    {
        return m_preDeleteFacePhysId;
    }

  private:
    static QString domainName()
    {
        return QStringLiteral("corrosion.bc");
    }

    static QString ownerUuid()
    {
        // 目前全局高亮先用 global。
        // 如果后面每个节点要独立高亮，可以改成由页面传 uuid。
        return QStringLiteral("global");
    }

    std::optional<MeshTagSet> findTagSetByPhysId(int dim, int physId) const
    {
        auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
        if (!meshSvc)
            return std::nullopt;

        QVector<MeshTagSet> sets;

        if (dim == 3)
            sets = meshSvc->domainTagSets();
        else
            sets = meshSvc->boundaryTagSets(dim);

        for (const auto& set : sets)
        {
            if (set.key.dim == dim && set.key.id == physId)
                return set;
        }

        return std::nullopt;
    }

    DomainKey domainKeyForPhysId(int dim, int physId) const
    {
        const auto tag = findTagSetByPhysId(dim, physId);
        if (!tag.has_value())
            return DomainKey{};

        return DomainKey{
            tag->key.category,
            tag->key.dim,
            tag->key.id
        };
    }

    void syncPickSelection()
    {
        auto& pm = PickManager::instance();

        const QString d = domainName();
        const QString u = ownerUuid();

        QSet<DomainKey> keys;

               // 体域分组 dim = 3
        for (int id : m_selectedVolumePhysIds)
        {
            const DomainKey key = domainKeyForPhysId(3, id);
            if (key.isValid())
                keys.insert(key);
        }

               // 边界分组 dim = 2
               // 注意：这里仍然传 DomainKey(dim=2)，不是 faceKey
        for (int id : m_selectedFacePhysIds)
        {
            const DomainKey key = domainKeyForPhysId(2, id);
            if (key.isValid())
                keys.insert(key);
        }

        pm.setAppliedDomains(d, u, keys);

               // 不要在这里关点击/框选：
               // pm.setClickPickEnabled(...)
               // pm.setBoxSelectEnabled(...)
    }

    void syncPickPreview()
    {
        auto& pm = PickManager::instance();

        const QString d = domainName();
        const QString u = ownerUuid();

        DomainKey previewKey;

               // 如果两个都有预览，优先显示边界分组预览
        if (m_previewFacePhysId > 0)
            previewKey = domainKeyForPhysId(2, m_previewFacePhysId);
        else if (m_previewVolumePhysId > 0)
            previewKey = domainKeyForPhysId(3, m_previewVolumePhysId);

        pm.setPreviewDomain(d, u, previewKey);

        DomainKey preDeleteKey;

        if (m_preDeleteFacePhysId > 0)
            preDeleteKey = domainKeyForPhysId(2, m_preDeleteFacePhysId);
        else if (m_preDeleteVolumePhysId > 0)
            preDeleteKey = domainKeyForPhysId(3, m_preDeleteVolumePhysId);

        pm.setPreDeleteDomain(d, u, preDeleteKey);
    }

    void requestRender()
    {
        auto* visual = ServiceRegistry::instance().getService<VisualWidgetService>();
        if (visual)
            visual->render();
    }

  private:
    using Key = std::tuple<int, int, SolverType, std::string>;
    // dim, physId, solver, bcId

    std::map<Key, BCSolverParam> m_solverParams;

           // 保存的是分组 ID，不是 cellId / faceKey / 网格面片编号
    std::set<int> m_selectedVolumePhysIds; // dim = 3
    std::set<int> m_selectedFacePhysIds;   // dim = 2

    int m_previewVolumePhysId = -1;
    int m_previewFacePhysId = -1;
    int m_preDeleteVolumePhysId = -1;
    int m_preDeleteFacePhysId = -1;
};