#pragma once

#include <QVTKOpenGLNativeWidget.h>
#include <services/VisualWidgetService.h>
#include <services/ViewportSelectionService.h>

#include <QHash>
#include <QPointer>
#include <QString>
#include <QVBoxLayout>
#include <QWidget>

// VTK
#include <vtkSmartPointer.h>

class vtkGenericOpenGLRenderWindow;
class vtkRenderer;
class vtkLookupTable;
class vtkScalarBarActor;
class vtkAxesActor;
class vtkOrientationMarkerWidget;
class vtkCubeAxesActor;
class vtkProp;
class vtkMapper;
class vtkTransform;
class vtkPolyData;
class vtkCallbackCommand;
class QFrame;
class QToolButton;
class QSlider;
class QResizeEvent;
class QMenu;
class QLabel;
class QStackedWidget;
class CurvePlotWidget;

class VisualizationWidget : public QWidget, public VisualWidgetService, public ViewportSelectionService
{
    Q_OBJECT
  public:
    explicit VisualizationWidget(QWidget* parent = nullptr);
    ~VisualizationWidget() override;

    // ---- VisualWidgetService ----
    void render() override;
    void resetCamera(bool renderNow = true) override;

    vtkRenderer* renderer() const override;
    vtkRenderWindow* renderWindow() const override;
    vtkRenderWindowInteractor* interactor() const override;

    bool addProp(const QString& id, vtkSmartPointer<vtkProp> prop, const QString& group = QString(),
                 const QString& name = QString(), bool resetCam = false,
                 bool renderNow = true) override;

    bool removeProp(const QString& id, bool renderNow = true) override;
    void clearAll(bool renderNow = true) override;

    vtkProp* getProp(const QString& id) const override;
    QList<QString> allIds() const override;

    bool setVisible(const QString& id, bool on, bool renderNow = true) override;
    void setGroupVisible(const QString& group, bool on, bool renderNow = true) override;

    bool setOpacity(const QString& id, double alpha, bool renderNow = true) override;
    bool setTransform(const QString& id, vtkTransform* tr, bool renderNow = true) override;

    void setLookupTable(vtkLookupTable* lut, bool applyToAllActors = false,
                        bool renderNow = true) override;

    vtkLookupTable* lookupTable() const override;
    vtkScalarBarActor* scalarBarActor() const override;

    void showScalarBar(bool on, bool renderNow = true) override;
    bool isScalarBarVisible() const override;
    void setScalarBarTitle(const QString& title, bool renderNow = true) override;
    void setScalarBarNumberOfLabels(int n, bool renderNow = true) override;

    bool applyLookupTableToActor(const QString& id, const QString& scalarArrayName, double rangeMin,
                                 double rangeMax, bool useRange, bool renderNow = true) override;

    bool updateActorPolyData(const QString& id, vtkPolyData* poly, bool renderNow = true) override;
    bool showCurveFromTraceFile(const QString& traceFilePath, const QString& xField,
                                const QStringList& yFields,
                                QString* errMsg = nullptr) override;
    void showVisualizationView() override;
    void setViewToolbarVisible(bool visible) override;
    void setSketchModeEnabled(bool enabled, const QString& title = QString()) override;
    void setSketchStatusText(const QString& text) override;

    // ViewportSelectionService: one coordinator for CAD/mesh selection overlays.
    void showSelection(const QString& owner, const ViewportSelectionRequest& request) override;
    void clearSelection(const QString& owner) override;

    void showOrientationMarker(bool on);

  protected:
    void resizeEvent(QResizeEvent* event) override;

  private:
    void refreshSelectionHighlight();
    void initVtk();
    void initViewToolbar();
    void applyUiTheme(const QString& themeName);
    void layoutFloatingOverlays();
    void setCameraToAxis(double x, double y, double z);
    void rotateCamera(double azimuthDeg, double elevationDeg);
    void zoomCamera(double factor);
    void updateProjectionButtonIcon();
    void updateScaleButtonIcon();
    void updateCameraClippingRange();
    void installCameraInteractionObserver();
    void applyGlobalOpacity(double alpha, bool renderNow = true);

    static vtkMapper* actorMapper(vtkProp* prop);

  private:
    struct Item
    {
        QString id;
        QString name;
        QString group;
        vtkSmartPointer<vtkProp> prop;
        bool visible = true;
    };

  private:
    QStackedWidget* m_stack = nullptr;
    QVTKOpenGLNativeWidget* m_vtkWidget = nullptr;
    CurvePlotWidget* m_curvePlotWidget = nullptr;

    vtkSmartPointer<vtkGenericOpenGLRenderWindow> m_renderWindow;
    vtkSmartPointer<vtkRenderer> m_renderer;

    vtkSmartPointer<vtkLookupTable> m_lut;
    vtkSmartPointer<vtkScalarBarActor> m_scalarBar;

    vtkSmartPointer<vtkAxesActor> m_axes;
    vtkSmartPointer<vtkOrientationMarkerWidget> m_omw;

    QHash<QString, Item> m_registry;
    QHash<QString, ViewportSelectionRequest> m_selectionRequests;
    QStringList m_selectionOrder;
    bool m_selectionCadActive = false;
    bool m_selectionRebuilding = false;


    QPointer<QFrame> m_toolbar;
    QPointer<QSlider> m_globalOpacitySlider;
    QPointer<QToolButton> m_projectionButton;
    QPointer<QToolButton> m_scaleButton;
    QPointer<QToolButton> m_opacityButton;
    QPointer<QMenu> m_opacityMenu;
    QPointer<QLabel> m_opacityPercentLabel;
    bool m_isParallelProjection = false;
    vtkSmartPointer<vtkCubeAxesActor> m_cubeAxesActor;
    vtkSmartPointer<vtkCallbackCommand> m_cameraInteractionCallback;
    unsigned long m_cameraInteractionTag = 0;
    unsigned long m_cameraEndInteractionTag = 0;
    bool m_depthPeelingSuspended = false;
    bool m_isScaleVisible = false;
    bool m_isSketchMode = false;
    bool m_savedToolbarVisible = true;
    bool m_savedScalarBarVisible = false;
    bool m_savedScaleVisible = false;
    bool m_savedOrientationMarkerVisible = true;
};
