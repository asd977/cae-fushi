#include "VisualizationWidget.h"

#include <EventManager.h>
#include <PublicConstants.h>
#include <ProjectOpenState.h>
#include <ServiceRegistry.h>
#include <StyleManager.h>
#include <ViewportOpenGL.h>
#include <services/UiFrameService.h>
#include <services/PreProcessingService.h>
#include <services/MeshModuleControllerService.h>
#include <QScopedValueRollback>
#include <vtkExtractCells.h>
#include <vtkDataSetSurfaceFilter.h>
#include <vtkIdList.h>
#include <vtkUnstructuredGrid.h>

#include <QApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QShowEvent>
#include <QSet>
#include <QSlider>
#include <QStackedWidget>
#include <QSurfaceFormat>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVector>
#include <QPair>
#include <QWidgetAction>

#include "CurvePlotWidget.h"
#include <algorithm>
#include <cmath>

// VTK
#include <vtkActor.h>
#include <vtkAxesActor.h>
#include <vtkCamera.h>
#include <vtkCallbackCommand.h>
#include <vtkCommand.h>
#include <vtkCaptionActor2D.h>
#include <vtkCompositeDataDisplayAttributes.h>
#include <vtkCubeAxesActor.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkInteractorStyleTrackballCamera.h>
#include <vtkObjectFactory.h>
#include <vtkLookupTable.h>
#include <vtkMapper.h>
#include <vtkMultiBlockDataSet.h>
#include <vtkOrientationMarkerWidget.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>

#if defined(__has_include)
#  if __has_include(<vtkCompositePolyDataMapper2.h>)
#    include <vtkCompositePolyDataMapper2.h>
using CadSurfaceCompositeMapper = vtkCompositePolyDataMapper2;
#  else
#    include <vtkCompositePolyDataMapper.h>
using CadSurfaceCompositeMapper = vtkCompositePolyDataMapper;
#  endif
#else
#  include <vtkCompositePolyDataMapper.h>
using CadSurfaceCompositeMapper = vtkCompositePolyDataMapper;
#endif
#include <vtkProp.h>
#include <vtkProp3D.h>
#include <vtkProperty.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>
#include <vtkScalarBarActor.h>
#include <vtkTextProperty.h>
#include <vtkTransform.h>

namespace
{
class VtkViewportWidget final : public QVTKOpenGLNativeWidget
{
public:
    using QVTKOpenGLNativeWidget::QVTKOpenGLNativeWidget;

protected:
    void showEvent(QShowEvent* event) override
    {
        QVTKOpenGLNativeWidget::showEvent(event);
        // Dock reparenting releases Qt's wrapper texture. Qt 6 collects its
        // composition list before queued paint events, so prepare the wrapper
        // now; otherwise the first submitted frame contains a null texture.
        QPaintEvent paint(rect());
        QOpenGLWidget::paintEvent(&paint);
        update();
    }
};

// Only customize the left mouse button:
//   left click = selection (handled by geometry/mesh pickers)
//   left drag  = rotate camera
//
// Right button, middle button and wheel are intentionally NOT overridden here;
// they keep vtkInteractorStyleTrackballCamera's native behavior.
//
// A left press does not start rotation immediately. It stays pending until the
// pointer moves beyond Qt's platform drag distance. A stationary click therefore
// remains available to the CAD picker, while an intentional drag uses VTK's
// native left-drag rotation implementation.
class CadLeftClickRotateInteractorStyle final : public vtkInteractorStyleTrackballCamera
{
public:
    static CadLeftClickRotateInteractorStyle* New();
    vtkTypeMacro(CadLeftClickRotateInteractorStyle, vtkInteractorStyleTrackballCamera);

    void OnLeftButtonDown() override
    {
        if (!this->Interactor)
            return;

        int* pos = this->Interactor->GetEventPosition();
        m_leftPressX = pos ? pos[0] : 0;
        m_leftPressY = pos ? pos[1] : 0;
        m_leftPending = true;
        // Do not call Superclass here. A click must remain a selection gesture.
    }

    void OnMouseMove() override
    {
        if (m_leftPending && this->Interactor)
        {
            int* pos = this->Interactor->GetEventPosition();
            const int x = pos ? pos[0] : m_leftPressX;
            const int y = pos ? pos[1] : m_leftPressY;
            const int dx = x - m_leftPressX;
            const int dy = y - m_leftPressY;
            const int dragDistance = std::max(3, QApplication::startDragDistance());

            if (dx * dx + dy * dy >= dragDistance * dragDistance)
            {
                m_leftPending = false;
                // Native TrackballCamera left-drag is rotation. Start it only now,
                // after the gesture has unambiguously become a drag.
                this->Superclass::OnLeftButtonDown();
                this->Superclass::OnMouseMove();
                return;
            }
            return;
        }

        this->Superclass::OnMouseMove();
    }

    void OnLeftButtonUp() override
    {
        if (m_leftPending)
        {
            // A true click: camera does nothing; the selection observer handles it.
            m_leftPending = false;
            return;
        }

        if (this->State == VTKIS_ROTATE)
            this->Superclass::OnLeftButtonUp();
    }


private:
    bool m_leftPending = false;
    int m_leftPressX = 0;
    int m_leftPressY = 0;
};

vtkStandardNewMacro(CadLeftClickRotateInteractorStyle);

// Keep these caches outside the class so the optimization does not change
// VisualizationWidget.h / ABI. That matters for the plugin boundary and also
// lets this file drop into the current Visualization implementation directly.
QSet<const VisualizationWidget*>& sceneBoundsDirtyWidgets()
{
    static QSet<const VisualizationWidget*> widgets;
    return widgets;
}

QHash<const VisualizationWidget*, QHash<QString, bool>>& groupVisibilityStates()
{
    static QHash<const VisualizationWidget*, QHash<QString, bool>> states;
    return states;
}

struct CadEdgePassState
{
    vtkSmartPointer<vtkRenderer> renderer;
    vtkSmartPointer<vtkCallbackCommand> mainStartCallback;
    vtkSmartPointer<vtkCallbackCommand> mainEndCallback;

    // allProps 只记录“这是 CAD topology edge”；activeProps 只保留当前真正可见的。
    // 大 STEP 合批后通常 activeProps 只有 1 个 batch actor，避免每帧遍历几百个
    // 已隐藏的 per-object edge proxy。
    QSet<vtkProp*> allProps;
    QSet<vtkProp*> activeProps;

    QHash<vtkProp*, int> savedVisibility;
};

QHash<const VisualizationWidget*, CadEdgePassState>& cadEdgePassStates()
{
    static QHash<const VisualizationWidget*, CadEdgePassState> states;
    return states;
}

CadEdgePassState* cadEdgePassState(const VisualizationWidget* widget)
{
    auto& states = cadEdgePassStates();
    auto it = states.find(widget);
    return it == states.end() ? nullptr : &it.value();
}

// Large CAD assemblies keep their original per-object Surface actors as the
// authoritative presentation for selection/picking/editing.  During camera
// interaction only, those surfaces can be rendered through one composite actor.
// The blocks are the ORIGINAL vtkPolyData objects, so OCC_FaceId/SubShapeId
// arrays are not rewritten or discarded.
constexpr int kCadSurfaceCompositeThreshold = 24;

struct CadSurfaceCompositeState
{
    vtkSmartPointer<vtkMultiBlockDataSet> data;
    vtkSmartPointer<CadSurfaceCompositeMapper> mapper;
    vtkSmartPointer<vtkCompositeDataDisplayAttributes> attributes;
    vtkSmartPointer<vtkActor> actor;

    QSet<vtkProp*> allProps;
    QHash<vtkProp*, vtkPolyData*> blockData;
    QHash<vtkProp*, int> savedVisibility;

    bool geometryDirty = true;
    bool active = false;
};

QHash<const VisualizationWidget*, CadSurfaceCompositeState>& cadSurfaceCompositeStates()
{
    static QHash<const VisualizationWidget*, CadSurfaceCompositeState> states;
    return states;
}

CadSurfaceCompositeState* cadSurfaceCompositeState(const VisualizationWidget* widget)
{
    auto& states = cadSurfaceCompositeStates();
    auto it = states.find(widget);
    return it == states.end() ? nullptr : &it.value();
}

bool isIdentityCadActorTransform(vtkActor* actor)
{
    if (!actor || actor->GetUserTransform())
        return false;

    const double* p = actor->GetPosition();
    const double* o = actor->GetOrientation();
    const double* s = actor->GetScale();

    constexpr double eps = 1.0e-12;
    return std::abs(p[0]) < eps && std::abs(p[1]) < eps && std::abs(p[2]) < eps &&
           std::abs(o[0]) < eps && std::abs(o[1]) < eps && std::abs(o[2]) < eps &&
           std::abs(s[0] - 1.0) < eps && std::abs(s[1] - 1.0) < eps &&
           std::abs(s[2] - 1.0) < eps;
}

bool rebuildCadSurfaceComposite(const VisualizationWidget* widget)
{
    CadSurfaceCompositeState* state = cadSurfaceCompositeState(widget);
    if (!state)
        return false;

    state->data = vtkSmartPointer<vtkMultiBlockDataSet>::New();
    state->attributes = vtkSmartPointer<vtkCompositeDataDisplayAttributes>::New();
    state->blockData.clear();

    QVector<QPair<vtkProp*, vtkPolyData*>> blocks;
    blocks.reserve(state->allProps.size());

    for (vtkProp* prop : state->allProps)
    {
        auto* actor = vtkActor::SafeDownCast(prop);
        if (!actor || !isIdentityCadActorTransform(actor))
            continue;

        auto* mapper = vtkPolyDataMapper::SafeDownCast(actor->GetMapper());
        vtkPolyData* poly = mapper ? mapper->GetInput() : nullptr;
        if (!poly || poly->GetNumberOfPolys() <= 0)
            continue;

        blocks.push_back(qMakePair(prop, poly));
    }

    state->data->SetNumberOfBlocks(static_cast<unsigned int>(blocks.size()));
    for (int i = 0; i < blocks.size(); ++i)
    {
        vtkProp* prop = blocks.at(i).first;
        vtkPolyData* poly = blocks.at(i).second;
        state->data->SetBlock(static_cast<unsigned int>(i), poly);
        state->blockData.insert(prop, poly);

        // Interaction composite is display-only.  The original CAD actors remain
        // the picking authority and are restored immediately when interaction ends.
    }

    if (!state->mapper)
        state->mapper = vtkSmartPointer<CadSurfaceCompositeMapper>::New();

    state->mapper->SetInputDataObject(0, state->data);
    state->mapper->SetCompositeDataDisplayAttributes(state->attributes);
    state->mapper->ScalarVisibilityOff();
    state->mapper->StaticOn();

    if (!state->actor)
    {
        state->actor = vtkSmartPointer<vtkActor>::New();
        state->actor->PickableOff();
        state->actor->SetVisibility(0);
    }
    state->actor->SetMapper(state->mapper);

    state->geometryDirty = false;
    return !state->blockData.isEmpty();
}

bool activateCadSurfaceComposite(const VisualizationWidget* widget)
{
    CadSurfaceCompositeState* state = cadSurfaceCompositeState(widget);
    if (!state || state->active)
        return state && state->active;

    if (state->geometryDirty && !rebuildCadSurfaceComposite(widget))
        return false;

    if (!state->actor || !state->attributes)
        return false;

    int visibleCount = 0;
    vtkProperty* styleSource = nullptr;

    // Colors/opacity can change because of tree selection/source preview without
    // replacing the geometry.  Refresh only those cheap per-block attributes at
    // interaction start; the multi-block geometry itself remains cached.
    for (auto it = state->blockData.cbegin(); it != state->blockData.cend(); ++it)
    {
        vtkProp* prop = it.key();
        vtkPolyData* poly = it.value();
        auto* actor = vtkActor::SafeDownCast(prop);
        vtkProperty* property = actor ? actor->GetProperty() : nullptr;

        const bool visible = prop && prop->GetVisibility() != 0;
        state->attributes->SetBlockVisibility(poly, visible);

        if (!property)
            continue;

        double color[3] = {1.0, 1.0, 1.0};
        property->GetColor(color);
        state->attributes->SetBlockColor(poly, color);
        state->attributes->SetBlockOpacity(poly, property->GetOpacity());

        if (visible)
        {
            ++visibleCount;
            if (!styleSource)
                styleSource = property;
        }
    }

    if (visibleCount < kCadSurfaceCompositeThreshold || !styleSource)
        return false;

    vtkProperty* batchProperty = state->actor->GetProperty();
    batchProperty->SetRepresentation(styleSource->GetRepresentation());
    batchProperty->SetInterpolation(styleSource->GetInterpolation());
    batchProperty->SetLighting(styleSource->GetLighting());
    batchProperty->SetAmbient(styleSource->GetAmbient());
    batchProperty->SetDiffuse(styleSource->GetDiffuse());
    batchProperty->SetSpecular(styleSource->GetSpecular());
    batchProperty->SetSpecularPower(styleSource->GetSpecularPower());
    batchProperty->SetOpacity(1.0);
    batchProperty->EdgeVisibilityOff();

    state->savedVisibility.clear();
    for (auto it = state->blockData.cbegin(); it != state->blockData.cend(); ++it)
    {
        vtkProp* prop = it.key();
        if (!prop)
            continue;

        const int visible = prop->GetVisibility();
        state->savedVisibility.insert(prop, visible);
        if (visible)
            prop->SetVisibility(0);
    }

    state->actor->SetVisibility(1);
    state->active = true;
    return true;
}

bool deactivateCadSurfaceComposite(const VisualizationWidget* widget)
{
    CadSurfaceCompositeState* state = cadSurfaceCompositeState(widget);
    if (!state || !state->active)
        return false;

    if (state->actor)
        state->actor->SetVisibility(0);

    for (auto it = state->savedVisibility.cbegin(); it != state->savedVisibility.cend(); ++it)
    {
        if (it.key())
            it.key()->SetVisibility(it.value());
    }

    state->savedVisibility.clear();
    state->active = false;
    return true;
}

bool sceneBoundsDirty(const VisualizationWidget* widget)
{
    return widget && sceneBoundsDirtyWidgets().contains(widget);
}

void setSceneBoundsDirty(const VisualizationWidget* widget, bool dirty)
{
    if (!widget)
        return;
    if (dirty)
        sceneBoundsDirtyWidgets().insert(widget);
    else
        sceneBoundsDirtyWidgets().remove(widget);
}

QHash<QString, bool>& groupVisibilityState(const VisualizationWidget* widget)
{
    return groupVisibilityStates()[widget];
}

void clearVisualizationFastPathState(const VisualizationWidget* widget)
{
    sceneBoundsDirtyWidgets().remove(widget);
    groupVisibilityStates().remove(widget);
    cadEdgePassStates().remove(widget);
    cadSurfaceCompositeStates().remove(widget);
}
}

VisualizationWidget::VisualizationWidget(QWidget* parent) : QWidget(parent)
{
    // 注册服务：this 同时是 QWidget + VisualWidgetService
    ServiceRegistry::instance().registerService<VisualWidgetService>(this);
    ServiceRegistry::instance().registerService<ViewportSelectionService>(this);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_stack = new QStackedWidget(this);
    layout->addWidget(m_stack);

    m_vtkWidget = new VtkViewportWidget(this);
    m_vtkWidget->setFormat(ViewportOpenGL::format());
    m_stack->addWidget(m_vtkWidget);

    m_curvePlotWidget = new CurvePlotWidget(this);
    m_stack->addWidget(m_curvePlotWidget);
    m_stack->setCurrentWidget(m_vtkWidget);

    initVtk();
    initViewToolbar();

    applyUiTheme(StyleManager::currentThemeName());
    EventManager::instance().registerHandler(
        PublicConstants::kEventUiThemeChanged, this,
        [this](const QVariantMap& data)
        {
            applyUiTheme(data.value(QStringLiteral("theme")).toString());
        });

    UiFrameService* uiFrameService = ServiceRegistry::instance().getService<UiFrameService>();
    if (uiFrameService)
    {
        uiFrameService->addWidget(this, "图形区");
    }
}

VisualizationWidget::~VisualizationWidget()
{
    if (vtkRenderWindowInteractor* iren = interactor())
    {
        if (m_cameraInteractionTag != 0)
            iren->RemoveObserver(m_cameraInteractionTag);
        if (m_cameraEndInteractionTag != 0)
            iren->RemoveObserver(m_cameraEndInteractionTag);
    }
    clearVisualizationFastPathState(this);
}

void VisualizationWidget::initVtk()
{
    m_renderWindow = vtkSmartPointer<vtkGenericOpenGLRenderWindow>::New();
    // 对齐成熟 CAD viewer 的 multisample 思路：默认使用 4x，不再用 8x 暴力补偿。
    // CAD Edge 的稳定叠加由 VTK 原生 line coincident-topology 负责；Face 保持真实深度。
    m_renderWindow->SetMultiSamples(4);
    m_renderWindow->SetAlphaBitPlanes(1);
    m_vtkWidget->setRenderWindow(m_renderWindow);

    // Install the left-click/left-drag discriminator before picking observers.
    // All non-left mouse navigation remains vtkInteractorStyleTrackballCamera default.
    if (vtkRenderWindowInteractor* iren = m_vtkWidget->renderWindow()->GetInteractor())
    {
        vtkSmartPointer<CadLeftClickRotateInteractorStyle> style = vtkSmartPointer<CadLeftClickRotateInteractorStyle>::New();
        iren->SetInteractorStyle(style);
    }

    // VTK 官方把 PolygonOffset 模式作为 coincident-topology 的标准实现，并且
    // OpenGL2 对 polygon / line / point 分别维护 offset。这里把全局偏移全部归零，
    // 避免 VTK 9.2 默认的 line=-4、point=-8 影响网格、后处理和草图等其它 actor；
    // 只有 GeometryDisplayStyle 中的 CAD edge mapper 使用局部、极小的 line offset。
    // Face 不再做 offset，因此前表面始终保留真实 Z，可稳定遮挡内部/背面边。
    vtkMapper::SetResolveCoincidentTopologyToPolygonOffset();
    vtkMapper::SetResolveCoincidentTopologyPolygonOffsetFaces(1);
    vtkMapper::SetResolveCoincidentTopologyPolygonOffsetParameters(0.0, 0.0);
    vtkMapper::SetResolveCoincidentTopologyLineOffsetParameters(0.0, 0.0);
    vtkMapper::SetResolveCoincidentTopologyPointOffsetParameter(0.0);

    m_renderer = vtkSmartPointer<vtkRenderer>::New();

    // ClippingRangeExpansion / NearClippingPlaneTolerance 使用 VTK 默认值。
    // 对 24-bit 以上深度缓冲，VTK 默认 near tolerance 本身就是 0.001；
    // 不再额外维护一套“CAD 专用”相机参数。

    // 不再叠加 FXAA。MSAA 已在光栅化阶段完成边线采样；再做 FXAA 会再次
    // 模糊 1px 左右的斜线，正是缩小后出现“虚线感”的主要来源之一。
    m_renderer->UseFXAAOff();
    // 普通 surface + edge actor 已由深度缓冲和 coincident-topology 处理遮挡。
    // HiddenLineRemoval 是 wireframe 渲染模式的额外算法，这里反而会让独立
    // CAD 边 actor 在复杂实体/浅视角下产生不连续片段。
    m_renderer->UseHiddenLineRemovalOff();
    m_renderer->SetBackground(235.0 / 255.0, 240.0 / 255.0, 246.0 / 255.0);
    m_renderer->SetBackground2(247.0 / 255.0, 249.0 / 255.0, 252.0 / 255.0);
    m_renderer->SetGradientBackground(true);
    m_renderer->SetLayer(0);

    // v39 - 真正的 CAD Edge Pass
    //
    // Layer 0：正常 Surface / 网格 / 后处理，先写颜色和真实深度。
    // Layer 1：只画 CAD B-Rep 拓扑边，保留 Layer 0 的 color + depth buffer。
    //
    // 这不是再“猜一个更大的 line offset”。VTK 9.2 的 PreserveDepthBuffer
    // 就是为重叠 renderer 复用已有 Z-buffer 准备的：CAD Edge 一定在 Face
    // 之后测试，因此线条颜色不再受同一 opaque pass 的 actor 顺序影响，
    // 同时隐藏/背面边仍会被 Layer 0 的真实 Surface 深度挡住。
    m_renderWindow->SetNumberOfLayers(2);
    m_renderWindow->AddRenderer(m_renderer);

    CadEdgePassState edgePass;
    edgePass.renderer = vtkSmartPointer<vtkRenderer>::New();
    edgePass.renderer->SetLayer(1);
    edgePass.renderer->PreserveColorBufferOn();
    edgePass.renderer->PreserveDepthBufferOn();
    edgePass.renderer->EraseOff();
    edgePass.renderer->InteractiveOff();
    edgePass.renderer->UseFXAAOff();
    edgePass.renderer->UseHiddenLineRemovalOff();
    edgePass.renderer->SetActiveCamera(m_renderer->GetActiveCamera());
    m_renderWindow->AddRenderer(edgePass.renderer);
    cadEdgePassStates().insert(this, edgePass);

    // 大模型交互 Surface composite。平时保持隐藏，静止画面仍由原来的
    // per-object Surface actors 负责，因此树高亮、Face/Edge 拾取和属性编辑
    // 完全不改；只有旋转/平移相机时才临时切到 composite presentation。
    CadSurfaceCompositeState surfaceComposite;
    surfaceComposite.mapper = vtkSmartPointer<CadSurfaceCompositeMapper>::New();
    surfaceComposite.attributes = vtkSmartPointer<vtkCompositeDataDisplayAttributes>::New();
    surfaceComposite.data = vtkSmartPointer<vtkMultiBlockDataSet>::New();
    surfaceComposite.mapper->SetCompositeDataDisplayAttributes(surfaceComposite.attributes);
    surfaceComposite.mapper->ScalarVisibilityOff();
    surfaceComposite.mapper->StaticOn();

    surfaceComposite.actor = vtkSmartPointer<vtkActor>::New();
    surfaceComposite.actor->SetMapper(surfaceComposite.mapper);
    surfaceComposite.actor->PickableOff();
    surfaceComposite.actor->SetVisibility(0);
    m_renderer->AddActor(surfaceComposite.actor);
    cadSurfaceCompositeStates().insert(this, surfaceComposite);

    // 同一个 CAD edge prop 同时保留在主 renderer（供既有 picker/registry 使用）
    // 和 edge renderer。主 renderer 开始绘制时临时隐藏这些 edge，结束后恢复；
    // 随后 layer 1 再真正绘制它们。这样不用改 PickManager/VisualWidgetService API。
    {
        CadEdgePassState* state = cadEdgePassState(this);
        if (state)
        {
            state->mainStartCallback = vtkSmartPointer<vtkCallbackCommand>::New();
            state->mainStartCallback->SetClientData(this);
            state->mainStartCallback->SetCallback(
                [](vtkObject*, unsigned long, void* clientData, void*)
                {
                    auto* self = static_cast<VisualizationWidget*>(clientData);
                    CadEdgePassState* pass = cadEdgePassState(self);
                    if (!pass)
                        return;

                    pass->savedVisibility.clear();

                    // CAD topology edge 无论静止还是拖动，都只由 Layer 1 绘制。
                    // 不再在交互期间退回主 Renderer，避免重新出现 line-on-surface
                    // 的共面深度竞争和一段黑、一段灰的问题。
                    for (vtkProp* prop : pass->activeProps)
                    {
                        if (!prop)
                            continue;
                        const int visible = prop->GetVisibility();
                        pass->savedVisibility.insert(prop, visible);
                        if (visible)
                            prop->SetVisibility(0);
                    }
                });
            m_renderer->AddObserver(vtkCommand::StartEvent, state->mainStartCallback);

            state->mainEndCallback = vtkSmartPointer<vtkCallbackCommand>::New();
            state->mainEndCallback->SetClientData(this);
            state->mainEndCallback->SetCallback(
                [](vtkObject*, unsigned long, void* clientData, void*)
                {
                    auto* self = static_cast<VisualizationWidget*>(clientData);
                    CadEdgePassState* pass = cadEdgePassState(self);
                    if (!pass)
                        return;

                    for (auto it = pass->savedVisibility.cbegin();
                         it != pass->savedVisibility.cend(); ++it)
                    {
                        if (it.key())
                            it.key()->SetVisibility(it.value());
                    }
                    pass->savedVisibility.clear();
                });
            m_renderer->AddObserver(vtkCommand::EndEvent, state->mainEndCallback);
        }
    }

    // ---------- LUT ----------
    m_lut = vtkSmartPointer<vtkLookupTable>::New();
    m_lut->SetNumberOfTableValues(256);
    m_lut->Build();

    // ---------- ScalarBar ----------
    m_scalarBar = vtkSmartPointer<vtkScalarBarActor>::New();
    m_scalarBar->SetLookupTable(m_lut);
    m_scalarBar->SetTitle(" ");
    m_scalarBar->SetNumberOfLabels(5);
    m_scalarBar->SetVisibility(false);

    m_scalarBar->GetTitleTextProperty()->SetFontSize(14);
    m_scalarBar->GetLabelTextProperty()->SetFontSize(12);

    m_renderer->AddActor2D(m_scalarBar);

    // ---------- Cube axes (scale ruler around content) ----------
    m_cubeAxesActor = vtkSmartPointer<vtkCubeAxesActor>::New();
    m_cubeAxesActor->SetCamera(m_renderer->GetActiveCamera());
    m_cubeAxesActor->SetFlyModeToOuterEdges();
    m_cubeAxesActor->DrawXGridlinesOff();
    m_cubeAxesActor->DrawYGridlinesOff();
    m_cubeAxesActor->DrawZGridlinesOff();
    m_cubeAxesActor->SetXTitle("X");
    m_cubeAxesActor->SetYTitle("Y");
    m_cubeAxesActor->SetZTitle("Z");
    m_cubeAxesActor->GetTitleTextProperty(0)->SetColor(0.0, 0.0, 0.0);
    m_cubeAxesActor->GetTitleTextProperty(1)->SetColor(0.0, 0.0, 0.0);
    m_cubeAxesActor->GetTitleTextProperty(2)->SetColor(0.0, 0.0, 0.0);
    m_cubeAxesActor->GetLabelTextProperty(0)->SetColor(0.0, 0.0, 0.0);
    m_cubeAxesActor->GetLabelTextProperty(1)->SetColor(0.0, 0.0, 0.0);
    m_cubeAxesActor->GetLabelTextProperty(2)->SetColor(0.0, 0.0, 0.0);
    m_cubeAxesActor->GetXAxesLinesProperty()->SetColor(0.0, 0.0, 0.0);
    m_cubeAxesActor->GetYAxesLinesProperty()->SetColor(0.0, 0.0, 0.0);
    m_cubeAxesActor->GetZAxesLinesProperty()->SetColor(0.0, 0.0, 0.0);
    m_cubeAxesActor->SetVisibility(0);
    m_renderer->AddActor(m_cubeAxesActor);

    // ---------- Orientation marker ----------
    m_axes = vtkSmartPointer<vtkAxesActor>::New();
    m_omw = vtkSmartPointer<vtkOrientationMarkerWidget>::New();
    m_omw->SetOrientationMarker(m_axes);
    m_omw->SetInteractor(m_vtkWidget->renderWindow()->GetInteractor());
    m_omw->SetEnabled(1);
    m_omw->InteractiveOff();
    m_omw->SetViewport(0.0, 0.0, 0.15, 0.15);

    installCameraInteractionObserver();
    resetCamera(false);
    render();
}

void VisualizationWidget::initViewToolbar()
{
    m_toolbar = new QFrame(this);
    m_toolbar->setObjectName("visualizationViewToolbar");
    m_toolbar->setAttribute(Qt::WA_StyledBackground, true);
    m_toolbar->setStyleSheet(
        "QFrame#visualizationViewToolbar {"
        "  background: transparent;"
        "  border: none;"
        "}"
        "QFrame#visualizationViewToolbar QToolButton {"
        "  background: transparent;"
        "  border: none;"
        "  border-radius: 4px;"
        "}"
        "QFrame#visualizationViewToolbar QToolButton:hover {"
        "  background-color: rgba(0, 0, 0, 0.06);"
        "}"
        "QFrame#visualizationViewToolbar QToolButton:pressed {"
        "  background-color: rgba(0, 0, 0, 0.12);"
        "}"
        "QFrame#visualizationToolbarSeparator {"
        "  background-color: rgba(0, 0, 0, 0.08);"
        "  width: 1px;"
        "  max-width: 1px;"
        "}"
    );

    auto* root = new QHBoxLayout(m_toolbar);
    root->setContentsMargins(12, 3, 12, 3);
    root->setSpacing(6);

    auto makeIconBtn = [this](const QString& iconPath, const QString& tip, auto fn)
    {
        auto* btn = new QToolButton(m_toolbar);
        btn->setAutoRaise(true);
        btn->setIcon(QIcon(iconPath));
        btn->setIconSize(QSize(16, 16));
        btn->setToolTip(tip);
        btn->setFixedSize(30, 30);
        connect(btn, &QToolButton::clicked, this, fn);
        return btn;
    };

    auto addSep = [this, root]()
    {
        auto* sep = new QFrame(m_toolbar);
        sep->setFrameShape(QFrame::VLine);
        sep->setObjectName("visualizationToolbarSeparator");
        sep->setFixedHeight(18);
        root->addWidget(sep);
    };

    root->addWidget(makeIconBtn(":/resources/icon/view_fit.svg", tr("重置并自适应视图"),
                                [this]()
                                {
                                    resetCamera(true);
                                }));
    root->addWidget(makeIconBtn(":/resources/icon/view_rotate_left.svg", tr("逆时针旋转"),
                                [this]()
                                {
                                    rotateCamera(-12.0, 0.0);
                                }));
    root->addWidget(makeIconBtn(":/resources/icon/view_rotate_right.svg", tr("顺时针旋转"),
                                [this]()
                                {
                                    rotateCamera(12.0, 0.0);
                                }));
    root->addWidget(makeIconBtn(":/resources/icon/view_zoom_in.svg", tr("放大"),
                                [this]()
                                {
                                    zoomCamera(1.15);
                                }));
    root->addWidget(makeIconBtn(":/resources/icon/view_zoom_out.svg", tr("缩小"),
                                [this]()
                                {
                                    zoomCamera(1.0 / 1.15);
                                }));

    m_projectionButton = makeIconBtn(QString(), tr("切换透视/正交"),
                                     [this]()
                                     {
                                         m_isParallelProjection = !m_isParallelProjection;
                                         if (m_renderer && m_renderer->GetActiveCamera())
                                         {
                                             m_renderer->GetActiveCamera()->SetParallelProjection(
                                                 m_isParallelProjection ? 1 : 0);
                                         }
                                         updateProjectionButtonIcon();
                                         updateCameraClippingRange();
                                         render();
                                     });
    updateProjectionButtonIcon();
    root->addWidget(m_projectionButton);

    m_scaleButton =
        makeIconBtn(QString(), tr("显示/隐藏尺度标尺"),
                    [this]()
                    {
                        m_isScaleVisible = !m_isScaleVisible;
                        if (m_cubeAxesActor && m_renderer)
                        {
                            double bounds[6] = {0.0, -1.0, 0.0, -1.0, 0.0, -1.0};
                            m_renderer->ComputeVisiblePropBounds(bounds);
                            const bool hasBounds = bounds[0] <= bounds[1] &&
                                                   bounds[2] <= bounds[3] && bounds[4] <= bounds[5];
                            if (hasBounds)
                            {
                                m_cubeAxesActor->SetBounds(bounds);
                                m_cubeAxesActor->SetVisibility(m_isScaleVisible ? 1 : 0);
                            }
                            else
                            {
                                m_cubeAxesActor->SetVisibility(0);
                            }
                        }
                        updateScaleButtonIcon();
                        render();
                    });
    updateScaleButtonIcon();
    root->addWidget(m_scaleButton);

    addSep();

    root->addWidget(makeIconBtn(":/resources/icon/view_front.png", tr("前视图"),
                                [this]()
                                {
                                    setCameraToAxis(0.0, -1.0, 0.0);
                                }));
    root->addWidget(makeIconBtn(":/resources/icon/view_back.png", tr("后视图"),
                                [this]()
                                {
                                    setCameraToAxis(0.0, 1.0, 0.0);
                                }));
    root->addWidget(makeIconBtn(":/resources/icon/view_left.png", tr("左视图"),
                                [this]()
                                {
                                    setCameraToAxis(-1.0, 0.0, 0.0);
                                }));
    root->addWidget(makeIconBtn(":/resources/icon/view_right.png", tr("右视图"),
                                [this]()
                                {
                                    setCameraToAxis(1.0, 0.0, 0.0);
                                }));
    root->addWidget(makeIconBtn(":/resources/icon/view_top.png", tr("顶视图"),
                                [this]()
                                {
                                    setCameraToAxis(0.0, 0.0, 1.0);
                                }));
    root->addWidget(makeIconBtn(":/resources/icon/view_bottom.png", tr("底视图"),
                                [this]()
                                {
                                    setCameraToAxis(0.0, 0.0, -1.0);
                                }));

    root->addStretch(1);

    m_opacityButton = new QToolButton(m_toolbar);
    m_opacityButton->setObjectName("opacityButton");
    m_opacityButton->setAutoRaise(true);
    m_opacityButton->setToolTip(tr("整体透明度"));
    m_opacityButton->setIcon(QIcon(":/resources/icon/view_opacity.svg"));
    m_opacityButton->setIconSize(QSize(16, 16));
    m_opacityButton->setFixedSize(30, 30);
    m_opacityButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
    root->addWidget(m_opacityButton);

    m_opacityMenu = new QMenu(m_toolbar);
    m_opacityMenu->setWindowFlags(m_opacityMenu->windowFlags() | Qt::FramelessWindowHint);
    m_opacityMenu->setObjectName("visualizationOpacityMenu");
    m_opacityMenu->setStyleSheet(
        "QMenu#visualizationOpacityMenu {"
        "  background-color: #ffffff;"
        "  border: 1px solid #dcdfe6;"
        "  border-radius: 4px;"
        "  padding: 4px;"
        "}"
        "QLabel#visualizationOpacityPercentLabel {"
        "  font-family: 'Microsoft YaHei', sans-serif;"
        "  font-size: 11px;"
        "  color: #606266;"
        "  font-weight: bold;"
        "}"
        "QSlider::groove:vertical {"
        "  background: #eef2f6;"
        "  width: 6px;"
        "  border-radius: 3px;"
        "}"
        "QSlider::handle:vertical {"
        "  background: #1a5fb4;"
        "  height: 12px;"
        "  width: 12px;"
        "  margin: 0 -3px;"
        "  border-radius: 6px;"
        "}"
        "QSlider::handle:vertical:hover {"
        "  background: #5294e2;"
        "}"
        "QSlider::sub-page:vertical {"
        "  background: #eef2f6;"
        "  border-radius: 3px;"
        "}"
        "QSlider::add-page:vertical {"
        "  background: #1a5fb4;"
        "  border-radius: 3px;"
        "}"
    );

    auto* popupWidget = new QWidget(m_opacityMenu);
    auto* popupLayout = new QVBoxLayout(popupWidget);
    popupLayout->setContentsMargins(10, 8, 10, 8);
    popupLayout->setSpacing(8);

    m_opacityPercentLabel = new QLabel(tr("100%"), popupWidget);
    m_opacityPercentLabel->setAlignment(Qt::AlignCenter);
    m_opacityPercentLabel->setObjectName("visualizationOpacityPercentLabel");
    popupLayout->addWidget(m_opacityPercentLabel);

    m_globalOpacitySlider = new QSlider(Qt::Vertical, popupWidget);
    m_globalOpacitySlider->setRange(15, 100);
    m_globalOpacitySlider->setFixedHeight(140);
    m_globalOpacitySlider->setValue(100);
    m_globalOpacitySlider->setObjectName("visualizationOpacitySlider");
    popupLayout->addWidget(m_globalOpacitySlider, 1, Qt::AlignHCenter);

    connect(m_globalOpacitySlider, &QSlider::valueChanged, this,
            [this](int value)
            {
                applyGlobalOpacity(static_cast<double>(value) / 100.0);
                if (m_opacityPercentLabel)
                    m_opacityPercentLabel->setText(QString::number(value) + "%");
                if (m_opacityButton)
                    m_opacityButton->setText(QString::number(value) + "% ▾");
            });

    auto* action = new QWidgetAction(m_opacityMenu);
    action->setDefaultWidget(popupWidget);
    m_opacityMenu->addAction(action);

    connect(m_opacityButton, &QToolButton::clicked, this,
            [this]()
            {
                if (!m_opacityMenu || !m_opacityButton)
                    return;
                const QPoint p =
                    m_opacityButton->mapToGlobal(QPoint(0, m_opacityButton->height() + 4));
                m_opacityMenu->popup(p);
            });

    layoutFloatingOverlays();
    m_toolbar->show();
}

void VisualizationWidget::layoutFloatingOverlays()
{
    if (m_toolbar)
    {
        const int toolbarHeight = 36;
        m_toolbar->setGeometry(0, 0, width(), toolbarHeight);
        m_toolbar->raise();
    }
}

void VisualizationWidget::render()
{
    if (ProjectOpenState::active()) return;
    if (!m_renderWindow)
        return;

    // add/remove/show/hide 只把场景包围盒标成 dirty。几十/几百个 Actor 的批处理
    // 不再每次都 ComputeVisiblePropBounds；真正提交这一帧之前最多统一算一次。
    // 普通模型树选择并不改变 bounds，因此点击节点仍是纯 Render fast path。
    if (sceneBoundsDirty(this))
        updateCameraClippingRange();

    m_renderWindow->Render();
    // QVTKOpenGLNativeWidget 使用独立 FBO；完成 VTK 帧后还要确保 Qt 合成新画面。
    // update() 只请求一次合并后的 paintGL，不会再次重复计算整个 VTK 场景。
    if (m_vtkWidget && m_vtkWidget->isVisible())
        m_vtkWidget->update();
}

void VisualizationWidget::updateCameraClippingRange()
{
    if (!m_renderer || !m_renderer->GetActiveCamera())
        return;

    double bounds[6] = {0.0, -1.0, 0.0, -1.0, 0.0, -1.0};
    m_renderer->ComputeVisiblePropBounds(bounds);
    const bool validBounds = bounds[0] <= bounds[1] && bounds[2] <= bounds[3] &&
                             bounds[4] <= bounds[5];
    if (!validBounds)
    {
        if (m_cubeAxesActor)
            m_cubeAxesActor->SetVisibility(0);
        setSceneBoundsDirty(this, false);
        return;
    }

    // 同一次 bounds 扫描同时维护比例尺/坐标轴范围，避免 VisibilityWidget
    // 之前为 cube axes 和 clipping range 连续扫描两遍全部 prop。
    if (m_cubeAxesActor)
    {
        m_cubeAxesActor->SetVisibility(m_isScaleVisible ? 1 : 0);
        if (m_isScaleVisible)
            m_cubeAxesActor->SetBounds(bounds);
    }

    // 使用当前可见对象的包围盒重新计算紧凑 near/far。这里刻意不人为扩大
    // clipping range；对透视相机来说 near 过小会显著浪费 Z-buffer 精度。
    m_renderer->ResetCameraClippingRange(bounds);
    setSceneBoundsDirty(this, false);
}

void VisualizationWidget::installCameraInteractionObserver()
{
    vtkRenderWindowInteractor* iren = interactor();
    if (!iren || m_cameraInteractionCallback)
        return;

    m_cameraInteractionCallback = vtkSmartPointer<vtkCallbackCommand>::New();
    m_cameraInteractionCallback->SetClientData(this);
    m_cameraInteractionCallback->SetCallback(
        [](vtkObject*, unsigned long eventId, void* clientData, void*)
        {
            auto* self = static_cast<VisualizationWidget*>(clientData);
            if (!self)
                return;

            if (eventId == vtkCommand::StartInteractionEvent)
            {
                // Edge Pass 始终保持 v42 的完整质量；只把大量 Surface actors
                // 临时替换为一个 composite presentation。没有改变 OCC/VTK 原始
                // Face 数据，且 composite actor PickableOff。
                activateCadSurfaceComposite(self);
                if (self->m_renderer && self->m_renderer->GetUseDepthPeeling())
                {
                    self->m_depthPeelingSuspended = true;
                    self->m_renderer->SetUseDepthPeeling(false);
                }
                return;
            }

            if (eventId == vtkCommand::EndInteractionEvent)
            {
                const bool restored = deactivateCadSurfaceComposite(self);
                const bool restoredPeeling = self->m_depthPeelingSuspended;
                if (self->m_depthPeelingSuspended)
                {
                    self->m_depthPeelingSuspended = false;
                    if (self->m_renderer)
                        self->m_renderer->SetUseDepthPeeling(true);
                }

                // 交互结束后统一刷新裁剪范围，避免拖动过程中反复扫描场景。
                self->updateCameraClippingRange();

                // 如果交互期间启用了 Surface composite 或暂停了深度剥离，补一帧恢复高质量渲染。
                if (restored || restoredPeeling)
                    self->render();
            }
        });

    m_cameraInteractionTag = iren->AddObserver(vtkCommand::StartInteractionEvent,
                                                m_cameraInteractionCallback);
    m_cameraEndInteractionTag = iren->AddObserver(vtkCommand::EndInteractionEvent,
                                                   m_cameraInteractionCallback);
}

void VisualizationWidget::resetCamera(bool renderNow)
{
    if (m_renderer)
    {
        m_renderer->ResetCamera();
        updateCameraClippingRange();
    }
    if (renderNow)
        render();
}

vtkRenderer* VisualizationWidget::renderer() const
{
    return m_renderer;
}

vtkRenderWindow* VisualizationWidget::renderWindow() const
{
    return m_renderWindow;
}

vtkRenderWindowInteractor* VisualizationWidget::interactor() const
{
    return m_vtkWidget ? m_vtkWidget->renderWindow()->GetInteractor() : nullptr;
}

// ---------------- Actor registry ----------------

bool VisualizationWidget::addProp(const QString& id, vtkSmartPointer<vtkProp> prop,
                                  const QString& group, const QString& name, bool resetCam,
                                  bool renderNow)
{
    if (id.isEmpty() || !prop)
        return false;

    showVisualizationView();
    if (m_registry.contains(id))
        return false;

    Item it;
    it.id = id;
    it.name = name;
    it.group = group;
    it.prop = prop;
    // 保留 Actor 自己的初始显隐（preview/pick actor 常常一开始就是隐藏的）。
    // Group 只是一层临时总开关，不再覆盖对象自身的 visible 状态。
    it.visible = prop->GetVisibility() != 0;

    const bool groupVisible = group.isEmpty() ? true : groupVisibilityState(this).value(group, true);
    prop->SetVisibility((it.visible && groupVisible) ? 1 : 0);

    // Regenerated/reopened meshes inherit the visible global slider setting.
    if (m_globalOpacitySlider && m_globalOpacitySlider->value() < 100)
        if (auto* actor = vtkActor::SafeDownCast(prop))
            actor->GetProperty()->SetOpacity(m_globalOpacitySlider->value() / 100.0);

    m_renderer->AddViewProp(prop.GetPointer());
    m_registry.insert(id, it);

    // CAD topology edge enters the dedicated second pass. The normal per-object
    // id is "<uuid>_edge"; pure wire/sketch has no sibling "<uuid>_face" and
    // therefore deliberately stays in the normal renderer. The large-model
    // merged edge actor has its own fixed id.
    const bool isCadEdgePassProp =
        group == QStringLiteral("Geometry") &&
        (id == QStringLiteral("__geometry_cad_edge_batch") ||
         (id.endsWith(QStringLiteral("_edge")) &&
          m_registry.contains(id.left(id.size() - 5) + QStringLiteral("_face"))));

    if (isCadEdgePassProp)
    {
        if (CadEdgePassState* state = cadEdgePassState(this))
        {
            vtkProp* rawProp = prop.GetPointer();
            state->allProps.insert(rawProp);

            // 只把当前真正可见的 CAD edge 放进第二 renderer。
            // 这样大型 STEP 的几百个隐藏 edge proxy 不再参与 layer-1 prop traversal。
            if (rawProp && rawProp->GetVisibility() != 0)
            {
                if (state->renderer)
                    state->renderer->AddViewProp(rawProp);
                state->activeProps.insert(rawProp);
            }
        }
    }

    const bool isCadSurfaceProp =
        group == QStringLiteral("Geometry") &&
        id.endsWith(QStringLiteral("_face")) &&
        !id.startsWith(QStringLiteral("__")) &&
        !id.startsWith(QStringLiteral("pick.")) &&
        !id.contains(QStringLiteral("_preview_")) &&
        !id.contains(QStringLiteral("_pick_"));

    if (isCadSurfaceProp)
    {
        if (CadSurfaceCompositeState* state = cadSurfaceCompositeState(this))
        {
            state->allProps.insert(prop.GetPointer());
            state->geometryDirty = true;
        }
    }

    setSceneBoundsDirty(this, true);
    if (!m_selectionRebuilding && !m_selectionOrder.isEmpty() &&
        (id == QStringLiteral("mesh.imported.surface") ||
         id == QStringLiteral("mesh.localTrial.preview") ||
         (group == QStringLiteral("Geometry") && id.endsWith(QStringLiteral("_face")))))
        refreshSelectionHighlight();

    if (resetCam)
        resetCamera(false);
    if (renderNow)
        render();
    return true;
}

bool VisualizationWidget::removeProp(const QString& id, bool renderNow)
{
    auto it = m_registry.find(id);
    if (it == m_registry.end())
        return false;

    if (it.value().prop)
    {
        vtkProp* rawProp = it.value().prop.GetPointer();

        if (CadSurfaceCompositeState* surfaceState = cadSurfaceCompositeState(this))
        {
            if (surfaceState->allProps.contains(rawProp))
            {
                deactivateCadSurfaceComposite(this);
                surfaceState->allProps.remove(rawProp);
                surfaceState->blockData.remove(rawProp);
                surfaceState->savedVisibility.remove(rawProp);
                surfaceState->geometryDirty = true;
            }
        }

        m_renderer->RemoveViewProp(it.value().prop);
        if (CadEdgePassState* state = cadEdgePassState(this))
        {
            if (state->renderer)
                state->renderer->RemoveViewProp(rawProp);
            state->allProps.remove(rawProp);
            state->activeProps.remove(rawProp);
            state->savedVisibility.remove(rawProp);
        }
    }

    const bool selectionSourceRemoved =
        id == QStringLiteral("mesh.imported.surface") ||
        id == QStringLiteral("mesh.localTrial.preview") ||
        (it.value().group == QStringLiteral("Geometry") && id.endsWith(QStringLiteral("_face")));
    m_registry.erase(it);

    setSceneBoundsDirty(this, true);
    if (selectionSourceRemoved && !m_selectionRebuilding && !m_selectionOrder.isEmpty())
        refreshSelectionHighlight();
    if (renderNow)
        render();
    return true;
}

void VisualizationWidget::clearAll(bool renderNow)
{
    // A new project/scene must not inherit any previous document's domain highlights.
    m_selectionRequests.clear();
    m_selectionOrder.clear();
    m_selectionCadActive = false;
    deactivateCadSurfaceComposite(this);

    for (auto it = m_registry.begin(); it != m_registry.end(); ++it)
    {
        if (it.value().prop)
        {
            m_renderer->RemoveViewProp(it.value().prop);
            if (CadEdgePassState* state = cadEdgePassState(this))
            {
                if (state->renderer)
                    state->renderer->RemoveViewProp(it.value().prop);
            }
        }
    }
    if (CadEdgePassState* state = cadEdgePassState(this))
    {
        state->allProps.clear();
        state->activeProps.clear();
        state->savedVisibility.clear();
    }
    if (CadSurfaceCompositeState* state = cadSurfaceCompositeState(this))
    {
        state->allProps.clear();
        state->blockData.clear();
        state->savedVisibility.clear();
        state->geometryDirty = true;
        state->active = false;
        if (state->actor)
            state->actor->SetVisibility(0);
    }
    m_registry.clear();
    groupVisibilityState(this).clear();

    if (m_cubeAxesActor)
        m_cubeAxesActor->SetVisibility(0);

    setSceneBoundsDirty(this, false);
    if (renderNow)
        render();
}

vtkProp* VisualizationWidget::getProp(const QString& id) const
{
    auto it = m_registry.find(id);
    return (it == m_registry.end()) ? nullptr : it.value().prop;
}

QList<QString> VisualizationWidget::allIds() const
{
    return m_registry.keys();
}

bool VisualizationWidget::setVisible(const QString& id, bool on, bool renderNow)
{
    auto it = m_registry.find(id);
    if (it == m_registry.end())
        return false;

    it.value().visible = on;
    if (it.value().prop)
    {
        const bool groupVisible =
            it.value().group.isEmpty() ? true : groupVisibilityState(this).value(it.value().group, true);
        it.value().prop->SetVisibility((on && groupVisible) ? 1 : 0);

        if (CadEdgePassState* state = cadEdgePassState(this))
        {
            vtkProp* rawProp = it.value().prop.GetPointer();
            if (state->allProps.contains(rawProp))
            {
                const bool active = rawProp && rawProp->GetVisibility() != 0;
                if (active && !state->activeProps.contains(rawProp))
                {
                    if (state->renderer)
                        state->renderer->AddViewProp(rawProp);
                    state->activeProps.insert(rawProp);
                }
                else if (!active && state->activeProps.contains(rawProp))
                {
                    if (state->renderer)
                        state->renderer->RemoveViewProp(rawProp);
                    state->activeProps.remove(rawProp);
                }
            }
        }
    }

    setSceneBoundsDirty(this, true);
    if (!m_selectionRebuilding && !m_selectionOrder.isEmpty() &&
        (id == QStringLiteral("mesh.imported.surface") ||
         id == QStringLiteral("mesh.localTrial.preview") ||
         it.value().group == QStringLiteral("Geometry")))
        refreshSelectionHighlight();
    if (renderNow)
        render();
    return true;
}

void VisualizationWidget::setGroupVisible(const QString& group, bool on, bool renderNow)
{
    // Group visibility is a temporary presentation gate. It must not destroy the
    // per-object visibility remembered by setVisible(). This is important for CAD:
    // switching to mesh/postprocessing and back must not resurrect hidden history
    // objects or the individual edge proxies hidden by the large-model batch.
    groupVisibilityState(this).insert(group, on);

    for (auto it = m_registry.begin(); it != m_registry.end(); ++it)
    {
        if (it.value().group != group || !it.value().prop)
            continue;

        it.value().prop->SetVisibility((it.value().visible && on) ? 1 : 0);

        if (CadEdgePassState* state = cadEdgePassState(this))
        {
            vtkProp* rawProp = it.value().prop.GetPointer();
            if (!state->allProps.contains(rawProp))
                continue;

            const bool active = rawProp && rawProp->GetVisibility() != 0;
            if (active && !state->activeProps.contains(rawProp))
            {
                if (state->renderer)
                    state->renderer->AddViewProp(rawProp);
                state->activeProps.insert(rawProp);
            }
            else if (!active && state->activeProps.contains(rawProp))
            {
                if (state->renderer)
                    state->renderer->RemoveViewProp(rawProp);
                state->activeProps.remove(rawProp);
            }
        }
    }

    setSceneBoundsDirty(this, true);
    if (!m_selectionRebuilding && !m_selectionOrder.isEmpty() &&
        group == QStringLiteral("Geometry"))
        refreshSelectionHighlight();
    if (renderNow)
        render();
}

bool VisualizationWidget::setOpacity(const QString& id, double alpha, bool renderNow)
{
    auto it = m_registry.find(id);
    if (it == m_registry.end())
        return false;

    auto* actor = vtkActor::SafeDownCast(it.value().prop);
    if (!actor)
        return false;

    actor->GetProperty()->SetOpacity(alpha);
    if (alpha < 1.0 && m_renderer)
    {
        m_renderWindow->SetMultiSamples(0);
        m_renderer->SetUseDepthPeeling(true);
        m_renderer->SetMaximumNumberOfPeels(4);
        m_renderer->SetOcclusionRatio(0.05);
    }
    if (renderNow)
        render();
    return true;
}

void VisualizationWidget::applyGlobalOpacity(double alpha, bool renderNow)
{
    const double clamped = qBound(0.05, alpha, 1.0);
    // Depth peeling orders nested domain surfaces for transparency. MSAA must
    // be disabled for this pass; restore the normal opaque-view setting later.
    if (m_renderer && m_renderWindow)
    {
        m_depthPeelingSuspended = false;
        m_renderWindow->SetMultiSamples(clamped < 1.0 ? 0 : 4);
        m_renderer->SetUseDepthPeeling(clamped < 1.0);
        m_renderer->SetMaximumNumberOfPeels(4);
        m_renderer->SetOcclusionRatio(0.05);
    }
    for (auto it = m_registry.begin(); it != m_registry.end(); ++it)
    {
        auto* actor = vtkActor::SafeDownCast(it.value().prop);
        if (!actor)
            continue;
        actor->GetProperty()->SetOpacity(clamped);
    }
    if (renderNow)
        render();
}

bool VisualizationWidget::setTransform(const QString& id, vtkTransform* tr, bool renderNow)
{
    auto it = m_registry.find(id);
    if (it == m_registry.end())
        return false;

    auto* p3d = vtkProp3D::SafeDownCast(it.value().prop);
    if (!p3d)
        return false;

    p3d->SetUserTransform(tr);
    if (CadSurfaceCompositeState* state = cadSurfaceCompositeState(this))
    {
        if (state->allProps.contains(it.value().prop.GetPointer()))
            state->geometryDirty = true;
    }
    setSceneBoundsDirty(this, true);
    if (renderNow)
        render();
    return true;
}

// ---------------- LUT & ScalarBar ----------------

void VisualizationWidget::setLookupTable(vtkLookupTable* lut, bool applyToAllActors, bool renderNow)
{
    if (!lut)
        return;

    m_lut = lut;
    m_scalarBar->SetLookupTable(m_lut);

    if (applyToAllActors)
    {
        for (auto it = m_registry.begin(); it != m_registry.end(); ++it)
        {
            vtkMapper* mp = actorMapper(it.value().prop);
            if (mp)
                mp->SetLookupTable(m_lut);
        }
    }

    if (renderNow)
        render();
}

vtkLookupTable* VisualizationWidget::lookupTable() const
{
    return m_lut;
}

vtkScalarBarActor* VisualizationWidget::scalarBarActor() const
{
    return m_scalarBar;
}

void VisualizationWidget::showScalarBar(bool on, bool renderNow)
{
    if (m_scalarBar)
        m_scalarBar->SetVisibility(on ? 1 : 0);
    if (renderNow)
        render();
}

bool VisualizationWidget::isScalarBarVisible() const
{
    return m_scalarBar && m_scalarBar->GetVisibility() != 0;
}

void VisualizationWidget::setScalarBarTitle(const QString& title, bool renderNow)
{
    if (m_scalarBar)
        m_scalarBar->SetTitle(title.toUtf8().constData());
    if (renderNow)
        render();
}

void VisualizationWidget::setScalarBarNumberOfLabels(int n, bool renderNow)
{
    if (m_scalarBar)
        m_scalarBar->SetNumberOfLabels(n);
    if (renderNow)
        render();
}

vtkMapper* VisualizationWidget::actorMapper(vtkProp* prop)
{
    auto* actor = vtkActor::SafeDownCast(prop);
    return actor ? actor->GetMapper() : nullptr;
}

bool VisualizationWidget::applyLookupTableToActor(const QString& id, const QString& scalarArrayName,
                                                  double rangeMin, double rangeMax, bool useRange,
                                                  bool renderNow)
{
    auto it = m_registry.find(id);
    if (it == m_registry.end())
        return false;

    auto* actor = vtkActor::SafeDownCast(it.value().prop);
    if (!actor)
        return false;

    vtkMapper* mp = actor->GetMapper();
    if (!mp)
        return false;

    mp->SetLookupTable(m_lut);

    if (!scalarArrayName.isEmpty())
    {
        mp->SelectColorArray(scalarArrayName.toUtf8().constData());
        mp->SetScalarModeToUsePointFieldData(); // 如需 cell
                                                // data：SetScalarModeToUseCellFieldData()
        mp->ScalarVisibilityOn();
    }

    if (useRange)
    {
        mp->SetScalarRange(rangeMin, rangeMax);
    }

    mp->SetColorModeToMapScalars();

    if (renderNow)
        render();
    return true;
}

bool VisualizationWidget::updateActorPolyData(const QString& id, vtkPolyData* poly, bool renderNow)
{
    if (!poly)
        return false;

    auto it = m_registry.find(id);
    if (it == m_registry.end())
        return false;

    auto* actor = vtkActor::SafeDownCast(it.value().prop);
    if (!actor)
        return false;

    auto* pdMapper = vtkPolyDataMapper::SafeDownCast(actor->GetMapper());
    if (!pdMapper)
        return false;

    pdMapper->SetInputData(poly);
    pdMapper->Update();
    if (CadSurfaceCompositeState* state = cadSurfaceCompositeState(this))
    {
        if (state->allProps.contains(it.value().prop.GetPointer()))
            state->geometryDirty = true;
    }
    setSceneBoundsDirty(this, true);

    if (renderNow)
        render();
    return true;
}

bool VisualizationWidget::showCurveFromTraceFile(const QString& traceFilePath, const QString& xField,
                                              const QStringList& yFields, QString* errMsg)
{
    if (!m_curvePlotWidget || traceFilePath.isEmpty())
        return false;

    const QSet<QString> yFieldSet(yFields.begin(), yFields.end());
    const bool ok = m_curvePlotWidget->loadDataFromTraceFile(traceFilePath, xField, yFieldSet, errMsg);
    if (ok && m_stack)
        m_stack->setCurrentWidget(m_curvePlotWidget);
    return ok;
}

void VisualizationWidget::showVisualizationView()
{
    if (m_stack && m_vtkWidget)
        m_stack->setCurrentWidget(m_vtkWidget);
}

void VisualizationWidget::setViewToolbarVisible(bool visible)
{
    if (m_toolbar)
        m_toolbar->setVisible(visible);
}

void VisualizationWidget::setSketchModeEnabled(bool enabled, const QString& title)
{
    Q_UNUSED(title);

    if (enabled == m_isSketchMode)
        return;

    m_isSketchMode = enabled;
    if (enabled)
    {
        m_savedToolbarVisible = m_toolbar ? m_toolbar->isVisible() : true;
        m_savedScalarBarVisible = isScalarBarVisible();
        m_savedScaleVisible = m_isScaleVisible;
        m_savedOrientationMarkerVisible = m_omw && m_omw->GetEnabled() != 0;

        if (m_toolbar)
            m_toolbar->hide();
        if (m_scalarBar)
            m_scalarBar->SetVisibility(0);
        if (m_cubeAxesActor)
            m_cubeAxesActor->SetVisibility(0);
        if (m_omw)
            m_omw->SetEnabled(0);
    }
    else
    {
        if (m_toolbar)
            m_toolbar->setVisible(m_savedToolbarVisible);
        if (m_scalarBar)
            m_scalarBar->SetVisibility(m_savedScalarBarVisible ? 1 : 0);
        if (m_cubeAxesActor)
            m_cubeAxesActor->SetVisibility(m_savedScaleVisible ? 1 : 0);
        if (m_omw)
            m_omw->SetEnabled(m_savedOrientationMarkerVisible ? 1 : 0);
    }

    layoutFloatingOverlays();
    render();
}

void VisualizationWidget::setSketchStatusText(const QString& text)
{
    Q_UNUSED(text);
}

// ---------------- Orientation marker ----------------

void VisualizationWidget::showOrientationMarker(bool on)
{
    if (!m_omw)
        return;
    m_omw->SetEnabled(on ? 1 : 0);
    render();
}

void VisualizationWidget::setCameraToAxis(double x, double y, double z)
{
    if (!m_renderer || !m_renderer->GetActiveCamera())
        return;

    m_renderer->ResetCamera();
    vtkCamera* camera = m_renderer->GetActiveCamera();

    double fp[3] = {0.0, 0.0, 0.0};
    double pos[3] = {0.0, 0.0, 1.0};
    camera->GetFocalPoint(fp);
    camera->GetPosition(pos);

    const double distance =
        std::sqrt((pos[0] - fp[0]) * (pos[0] - fp[0]) + (pos[1] - fp[1]) * (pos[1] - fp[1]) +
                  (pos[2] - fp[2]) * (pos[2] - fp[2]));

    camera->SetPosition(fp[0] + x * distance, fp[1] + y * distance, fp[2] + z * distance);
    camera->SetViewUp(0.0, 0.0, 1.0);
    if (z != 0.0)
    {
        camera->SetViewUp(0.0, 1.0, 0.0);
    }

    updateCameraClippingRange();
    render();
}

void VisualizationWidget::rotateCamera(double azimuthDeg, double elevationDeg)
{
    if (!m_renderer || !m_renderer->GetActiveCamera())
        return;
    vtkCamera* camera = m_renderer->GetActiveCamera();
    camera->Azimuth(azimuthDeg);
    camera->Elevation(elevationDeg);
    camera->OrthogonalizeViewUp();
    updateCameraClippingRange();
    render();
}

void VisualizationWidget::zoomCamera(double factor)
{
    if (!m_renderer || !m_renderer->GetActiveCamera())
        return;
    vtkCamera* camera = m_renderer->GetActiveCamera();
    camera->Dolly(factor);
    updateCameraClippingRange();
    render();
}

void VisualizationWidget::updateProjectionButtonIcon()
{
    if (!m_projectionButton)
        return;
    const QString icon = m_isParallelProjection ? QString(":/resources/icon/parallel.png")
                                                : QString(":/resources/icon/perspective.png");
    m_projectionButton->setIcon(QIcon(icon));
    m_projectionButton->setIconSize(QSize(16, 16));
}

void VisualizationWidget::updateScaleButtonIcon()
{
    if (!m_scaleButton)
        return;
    const QString icon = m_isScaleVisible ? QString(":/resources/icon/view_scale_on.svg")
                                          : QString(":/resources/icon/view_scale_off.svg");
    m_scaleButton->setIcon(QIcon(icon));
    m_scaleButton->setIconSize(QSize(16, 16));
}

void VisualizationWidget::applyUiTheme(const QString& themeName)
{
    const QString theme = StyleManager::normalizeThemeName(themeName);
    const bool dark = theme == QStringLiteral("dark");

    // Neutral CAD workspace rather than an almost white VTK canvas.
    // Preserve the separate dark and blue user-selected themes below.
    double background[3] = {235.0 / 255.0, 240.0 / 255.0, 246.0 / 255.0};
    double background2[3] = {247.0 / 255.0, 249.0 / 255.0, 252.0 / 255.0};
    double textColor[3] = {0.0, 0.0, 0.0};

    if (dark)
    {
        background[0] = 30.0 / 255.0;
        background[1] = 36.0 / 255.0;
        background[2] = 42.0 / 255.0;
        background2[0] = 43.0 / 255.0;
        background2[1] = 51.0 / 255.0;
        background2[2] = 59.0 / 255.0;
        textColor[0] = 220.0 / 255.0;
        textColor[1] = 229.0 / 255.0;
        textColor[2] = 236.0 / 255.0;
    }
    else if (theme == QStringLiteral("blue"))
    {
        background[0] = 230.0 / 255.0;
        background[1] = 241.0 / 255.0;
        background[2] = 248.0 / 255.0;
        background2[0] = 245.0 / 255.0;
        background2[1] = 250.0 / 255.0;
        background2[2] = 253.0 / 255.0;
    }

    if (m_renderer)
    {
        m_renderer->SetBackground(background);
        m_renderer->SetBackground2(background2);
    }

    if (m_scalarBar)
    {
        m_scalarBar->GetTitleTextProperty()->SetColor(textColor);
        m_scalarBar->GetLabelTextProperty()->SetColor(textColor);
        m_scalarBar->Modified();
    }

    if (m_cubeAxesActor)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            m_cubeAxesActor->GetTitleTextProperty(axis)->SetColor(textColor);
            m_cubeAxesActor->GetLabelTextProperty(axis)->SetColor(textColor);
        }
        m_cubeAxesActor->GetXAxesLinesProperty()->SetColor(textColor);
        m_cubeAxesActor->GetYAxesLinesProperty()->SetColor(textColor);
        m_cubeAxesActor->GetZAxesLinesProperty()->SetColor(textColor);
        m_cubeAxesActor->Modified();
    }

    if (m_axes)
    {
        vtkCaptionActor2D* captions[] = {m_axes->GetXAxisCaptionActor2D(),
                                         m_axes->GetYAxisCaptionActor2D(),
                                         m_axes->GetZAxisCaptionActor2D()};
        for (vtkCaptionActor2D* caption : captions)
        {
            if (caption && caption->GetCaptionTextProperty())
                caption->GetCaptionTextProperty()->SetColor(textColor);
        }
        m_axes->Modified();
    }

    if (m_toolbar)
    {
        const QString hover = dark ? QStringLiteral("rgba(255, 255, 255, 0.08)")
                                   : QStringLiteral("rgba(0, 0, 0, 0.06)");
        const QString pressed = dark ? QStringLiteral("rgba(255, 255, 255, 0.14)")
                                     : QStringLiteral("rgba(0, 0, 0, 0.12)");
        const QString separator = dark ? QStringLiteral("rgba(255, 255, 255, 0.14)")
                                       : QStringLiteral("rgba(0, 0, 0, 0.08)");
        m_toolbar->setStyleSheet(QStringLiteral(
            "QFrame#visualizationViewToolbar { background: transparent; border: none; }"
            "QFrame#visualizationViewToolbar QToolButton { background: transparent; border: none; "
            "border-radius: 4px; }"
            "QFrame#visualizationViewToolbar QToolButton:hover { background-color: %1; }"
            "QFrame#visualizationViewToolbar QToolButton:pressed { background-color: %2; }"
            "QFrame#visualizationToolbarSeparator { background-color: %3; width: 1px; "
            "max-width: 1px; }")
                                     .arg(hover, pressed, separator));
    }

    render();
}


// ===== Central view-selection presentation =====
namespace {
constexpr const char* kUnifiedSelectionActor = "selection.unified.mesh";
}

void VisualizationWidget::showSelection(const QString& owner, const ViewportSelectionRequest& request)
{
    if (owner.isEmpty()) return;
    const bool same = m_selectionRequests.contains(owner) && m_selectionRequests.value(owner) == request
                      && !m_selectionOrder.isEmpty() && m_selectionOrder.last() == owner;
    if (same) return;
    m_selectionRequests.insert(owner, request);
    m_selectionOrder.removeAll(owner);
    m_selectionOrder.append(owner);
    refreshSelectionHighlight();
}

void VisualizationWidget::clearSelection(const QString& owner)
{
    if (owner.isEmpty() || !m_selectionRequests.contains(owner)) return;
    const bool wasActive = !m_selectionOrder.isEmpty() && m_selectionOrder.last() == owner;
    m_selectionRequests.remove(owner);
    m_selectionOrder.removeAll(owner);
    if (wasActive) refreshSelectionHighlight();
}

void VisualizationWidget::refreshSelectionHighlight()
{
    if (m_selectionRebuilding) return;
    const QScopedValueRollback<bool> guard(m_selectionRebuilding, true);
    // Only our overlay and our last CAD highlight are cleared. Base mesh / geometry
    // actors are never modified and other owners' queued requests are untouched.
    removeProp(QString::fromLatin1(kUnifiedSelectionActor), false);
    if (m_selectionCadActive) {
        if (auto* cad = ServiceRegistry::instance().getService<PreProcessingService>())
            cad->clearEntityHighlight();
        m_selectionCadActive = false;
    }
    if (m_selectionOrder.isEmpty()) { render(); return; }

    const ViewportSelectionRequest request = m_selectionRequests.value(m_selectionOrder.last());
    // Determine the currently visible representation; do not force CAD/mesh visibility.
    bool visibleMesh = false;
    for (const QString& id : {QStringLiteral("mesh.imported.surface"),
                              QStringLiteral("mesh.localTrial.preview")}) {
        const auto it = m_registry.constFind(id);
        if (it != m_registry.cend() && it->prop && it->prop->GetVisibility()) {
            visibleMesh = true;
            break;
        }
    }
    bool visibleCad = false;
    for (auto it = m_registry.cbegin(); it != m_registry.cend(); ++it) {
        if (it->group == QStringLiteral("Geometry") && it->prop &&
            it->prop->GetVisibility() &&
            it.key() != QStringLiteral("preproc.entity.highlight") &&
            it.key() != QStringLiteral("preproc.entity.hover.highlight")) {
            visibleCad = true;
            break;
        }
    }

    // In mesh view the material selection is shown as a single smooth overlay.
    // Rendering a second orange wireframe over the existing mesh caused z-fighting
    // and the striped/disconnected patchwork visible in the original screenshot.
    if (visibleMesh) {
      if (request.entireMesh || !request.meshCellIds.isEmpty()) {
        auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>();
        auto grid = mesh ? mesh->getVtkUnstructuredGrid() : nullptr;
        if (grid && grid->GetNumberOfCells() > 0) {
            auto surface = vtkSmartPointer<vtkDataSetSurfaceFilter>::New();
            if (request.entireMesh) {
                surface->SetInputData(grid);
            } else {
                auto ids = vtkSmartPointer<vtkIdList>::New();
                ids->Allocate(request.meshCellIds.size());
                for (const qint64 cid : request.meshCellIds)
                    if (cid >= 0 && cid < grid->GetNumberOfCells()) ids->InsertNextId(static_cast<vtkIdType>(cid));
                if (!ids->GetNumberOfIds()) { render(); return; }
                auto extract = vtkSmartPointer<vtkExtractCells>::New();
                extract->SetInputData(grid);
                extract->SetCellList(ids);
                surface->SetInputConnection(extract->GetOutputPort());
            }
            surface->Update();
            if (surface->GetOutput()->GetNumberOfCells() > 0) {
                auto mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
                mapper->SetInputData(surface->GetOutput());
                mapper->ScalarVisibilityOff();
                mapper->SetResolveCoincidentTopologyToPolygonOffset();
                mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-1.0, -2.0);
                auto actor = vtkSmartPointer<vtkActor>::New();
                actor->SetMapper(mapper);
                actor->PickableOff();
                auto* property = actor->GetProperty();
                property->SetColor(1.0, .55, .05); // same selection hue as CAD
                property->SetOpacity(.24);
                property->EdgeVisibilityOff();  // NEVER overlay another wireframe
                property->LightingOff();
                addProp(QString::fromLatin1(kUnifiedSelectionActor), actor,
                        QStringLiteral("SelectionOverlay"), QStringLiteral("选中区域"), false, false);
                // addProp may apply a global display opacity; overlays retain their own style.
                property->SetOpacity(.24);
            }
        }
      }
    } else if (visibleCad && !request.cadEntityIds.isEmpty()) {
        if (auto* cad = ServiceRegistry::instance().getService<PreProcessingService>())
            m_selectionCadActive = cad->highlightEntities(request.cadDimension, request.cadEntityIds, false);
    }
    // If mesh is visible but this CAD entity has no valid mesh binding, do not
    // draw a misleading partial match or force geometry actors visible.
    render();
}

void VisualizationWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    layoutFloatingOverlays();
}
