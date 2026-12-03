#pragma once
#include "MeshQualityAll.h"
#include <QWidget>
#include <QPainter>
#include <QMouseEvent>
#include <functional>
#include <cmath>

// Each metric has its own population (cells/faces/nodes). Plot counts, never
// mix these populations into a fabricated overall pass percentage.
class MeshQualityChart final:public QWidget {
public:
    explicit MeshQualityChart(MetricResults results,QWidget* parent=nullptr):QWidget(parent),m_results(std::move(results)){
        setMinimumSize(680,70+int(m_results.size())*30);setMouseTracking(true);
    }
    std::function<void(int)> selectMetric;
protected:
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.fillRect(rect(),Qt::white);p.setRenderHint(QPainter::Antialiasing);
        int passed=0;double maximum=1;for(const auto& metric:m_results){passed+=metric.isPassed;maximum=std::max(maximum,std::log1p(double(metric.failedCount)));}
        p.setPen(QColor("#222222"));p.drawText(12,23,QStringLiteral("检查项 %1：合格 %2，不合格 %3").arg(m_results.size()).arg(passed).arg(int(m_results.size())-passed));
        p.drawText(12,47,QStringLiteral("不合格项数（对数刻度）。点击条目在检查表中选中；各指标对象类型见检查说明。"));
        const int left=245,available=std::max(80,width()-left-95);
        for(int row=0;row<int(m_results.size());++row){const auto& metric=m_results[row];const int y=60+30*row;
            if(row%2==0)p.fillRect(0,y,width(),30,QColor("#F3F6F9"));p.setPen(QColor("#222222"));
            const QString name=QStringLiteral("%1  %2").arg(row + 1).arg(QString::fromStdString(metric.name));
            p.drawText(QRect(10,y,225,30),Qt::AlignVCenter,p.fontMetrics().elidedText(name,Qt::ElideRight,225));
            const int length=metric.failedCount?std::max(2,int(available*std::log1p(double(metric.failedCount))/maximum)):4;
            p.fillRect(left,y+8,length,14,metric.isPassed?QColor("#42A675"):QColor("#D65C5C"));
            p.drawText(QRect(left+available+8,y,80,30),Qt::AlignVCenter,QString::number(qulonglong(metric.failedCount)));
        }
    }
    void mousePressEvent(QMouseEvent* event)override{const int row=(int(event->position().y())-60)/30;if(event->position().y()>=60&&row>=0&&row<int(m_results.size())&&selectMetric)selectMetric(row);}
private:MetricResults m_results;
};
