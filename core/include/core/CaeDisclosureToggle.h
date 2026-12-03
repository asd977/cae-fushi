#pragma once

// Shared, palette-aware disclosure affordance for collapsible settings sections.
// Draw a thin chevron instead of Qt's platform-dependent filled arrow.
// This helper changes only the presentation of the QToolButton, not its
// checked state or the signal/slot that shows its associated content.

#include <QEvent>
#include <QIcon>
#include <QObject>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QPixmap>
#include <QSizePolicy>
#include <QToolButton>

namespace CaeUi {

inline QIcon disclosureChevron(const QPalette& palette, bool expanded)
{
    QPixmap pixmap(16, 16);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    QPen pen(palette.color(QPalette::WindowText), 1.65,
             Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(pen);
    if (expanded) {
        painter.drawLine(QPointF(4.0, 6.0), QPointF(8.0, 10.0));
        painter.drawLine(QPointF(8.0, 10.0), QPointF(12.0, 6.0));
    } else {
        painter.drawLine(QPointF(6.0, 4.0), QPointF(10.0, 8.0));
        painter.drawLine(QPointF(10.0, 8.0), QPointF(6.0, 12.0));
    }
    return QIcon(pixmap);
}

inline void updateDisclosureToggle(QToolButton* button, bool expanded)
{
    if (!button) return;
    button->setArrowType(Qt::NoArrow);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setIconSize(QSize(14, 14));
    button->setIcon(disclosureChevron(button->palette(), expanded));
    button->setAutoRaise(true);
    button->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

// Refresh the icon when the application switches between light and dark
// palettes. No separate style sheet or global QToolButton override is needed.
class DisclosurePaletteFilter final : public QObject
{
public:
    explicit DisclosurePaletteFilter(QToolButton* button)
        : QObject(button), m_button(button) {}

protected:
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (object == m_button &&
            (event->type() == QEvent::PaletteChange ||
             event->type() == QEvent::StyleChange)) {
            m_button->setIcon(disclosureChevron(m_button->palette(),
                                               m_button->isChecked()));
        }
        return QObject::eventFilter(object, event);
    }

private:
    QToolButton* m_button;
};

inline void setupDisclosureToggle(QToolButton* button)
{
    if (!button) return;
    updateDisclosureToggle(button, button->isChecked());
    button->installEventFilter(new DisclosurePaletteFilter(button));
    QObject::connect(button, &QToolButton::toggled, button,
                     [button](bool expanded) {
                         updateDisclosureToggle(button, expanded);
                     });
}

} // namespace CaeUi
