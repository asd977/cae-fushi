#pragma once

#include <BasePage.h>
#include <vtkSmartPointer.h>

#include <QTimer>
#include <QCache>
#include <QHash>
#include <QMap>
#include <QMutex>
#include <atomic>
#include <memory>
#include <QVector>
#include <QWidget>

class VisualWidgetService;
class vtkUnstructuredGrid;
class vtkPolyData;
class vtkPolyDataMapper;
class vtkActor;

namespace Ui
{
class AnimationAviWidget;
}

class AnimationAviWidget : public BasePage
{
    Q_OBJECT
  public:
    explicit AnimationAviWidget(VisualWidgetService* postProcessingWidget,
                                QWidget* parent = nullptr);
    ~AnimationAviWidget();

    void beforeLoad();
    void beforeUnload();
    QJsonObject saveJson() override;
    void loadJson(const QJsonObject& object) override;

  private slots:
    // 播放控制
    void on_playPauseButton_clicked();
    void on_prevButton_clicked();
    void on_nextButton_clicked();
    void on_frameSlider_valueChanged(int value);
    void on_fpsSpin_valueChanged(double v);
    void on_loopCheckBox_toggled(bool);

    // 显示
    void on_scalarComboBox_currentIndexChanged(int);
    void on_fixRangeCheckBox_toggled(bool);

    // 导出
    void on_saveAviButton_clicked();

    void on_loadPushButton_clicked();

  private:
    struct FrameItem
    {
        double time = 0;
        int group = 0;
        int order = 0;
        QString filePath;
        QString label;
    };

    // 目录扫描 & 读帧
    void scanFrames();
    bool loadFrame(int index); // 载入“原始帧”（不含插帧）
    vtkSmartPointer<vtkUnstructuredGrid> loadGridFromFile(const QString& file);
    void fillScalarComboFromCurrentGrid();
    bool computeGlobalRange(const QString& scalar, double outRange[2]);
    void pollBackgroundLoad();
    QString resultSignature() const;
    struct RangeResult {
        QMap<QString, QPair<double, double>> ranges;
        QVector<QPair<QString, vtkSmartPointer<vtkUnstructuredGrid>>> grids;
        QVector<QPair<QString, vtkSmartPointer<vtkPolyData>>> surfaces;
    };

    // 渲染 & LUT
    void buildPipelineIfNeeded();
    vtkSmartPointer<vtkPolyData> surfaceForGrid(const QString& key, vtkUnstructuredGrid* grid);
    void applyScalarAndLUT(const QString& scalar, const double range[2],
                           vtkUnstructuredGrid* displaySource = nullptr,
                           vtkPolyData* surfaceOverride = nullptr);
    void updateFrameLabel();
    void renderNow();

    // 播放计时
    void startTimer();
    void stopTimer();
    void onTick(); // 计时器回调

    // 插帧（表面数据线性插值）
    bool canInterpolateBetween(int i, int j) const;
    vtkSmartPointer<vtkPolyData>
    interpolateSurfaces(vtkPolyData* s0, vtkPolyData* s1, const QString& scalar, double alpha) const;

    // AVI 导出
    bool exportAVI(const QString& fileName, double fps);

  private:
    Ui::AnimationAviWidget* ui{};
    VisualWidgetService* m_visualService{};

    // 数据
    QString m_dataPath;
    QVector<FrameItem> m_frames;
    int m_currentIndex{0}; // 当前原始帧索引
    int m_subStep{0};      // 当前插帧子步 (0..interpCount)

    // 渲染
    vtkSmartPointer<vtkUnstructuredGrid> m_grid;
    vtkSmartPointer<vtkPolyDataMapper> m_mapper;
    vtkSmartPointer<vtkActor> m_actor;
    QHash<QString, vtkSmartPointer<vtkPolyData>> m_surfaceCache;
    QString m_surfaceFilterSignature;

    // LUT（固定范围）
    double m_fixedRange[2]{0.0, 1.0};
    bool m_hasFixedRange{false};

    // 播放
    QTimer m_timer;
    bool m_isPlaying{false};
    QJsonObject m_savedState;
    QTimer m_loadPoll;
    struct BackgroundState {
        QMutex mutex;
        vtkSmartPointer<vtkUnstructuredGrid> first;
        RangeResult result;
        bool firstReady = false;
        bool rangeReady = false;
        bool error = false;
    };
    std::shared_ptr<BackgroundState> m_background;
    std::shared_ptr<std::atomic_bool> m_cancelLoad;
    QCache<QString, vtkSmartPointer<vtkUnstructuredGrid>> m_frameCache{512 * 1024};
    QMap<QString, QPair<double, double>> m_globalRanges;
    QString m_resultSignature;
    int m_pendingIndex = 0;
    bool m_active = false;
    bool m_loadingFrames = false;
};
