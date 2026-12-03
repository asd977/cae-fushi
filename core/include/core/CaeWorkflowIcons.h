#pragma once

#include <QHash>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPolygonF>
#include <cmath>
#include <QString>

// Self-contained workflow symbols in the same slate-blue outline style as the
// existing resources/menu/minimal icons. They do not need a res.qrc change.
namespace CaeWorkflowIcons {
inline QIcon icon(const QString& name)
{
    static QHash<QString, QIcon> cache;
    const auto hit = cache.constFind(name);
    if (hit != cache.constEnd()) return hit.value();
    QPixmap pm(64, 64);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(2.0, 2.0);
    const QColor ink("#2F3B52"), accent("#356793"), green("#39845D"), muted("#7F91A3");
    p.setPen(QPen(ink, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    auto line = [&](qreal x, qreal y, qreal xx, qreal yy) {
        p.drawLine(QPointF(x, y), QPointF(xx, yy));
    };
    auto circle = [&](qreal x, qreal y, qreal r) {
        p.drawEllipse(QPointF(x, y), r, r);
    };
    auto plot = [&] {
        line(5, 5, 5, 27); line(5, 27, 28, 27);
    };
    if (name == "opt-root" || name == "opt-objectives") {
        p.setPen(QPen(accent, 2.0));
        circle(15, 16, 11); circle(15, 16, 6); circle(15, 16, 1.5);
        line(15, 16, 27, 5); line(27, 5, 27, 10); line(27, 5, 22, 5);
        if (name == "opt-objectives") {
            p.setBrush(QColor("#FFFFFF")); p.drawRoundedRect(QRectF(19, 19, 11, 10), 1.5, 1.5);
            p.setPen(QPen(green, 1.6)); line(21, 24, 23, 26); line(23, 26, 27, 22);
        }
    } else if (name == "opt-plan") {
        p.drawRoundedRect(QRectF(8, 4, 17, 24), 2, 2);
        p.setPen(QPen(accent, 1.8));
        line(12, 12, 21, 12); line(12, 17, 21, 17); line(12, 22, 18, 22);
        p.drawPolyline(QPolygonF() << QPointF(19, 4) << QPointF(19, 9) << QPointF(25, 9));
    } else if (name == "opt-variables") {
        for (int i = 0; i < 3; ++i) {
            const int y = 8 + 8 * i;
            line(4, y, 28, y);
            p.setBrush(QColor("#F6FAFD"));
            p.setPen(QPen(accent, 1.8)); circle(i == 1 ? 21 : (i == 0 ? 12 : 17), y, 3);
            p.setPen(QPen(ink, 1.7)); p.setBrush(Qt::NoBrush);
        }
    } else if (name == "opt-algorithm") {
        p.setPen(QPen(accent, 1.8));
        circle(16, 16, 7);
        for (int n = 0; n < 8; ++n) {
            const qreal a = n * 3.141592653589793 / 4.;
            line(16+10*std::cos(a),16+10*std::sin(a),16+13*std::cos(a),16+13*std::sin(a));
        }
        p.setPen(QPen(ink, 1.7)); circle(16,16,2.5);
    } else if (name == "opt-task") {
        p.drawRoundedRect(QRectF(6, 6, 17, 23), 2, 2);
        p.drawRoundedRect(QRectF(11, 3, 8, 6), 1, 1);
        line(10, 14, 18, 14); line(10, 19, 16, 19);
        p.setPen(QPen(green, 1.7));
        p.setBrush(QColor("#E8F5EC")); circle(23, 23, 6);
        p.setBrush(green); p.drawPolygon(QPolygonF() << QPointF(21, 19) << QPointF(21, 27) << QPointF(27, 23));
    } else if (name == "opt-results") {
        plot(); p.setPen(Qt::NoPen); p.setBrush(QColor("#668CAC"));
        p.drawRoundedRect(QRectF(9, 18, 4, 8), 1, 1);
        p.setBrush(accent); p.drawRoundedRect(QRectF(16, 12, 4, 14), 1, 1);
        p.setBrush(ink); p.drawRoundedRect(QRectF(23, 6, 4, 20), 1, 1);
    } else if (name == "opt-post") {
        p.drawRoundedRect(QRectF(3, 6, 15, 15), 2, 2);
        line(6, 17, 9, 12); line(9, 12, 12, 15); line(12, 15, 16, 9);
        p.setPen(QPen(accent, 1.8)); line(15, 25, 29, 25);
        line(24, 20, 29, 25); line(24, 30, 29, 25);
    } else if (name == "opt-start") {
        p.setPen(QPen(accent, 1.8)); circle(14, 15, 10); circle(14, 15, 5);
        p.setPen(QPen(green, 1.8)); line(14, 15, 25, 5);
        p.setPen(Qt::NoPen); p.setBrush(green);
        p.drawPolygon(QPolygonF() << QPointF(21, 20) << QPointF(21, 30) << QPointF(29, 25));
    } else if (name == "opt-stop") {
        p.setPen(QPen(accent, 1.8)); circle(15, 16, 11); circle(15, 16, 5);
        p.setBrush(QColor("#B56665")); p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(19, 19, 11, 11), 1.5, 1.5);
    } else if (name == "opt-resume") {
        p.drawArc(QRectF(5, 5, 22, 22), 50*16, 285*16);
        p.setPen(QPen(accent, 1.8)); line(25, 5, 27, 13); line(27, 13, 20, 10);
        p.setBrush(green); p.setPen(Qt::NoPen);
        p.drawPolygon(QPolygonF() << QPointF(13, 11) << QPointF(13, 22) << QPointF(22, 16));
    } else if (name == "opt-compare") {
        p.drawRoundedRect(QRectF(3, 5, 12, 20), 2, 2);
        p.drawRoundedRect(QRectF(17, 5, 12, 20), 2, 2);
        p.setPen(QPen(accent, 1.8)); line(6, 20, 9, 15); line(9, 15, 12, 17);
        line(20, 19, 23, 9); line(23, 9, 26, 13);
    } else if (name == "opt-chart") {
        plot(); p.setPen(QPen(accent, 2));
        QPainterPath path; path.moveTo(7, 8); path.lineTo(13, 15); path.lineTo(20, 19); path.lineTo(27, 21);
        p.drawPath(path); for (const auto& pt : {QPointF(7, 8),QPointF(13,15),QPointF(20,19),QPointF(27,21)})
            p.drawEllipse(pt, 1.3, 1.3);
    } else if (name == "analysis-case") {
        p.drawRoundedRect(QRectF(5, 6, 22, 22), 2, 2);
        line(10, 12, 22, 12); line(10, 18, 22, 18);
        p.setPen(QPen(accent, 2)); line(10, 23, 16, 23);
    } else if (name == "analysis-physics") {
        p.setPen(QPen(accent, 1.6));
        p.save(); p.translate(16, 16);
        for (int angle : {0, 60, 120}) {
            p.save(); p.rotate(angle); p.drawEllipse(QRectF(-13, -5, 26, 10)); p.restore();
        }
        p.setBrush(accent); circle(0, 0, 2); p.restore();
    } else if (name == "analysis-numerics") {
        p.setPen(QPen(accent, 1.7));
        for (int x : {6,16,26}) line(x, 6, x, 26);
        for (int y : {6,16,26}) line(6, y, 26, y);
        p.setBrush(QColor("#EDF5FA"));
        for (int x : {6,16,26}) for (int y : {6,16,26}) circle(x,y,1.6);
    } else if (name == "analysis-run") {
        p.setPen(QPen(accent, 2)); circle(16, 16, 12);
        p.setBrush(green); p.setPen(Qt::NoPen);
        p.drawPolygon(QPolygonF() << QPointF(13, 9) << QPointF(13, 23) << QPointF(23, 16));
    } else if (name == "analysis-stop") {
        p.setPen(QPen(ink, 1.7)); circle(16, 16, 12);
        p.setBrush(QColor("#B56665")); p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(10, 10, 12, 12), 2, 2);
    } else if (name == "post-streamline") {
        p.setPen(QPen(accent, 1.8));
        for (int i = 0; i < 3; ++i) {
            const int y = 8 + 8*i;
            QPainterPath s; s.moveTo(3, y); s.cubicTo(11, y - 7, 18, y + 7, 27, y);
            p.drawPath(s); line(23, y-3, 27, y); line(23, y+3, 27, y);
        }
    } else {
        p.setPen(QPen(muted, 2)); p.drawRoundedRect(QRectF(5, 5, 22, 22), 2, 2);
    }
    p.end();
    const QIcon result(pm);
    cache.insert(name, result);
    return result;
}
} // namespace CaeWorkflowIcons
