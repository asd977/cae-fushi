#include "SettingWidget.h"

#include "ui_SettingWidget.h"

#include <QSizePolicy>
#include <QPalette>
#include <QtGlobal>

namespace {
// A plain QStackedWidget asks for the *largest* minimum width of every page,
// including hidden Mesh/Geometry editors. Once a wide page is added, the dock
// can no longer be dragged back to its normal width. Keep the user's dock
// size independent from the size hints of inactive editors.
class CurrentSettingPageStack final : public QStackedWidget
{
public:
    explicit CurrentSettingPageStack(QWidget* parent = nullptr)
        : QStackedWidget(parent) {}

    QSize minimumSizeHint() const override
    {
        const QWidget* page = currentWidget();
        if (!page)
            return QSize(0, 0);

        // Unlike QStackedWidget's default implementation, the requirements of
        // hidden editors do not participate. The active page's own layout and
        // control size hints determine the usable width (font/DPI dependent).
        const QSize pageMinimum = page->minimumSizeHint().expandedTo(page->minimumSize());
        return QSize(qMax(0, pageMinimum.width()), 0);
    }

    QSize sizeHint() const override
    {
        const QWidget* page = currentWidget();
        if (!page)
            return QSize(0, 0);
        return page->sizeHint().expandedTo(minimumSizeHint());
    }
};
} // namespace

SettingWidget::SettingWidget(QWidget* parent) : QWidget(parent), ui(new Ui::SettingWidget)
{
    ui->setupUi(this);
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(0);
    m_stackedWidget = new CurrentSettingPageStack(this);
    // ADS already provides the Settings dock's scroll area. Let its
    // viewport shrink, but keep the current page's real layout minimum so
    // inputs are scrolled instead of crushed. No fixed pixel floor or new
    // per-page scroll widgets are necessary.
    m_stackedWidget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    m_layout->addWidget(m_stackedWidget, 1);
    connect(m_stackedWidget, &QStackedWidget::currentChanged, this, [this](int) {
        const QWidget* page = m_stackedWidget->currentWidget();
        const bool postCanvas = page && page->property("postSettingsBaseCanvas").toBool();
        // The palette is owned by StyleManager. Only the post pages use the
        // input-canvas Base role; all other editors retain their old background.
        setBackgroundRole(postCanvas ? QPalette::Base : QPalette::Window);
        setAutoFillBackground(postCanvas);
        m_stackedWidget->setBackgroundRole(postCanvas ? QPalette::Base : QPalette::Window);
        m_stackedWidget->setAutoFillBackground(postCanvas);
        m_stackedWidget->updateGeometry();
        m_layout->invalidate();
        updateGeometry();
        // Do not call adjustSize(): dock width belongs to the user and must
        // not jump whenever a different settings page is selected.
    });
}

SettingWidget::~SettingWidget()
{
    delete ui;
}
