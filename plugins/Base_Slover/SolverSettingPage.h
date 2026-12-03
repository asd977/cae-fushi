#pragma once

#include <BasePage.h>
#include "MfemCorrosionSolver.h"

#include <QJsonObject>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QSpinBox;
class QTableWidget;
class QToolButton;
class QChart;
class QChartView;
class QLineSeries;
class QValueAxis;

namespace Corrosion
{

class SolverSettingPage : public BasePage
{
    Q_OBJECT
public:
    explicit SolverSettingPage(QWidget* parent = nullptr);
    ~SolverSettingPage() override = default;

    void beforeLoad() override;
    void beforeUnload() override;
    QJsonObject saveJson() override;
    void loadJson(const QJsonObject& json) override;

    MfemSolveConfig buildSolveConfig() const;
    QString caseName() const;

    void setRunningState(bool running);
    void setInlineCheckStatus(const QString& text, const QString& kind = QString());
    void updateProgress(int step, int totalSteps, double relResidual);
    void clearConvergencePlot();
    void displaySolveResult(const MfemSolveResult& result);

signals:
    void checkSetupRequested();
    void runSolveRequested();
    void stopSolveRequested();
    void viewContourRequested();
    void viewVectorRequested();
    void settingsChanged();

private:
    void setupUi();
    void updateModeVisibility();
    void appendResidualPoint(int iterIndex, double relResidual);

    QLineEdit* m_caseNameEdit = nullptr;
    QRadioButton* m_modePrimaryRadio = nullptr;
    QRadioButton* m_modeSecondaryRadio = nullptr;
    QRadioButton* m_modeSeriesRadio = nullptr;
    QComboBox* m_feOrderCombo = nullptr;
    QSpinBox* m_refineSpin = nullptr;

    QToolButton* m_advToggleBtn = nullptr;
    QWidget* m_advContainer = nullptr;
    QLineEdit* m_linRelTolEdit = nullptr;
    QSpinBox* m_linMaxIterSpin = nullptr;

    QWidget* m_nonlinearGroup = nullptr;
    QLineEdit* m_newtonRelTolEdit = nullptr;
    QSpinBox* m_newtonMaxIterSpin = nullptr;
    QDoubleSpinBox* m_newtonDampingSpin = nullptr;
    QCheckBox* m_lineSearchCheck = nullptr;
    QCheckBox* m_warmStartCheck = nullptr;

    QWidget* m_seriesGroup = nullptr;
    QDoubleSpinBox* m_seriesDurationSpin = nullptr;
    QSpinBox* m_seriesStepsSpin = nullptr;

    QPushButton* m_checkBtn = nullptr;
    QPushButton* m_runBtn = nullptr;
    QPushButton* m_stopBtn = nullptr;
    QPushButton* m_viewContourBtn = nullptr;
    QPushButton* m_viewVectorBtn = nullptr;

    QLabel* m_statusLabel = nullptr;
    QProgressBar* m_progressBar = nullptr;
    QLabel* m_kpiLabel = nullptr;

    QChartView* m_chartView = nullptr;
    QChart* m_chart = nullptr;
    QLineSeries* m_resSeries = nullptr;
    QValueAxis* m_axisX = nullptr;
    QValueAxis* m_axisY = nullptr;

    QTableWidget* m_electrodeTable = nullptr;

    double m_minLogRes = -8.0;
    double m_maxLogRes = 0.0;
    int m_pointCounter = 0;
};

} // namespace Corrosion
