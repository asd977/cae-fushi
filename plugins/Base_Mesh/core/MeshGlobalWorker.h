#pragma once
#include <MeshWorkerBase.h>
#include <utility>


// 整体剖分：导入完整STEP模型，进行全局网格生成
class MeshGlobalWorker : public MeshWorkerBase
{
    Q_OBJECT

public:
    explicit MeshGlobalWorker(Params p, QObject* parent = nullptr);
    virtual ~MeshGlobalWorker() = default;

public slots:
    void run() override;

private:
    void runSmeshNetgenTet();
    void runSmeshViscousLayers();
    void runSmeshNetgen(bool withBoundaryLayer);
    void setupGlobalMeshOptions();
    void applyGlobalLocalControls();
    void generateMesh();
};
