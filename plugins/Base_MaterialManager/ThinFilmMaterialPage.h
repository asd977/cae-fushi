#pragma once

#include <BasePage.h>
#include <corrosion/CorrosionTypes.h>
#include <QMap>
#include <QPair>

class QChart;
class QChartView;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QTableWidget;

namespace Corrosion
{
class DomainAssignmentGroup;

class ThinFilmMaterialPage : public BasePage
{
    Q_OBJECT
public:
    explicit ThinFilmMaterialPage(const ThinFilmMaterialData& initial, QWidget* parent = nullptr);

    void beforeLoad() override;
    void beforeUnload() override;

    void setThinFilmData(const ThinFilmMaterialData& data);
    ThinFilmMaterialData thinFilmData() const { return m_data; }
    void refreshDomainAssignments(const QMap<int, QPair<QString, QString>>& ownership);

signals:
    void thinFilmChanged(const Corrosion::ThinFilmMaterialData& updated);
    void domainAssignmentChanged(const QString& materialId, const QVector<int>& domainIds);

private slots:
    void onLoadSample365Clicked();
    void onImportSeriesClicked();
    void onAnalyzeClicked();

private:
    void refreshDisplay();

    ThinFilmMaterialData m_data;
    bool m_updatingUi = false;
    DomainAssignmentGroup* m_domainGroup = nullptr;
    QVector<QPair<double, double>> m_tempSeries;
    QVector<QPair<double, double>> m_rhSeries;
    QVector<QPair<double, double>> m_phSeries;
    QVector<QPair<double, double>> m_pressSeries;
    QVector<QPair<double, double>> m_saltSeries;

    QLineEdit* m_nameEdit = nullptr;
    QLineEdit* m_regionEdit = nullptr;
    QDoubleSpinBox* m_naclSpin = nullptr;
    QLabel* m_summaryLabel = nullptr;
    QTableWidget* m_table = nullptr;
    QChart* m_chart = nullptr;
    QChartView* m_chartView = nullptr;
};

} // namespace Corrosion
