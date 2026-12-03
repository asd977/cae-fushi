#pragma once

#include <ProjectLengthUnit.h>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QObject>
#include <QWidget>

// Converts legacy Designer CAD/area suffixes into the project coordinate
// declaration. No numeric value is scaled. Refresh on Show for reused pages.
namespace GeometryUnitUi {
inline void refresh(QWidget* root) {
    if (!root) return;
    const auto spins = root->findChildren<QDoubleSpinBox*>();
    for (QDoubleSpinBox* spin : spins) {
        int power = spin->property("cadLengthPower").toInt();
        if (power == 0) {
            const QString suffix = spin->suffix().trimmed();
            if (suffix == QStringLiteral("CAD") || suffix == QStringLiteral("mm")) power = 1;
            else if (suffix == QStringLiteral("CAD²") || suffix == QStringLiteral("mm²")) power = 2;
            if (power) spin->setProperty("cadLengthPower", power);
        }
        if (power)
            spin->setSuffix(QStringLiteral(" ") + (power == 2
                ? ProjectLengthUnit::squaredSymbol() : ProjectLengthUnit::symbol()));
    }
}
class ShowRefresher : public QObject {
public:
    explicit ShowRefresher(QWidget* owner) : QObject(owner), m_owner(owner) {}
protected:
    bool eventFilter(QObject* obj, QEvent* event) override {
        if (obj == m_owner && event->type() == QEvent::Show)
            refresh(m_owner);
        return QObject::eventFilter(obj,event);
    }
private:
    QWidget* m_owner;
};
inline void bind(QWidget* root) {
    if (!root || root->property("cadUnitBinderInstalled").toBool()) return;
    root->setProperty("cadUnitBinderInstalled", true);
    root->installEventFilter(new ShowRefresher(root));
    refresh(root);
}
} // namespace GeometryUnitUi
