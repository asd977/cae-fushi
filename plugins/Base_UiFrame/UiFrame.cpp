#include "UiFrame.h"

#include <EventManager.h>
#include <PublicConstants.h>
#include <ServiceRegistry.h>
#include <StyleManager.h>
#include <UserUiSettings.h>
#include <BasePage.h>
#include <CaeWorkflowIcons.h>
#include <PublicVariables.h>
#include <services/VisualWidgetService.h>

#include <DockAreaWidget.h>
#include <DockAreaTitleBar.h>
#include <DockAreaTabBar.h>
#include <DockWidgetTab.h>
#include <QAbstractButton>
#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QKeySequence>
#include <QMenu>
#include <QActionGroup>
#include <ProjectHistory.h>
#include <QPainter>
#include <QPen>
#include <QStyle>
#include <QPointer>
#include <QSettings>
#include <QSignalBlocker>
#include <QToolButton>
#include <QTranslator>
#include <QTabBar>
#include <QGuiApplication>
#include <QSize>
#include <QSizePolicy>
#include <QSlider>
#include <QVBoxLayout>
#include <QXmlStreamReader>

// SARibbon
#include "SARibbonApplicationButton.h"
#include "SARibbonBar.h"
#include "SARibbonButtonGroupWidget.h"
#include "SARibbonCategory.h"
#include "SARibbonCheckBox.h"
#include "SARibbonMenu.h"
#include "SARibbonPannel.h"
#include "SARibbonQuickAccessBar.h"
#include "SARibbonElementFactory.h"
#include "SARibbonTabBar.h"
#include "SARibbonStackedWidget.h"

namespace
{
	struct ThemeColors
	{
		QString id;
		QString text;
		QString secondaryText;
		QString accent;
		QString window;
		QString manager;
		QString surface;
		QString surfaceAlt;
		QString panel;
		QString border;
		QString borderStrong;
		QString hover;
		QString pressed;
		QString selection;
		QString splitter;
		QString splitterHover;
		QString file;
		QString fileHover;
		QString filePressed;
		QString iconTint;
	};

	ThemeColors currentThemeColors()
	{
		const QString theme = StyleManager::currentThemeName();
		if (theme == QStringLiteral("dark"))
		{
			return { theme,
				QStringLiteral("#e7edf2"), QStringLiteral("#aeb8c1"),
				QStringLiteral("#6aa6d1"), QStringLiteral("#1d2329"),
				QStringLiteral("#181d22"), QStringLiteral("#242b32"),
				QStringLiteral("#293139"), QStringLiteral("#293139"),
				QStringLiteral("#3d4852"), QStringLiteral("#596672"),
				QStringLiteral("#313b45"), QStringLiteral("#3a4856"),
				QStringLiteral("#34506a"), QStringLiteral("#4f5c66"),
				QStringLiteral("#6f8fa4"), QStringLiteral("#2f78b7"),
				QStringLiteral("#3b89c6"), QStringLiteral("#27689f"),
				QStringLiteral("#dce5ec") };
		}
		if (theme == QStringLiteral("blue"))
		{
			return { theme,
				QStringLiteral("#1a3a52"), QStringLiteral("#60798b"),
				QStringLiteral("#2878b0"), QStringLiteral("#cfe1ed"),
				QStringLiteral("#c9dce9"), QStringLiteral("#f3f8fb"),
				QStringLiteral("#e2eef6"), QStringLiteral("#edf5fa"),
				QStringLiteral("#a8c0d0"), QStringLiteral("#7f9fb8"),
				QStringLiteral("#d9eaf5"), QStringLiteral("#c9e1f0"),
				QStringLiteral("#c8e2f2"), QStringLiteral("#a4bbc9"),
				QStringLiteral("#789cb5"), QStringLiteral("#2878b0"),
				QStringLiteral("#3283bd"), QStringLiteral("#1f6598"), QString() };
		}
		return { QStringLiteral("light"),
			QStringLiteral("#000000"), QStringLiteral("#68727c"),
			QStringLiteral("#2c5368"), QStringLiteral("#f0f2f4"),
			QStringLiteral("#edf0f2"), QStringLiteral("#ffffff"),
			QStringLiteral("#f6f7f8"), QStringLiteral("#fbfcfc"),
			QStringLiteral("#d7dcdf"), QStringLiteral("#bac5cc"),
			QStringLiteral("#eef2f4"), QStringLiteral("#e0e8ec"),
			QStringLiteral("#e6ecef"), QStringLiteral("#bfccd4"),
			QStringLiteral("#8faabb"), QStringLiteral("#2f6f9f"),
			QStringLiteral("#3b7eae"), QStringLiteral("#285f89"), QString() };
	}

	QString dockFocusBorder(const ThemeColors& colors)
	{
		if (colors.id == QStringLiteral("dark"))
			return QStringLiteral("#4b5e6b");
		if (colors.id == QStringLiteral("blue"))
			return QStringLiteral("#6f98b4");
		return QStringLiteral("#98aab3");
	}

	class AdsZhTranslator final : public QTranslator
	{
	public:
		explicit AdsZhTranslator(QObject* parent = nullptr) : QTranslator(parent) {}

		QString translate(const char* context,
		                  const char* sourceText,
		                  const char* disambiguation = nullptr,
		                  int n = -1) const override
		{
			Q_UNUSED(disambiguation);
			Q_UNUSED(n);
			if (!context || !sourceText || !QLatin1String(context).startsWith(QLatin1String("ads::")))
				return QString();

			static const QHash<QString, QString> kDict = {
				{QStringLiteral("Detach"), QStringLiteral("浮动显示")},
				{QStringLiteral("Detach Group"), QStringLiteral("浮动分组")},
				{QStringLiteral("Close"), QStringLiteral("关闭")},
				{QStringLiteral("Close Group"), QStringLiteral("关闭分组")},
				{QStringLiteral("Close Others"), QStringLiteral("关闭其他标签")},
				{QStringLiteral("Close Other Tabs"), QStringLiteral("关闭其他标签")},
				{QStringLiteral("Close Active Tab"), QStringLiteral("关闭当前标签")},
				{QStringLiteral("Auto Hide"), QStringLiteral("自动隐藏")},
				{QStringLiteral("Pin"), QStringLiteral("自动隐藏")},
				{QStringLiteral("Pin Group"), QStringLiteral("分组自动隐藏")},
				{QStringLiteral("Pin To..."), QStringLiteral("停靠到…")},
				{QStringLiteral("Pin Group To..."), QStringLiteral("分组停靠到…")},
				{QStringLiteral("Unpin (Dock)"), QStringLiteral("取消自动隐藏")},
				{QStringLiteral("Dock"), QStringLiteral("停靠")},
				{QStringLiteral("Top"), QStringLiteral("顶部")},
				{QStringLiteral("Left"), QStringLiteral("左侧")},
				{QStringLiteral("Right"), QStringLiteral("右侧")},
				{QStringLiteral("Bottom"), QStringLiteral("底部")},
				{QStringLiteral("Minimize"), QStringLiteral("最小化")},
				{QStringLiteral("Minimize Group"), QStringLiteral("最小化分组")},
				{QStringLiteral("List All Tabs"), QStringLiteral("标签页列表")},
				{QStringLiteral("Tabs"), QStringLiteral("标签页")},
				{QStringLiteral("Lock Dock Widget"), QStringLiteral("锁定面板")},
				{QStringLiteral("Unlock Dock Widget"), QStringLiteral("解锁面板")},
				{QStringLiteral("Title Bar Actions"), QStringLiteral("标题栏操作")},
			};
			return kDict.value(QString::fromUtf8(sourceText));
		}
	};

	QString themedStyle(QString style, const ThemeColors& colors)
	{
		const QPair<QString, QString> tokens[] = {
			{QStringLiteral("@text@"), colors.text},
			{QStringLiteral("@secondaryText@"), colors.secondaryText},
			{QStringLiteral("@accent@"), colors.accent},
			{QStringLiteral("@window@"), colors.window},
			{QStringLiteral("@manager@"), colors.manager},
			{QStringLiteral("@surface@"), colors.surface},
			{QStringLiteral("@surfaceAlt@"), colors.surfaceAlt},
			{QStringLiteral("@panel@"), colors.panel},
			{QStringLiteral("@border@"), colors.border},
			{QStringLiteral("@borderStrong@"), colors.borderStrong},
			{QStringLiteral("@hover@"), colors.hover},
			{QStringLiteral("@pressed@"), colors.pressed},
			{QStringLiteral("@selection@"), colors.selection},
			{QStringLiteral("@splitter@"), colors.splitter},
			{QStringLiteral("@splitterHover@"), colors.splitterHover},
			{QStringLiteral("@file@"), colors.file},
			{QStringLiteral("@fileHover@"), colors.fileHover},
			{QStringLiteral("@filePressed@"), colors.filePressed},
			{QStringLiteral("@dockFocusBorder@"), dockFocusBorder(colors)}
		};
		for (const auto& token : tokens)
			style.replace(token.first, token.second);
		return style;
	}

	inline void bindEvent(UiFrame* ctx, QAction* act, const char* eventKey)
	{
		QObject::connect(act, &QAction::triggered, ctx,
			[eventKey]()
			{
				EventManager::instance().sendEvent(eventKey);
			});
	}

	inline void bindEvent(UiFrame* ctx, QAction* act, const char* eventKey,
		const QVariantMap& data)
	{
		QObject::connect(act, &QAction::triggered, ctx,
			[eventKey, data]()
			{
				EventManager::instance().sendEvent(eventKey, data);
			});
	}

	inline void addActionToPanel(SARibbonPannel* panel, QAction* act,
		int actionType /*1 small 2 medium 3 large*/)
	{
		if (!panel || !act)
			return;

		switch (actionType)
		{
		case 1:
			panel->addSmallAction(act);
			break;
		case 2:
			panel->addMediumAction(act);
			break;
		case 3:
			panel->addLargeAction(act);
			break;
		default:
			panel->addSmallAction(act);
			break;
		}
	}

    // The Window ribbon has one direct button per ADS dock; icons are bundled
    // SVG resources rather than platform-dependent style icons.
    QString windowDockIcon(const QString& title)
    {
        const QString name = title.trimmed().toLower();
        const QString prefix = QStringLiteral(":/resources/menu/minimal/window-");
        if (name.contains(QStringLiteral("模型")) || name.contains(QStringLiteral("工程")) || name.contains("tree"))
            return prefix + QStringLiteral("model.svg");
        if (name.contains(QStringLiteral("设置")) || name.contains(QStringLiteral("属性")) || name.contains("setting"))
            return prefix + QStringLiteral("settings.svg");
        if (name.contains(QStringLiteral("图形")) || name.contains(QStringLiteral("视图")) || name.contains("viewer"))
            return prefix + QStringLiteral("viewer.svg");
        if (name.contains(QStringLiteral("日志")) || name.contains(QStringLiteral("输出")) || name.contains("log"))
            return prefix + QStringLiteral("log.svg");
        if (name.contains(QStringLiteral("网格")) || name.contains("mesh"))
            return prefix + QStringLiteral("mesh.svg");
        if (name.contains(QStringLiteral("材料")) || name.contains("material"))
            return prefix + QStringLiteral("material.svg");
        if (name.contains(QStringLiteral("物理量")) || name.contains(QStringLiteral("探针")) || name.contains("probe"))
            return prefix + QStringLiteral("physics.svg");
        if (name.contains(QStringLiteral("优化")) || name.contains("optimization"))
            return prefix + QStringLiteral("optimization.svg");
        if (name.contains(QStringLiteral("监控")) || name.contains(QStringLiteral("求解")) || name.contains("monitor"))
            return prefix + QStringLiteral("monitor.svg");
        if (name.contains(QStringLiteral("结果")) || name.contains("result"))
            return prefix + QStringLiteral("results.svg");
        return prefix + QStringLiteral("generic.svg");
    }

    bool isPrimaryWindow(const QString& title)
    {
        return title == QStringLiteral("模型管理") || title == QStringLiteral("设置") ||
            title == QStringLiteral("图形区") || title == QStringLiteral("日志") ||
            title == QStringLiteral("物理量") || title == QStringLiteral("结果显示");
    }

	inline QAction* makeAction(UiFrame* ctx, const QString& icon, const QString& text)
	{
		return new QAction(QIcon(icon), text, ctx);
	}

	class RibbonTabGapBar : public SARibbonBar
	{
	public:
		explicit RibbonTabGapBar(QWidget* parent = nullptr) : SARibbonBar(parent) {}

	protected:
		void paintTabbarBaseLine(QPainter& painter) override
		{
			const QColor lineColor = tabBarBaseLineColor();
			if (!lineColor.isValid())
				return;

			auto* tabBar = ribbonTabBar();
			if (!tabBar || !tabBar->isVisible())
			{
                // Skip the tab outline while the ribbon is not visible.
				return;
			}

			const QRect tabBarRect = tabBar->geometry();
			const int lineY = tabBarRect.bottom();
			const QMargins border = contentsMargins();
			const int lineLeft = border.left();
			const int lineRight = width() - border.right() - 1;
			if (lineRight < lineLeft)
				return;

			QRect selectedGap;
			const int current = currentIndex();
			if (current >= 0)
			{
				selectedGap = tabBar->tabRect(current)
					.translated(tabBarRect.topLeft());
			}

			painter.save();
			QPen pen(lineColor);
			pen.setWidth(1);
			pen.setStyle(Qt::SolidLine);
			painter.setPen(pen);

			auto drawSegment = [&](int startX, int endX)
				{
					if (endX >= startX)
						painter.drawLine(QPoint(startX, lineY), QPoint(endX, lineY));
				};

			const QRect lineRect(lineLeft, lineY, lineRight - lineLeft + 1, 1);
			if (selectedGap.isValid() && selectedGap.intersects(lineRect))
			{
				drawSegment(lineLeft, qMin(selectedGap.left(), lineRight));
				drawSegment(qMax(selectedGap.right(), lineLeft), lineRight);
			}
			else
			{
				drawSegment(lineLeft, lineRight);
			}

			painter.restore();
		}
	};

	inline void applyRibbonMenuStyle(SARibbonMenu* menu)
	{
		if (!menu)
			return;

        menu->setStyleSheet(themedStyle(QString::fromUtf8(R"(
        SARibbonMenu {
            color: @text@;
            background-color: @surface@;
            border: 1px solid @borderStrong@;
            padding: 4px;
        }
        SARibbonMenu::item {
            color: @text@;
            padding: 6px 15px 6px 24px;
            min-width: 102px;
            border-radius: 3px;
        }
        SARibbonMenu::item:selected {
            background-color: @hover@;
            color: @text@;
        }
        SARibbonMenu::separator {
            height: 1px;
            background: @border@;
            margin: 4px 7px;
        }
        SARibbonMenu::icon {
            padding-left: 6px;
        }
    )"), currentThemeColors()));
	}
} // namespace

UiFrame::UiFrame(QWidget* parent, SARibbonMainWindowStyles style)
	: SARibbonMainWindow(parent, style)
{
	qDebug() << "123";
	initSARibbon();
	qDebug() << "123";
	initDockManager();
	qDebug() << "123";

	ServiceRegistry::instance().registerService<UiFrameService>(this);

	setWindowFlags(Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
		Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint);

	EventManager::instance().registerHandler(PublicConstants::kEventLoadComplete, this,
		[this](const QVariantMap&)
		{
			qDebug() << "restoreUiState";
			this->restoreUiState();
			qDebug() << "end restoreUiState";
		});
	EventManager::instance().registerHandler(PublicConstants::kEventQuitApp, this,
		[this](const QVariantMap&)
		{
			this->storeUiState();
		});
    // Tree selection activates matching commands while every category and
    // every project branch remains available in the same main window.
    EventManager::instance().registerHandler(
        PublicConstants::kEventProjectTreeSelectionChanged, this,
        [this](const QVariantMap& selection) {
            const QString module = selection.value(QStringLiteral("module")).toString();
            if (module == QStringLiteral("Material") && m_dockManager)
                if (auto* settings = m_dockManager->findDockWidget(QStringLiteral("设置"))) {
                    settings->toggleView(true);
                    settings->raise();
                }
            if (module == QStringLiteral("Geometry"))
                activateRibbonCategory(QStringLiteral("geomObj"));
            else if (module == QStringLiteral("Mesh"))
                activateRibbonCategory(QStringLiteral("gridObj"));
            else if (module == QStringLiteral("Material"))
                activateRibbonCategory(QStringLiteral("materialObj"));
            else if (module == QStringLiteral("PhysicalField") || module == QStringLiteral("Solver"))
                activateRibbonCategory(QStringLiteral("analysisObj"));
            else if (module == QStringLiteral("PostProcessing"))
                activateRibbonCategory(QStringLiteral("extThorResultObj"));
        });
    EventManager::instance().registerHandler(
        PublicConstants::kEventRibbonCategoryNavigate, this,
        [this](const QVariantMap& state) {
            activateRibbonCategory(state.value(QStringLiteral("objectName")).toString());
        });

    // Keep ADS chrome in sync with the app theme. Previously titles were
    // only restyled during startup / when new dock areas appeared.
    EventManager::instance().registerHandler(PublicConstants::kEventUiThemeChanged, this,
        [this](const QVariantMap&)
        {
            setDockWidgetStyle();
            updateAllContainersTabStyle();
        });

	EventManager::instance().registerHandler(PublicConstants::kEventMeshUiStateChanged, this,
		[this](const QVariantMap& state)
		{
			applyMeshUiState(state);
		});

	// 2. 如果你使用的是 ads::CDockManager，它会接管中央区域
	// 你需要针对 Dock 容器设置，否则背景会被覆盖
	//    if (m_dockManager) { // 假设你的 DockManager 变量名是这个
	//        m_dockManager->setStyleSheet("ads--CDockContainerWidget {
	//        background-color: white; }");
	//    }
	setWindowIcon(QIcon(":/resources/tmsr.svg"));
}

UiFrame::~UiFrame() = default;

void UiFrame::registerMeshContextAction(const QString& key, QAction* action)
{
	if (!action || key.trimmed().isEmpty()) return;
	m_meshContextActions.insert(key, action);
	m_meshBaseToolTips.insert(key, action->toolTip());
}

void UiFrame::applyMeshUiState(const QVariantMap& state)
{
    auto apply = [this, &state](const QString& key, const QString& enabledKey, const QString& reasonKey)
    {
        auto action = m_meshContextActions.value(key);
        if (action.isNull()) return;
        const bool enabled = state.value(enabledKey, false).toBool();
        action->setEnabled(enabled);
        const QString reason = state.value(reasonKey).toString().trimmed();
        const QString base = m_meshBaseToolTips.value(key);
        const QString text = !enabled && !reason.isEmpty()
            ? QStringLiteral("%1\n暂不可用：%2").arg(base, reason)
            : base;
        action->setToolTip(text);
        action->setStatusTip(text);
    };

    apply(QStringLiteral("settings"), QStringLiteral("configurationEnabled"), QStringLiteral("configurationReason"));
    apply(QStringLiteral("generate"), QStringLiteral("generateEnabled"), QStringLiteral("generateReason"));
    apply(QStringLiteral("sweep"), QStringLiteral("sweepEnabled"), QStringLiteral("sweepReason"));
    apply(QStringLiteral("region"), QStringLiteral("regionEnabled"), QStringLiteral("regionReason"));
    apply(QStringLiteral("volume"), QStringLiteral("volumeEnabled"), QStringLiteral("volumeReason"));
    apply(QStringLiteral("surface"), QStringLiteral("surfaceEnabled"), QStringLiteral("surfaceReason"));
    apply(QStringLiteral("edge"), QStringLiteral("edgeEnabled"), QStringLiteral("edgeReason"));
    apply(QStringLiteral("boundaryLayer"), QStringLiteral("boundaryLayerEnabled"), QStringLiteral("boundaryLayerReason"));
    apply(QStringLiteral("meshEdit"), QStringLiteral("resultEnabled"), QStringLiteral("resultReason"));
    apply(QStringLiteral("quality"), QStringLiteral("qualityPageEnabled"), QStringLiteral("qualityPageReason"));
    apply(QStringLiteral("export"), QStringLiteral("exportEnabled"), QStringLiteral("exportReason"));
    apply(QStringLiteral("clear"), QStringLiteral("clearEnabled"), QStringLiteral("clearReason"));

    // Keep the Ribbon stable. The current base method is displayed in tooltips,
    // while capabilities only decide whether an operation is available.
    const QString methodName = state.value(QStringLiteral("activeEngineName")).toString().trimmed();
    if (!methodName.isEmpty())
    {
        for (const QString& key : { QStringLiteral("settings"), QStringLiteral("generate"),
                                   QStringLiteral("sweep"), QStringLiteral("region"),
                                   QStringLiteral("volume"), QStringLiteral("surface"),
                                   QStringLiteral("edge"), QStringLiteral("boundaryLayer") })
        {
            auto action = m_meshContextActions.value(key);
            if (action.isNull()) continue;
            QString text = action->toolTip();
            text += QStringLiteral("\n当前基础网格：%1").arg(methodName);
            action->setToolTip(text);
            action->setStatusTip(text);
        }
    }

    const QString resultOwner = state.value(QStringLiteral("resultOwnerName")).toString().trimmed();
    if (!resultOwner.isEmpty())
    {
        const QString suffix = QStringLiteral("\n当前结果：%1").arg(resultOwner);
        for (const QString& key : { QStringLiteral("meshEdit"),
                                   QStringLiteral("quality"), QStringLiteral("export"),
                                   QStringLiteral("clear") })
        {
            auto action = m_meshContextActions.value(key);
            if (action.isNull() || !action->isEnabled()) continue;
            const QString text = m_meshBaseToolTips.value(key) + suffix;
            action->setToolTip(text);
            action->setStatusTip(text);
        }
    }
}

void UiFrame::closeEvent(QCloseEvent* event)
{
	storeUiState();
	SARibbonMainWindow::closeEvent(event);
}

void UiFrame::initDockManager()
{
	static bool s_adsTranslatorInstalled = false;
	if (!s_adsTranslatorInstalled && QCoreApplication::instance())
	{
		auto* translator = new AdsZhTranslator(QCoreApplication::instance());
		QCoreApplication::installTranslator(translator);
		s_adsTranslatorInstalled = true;
	}

	ads::CDockManager::setConfigFlag(ads::CDockManager::DockAreaHasCloseButton, false);
	ads::CDockManager::setConfigFlag(ads::CDockManager::ActiveTabHasCloseButton, false);
	ads::CDockManager::setConfigFlag(ads::CDockManager::DockAreaHasTabsMenuButton, true);
	ads::CDockManager::setConfigFlag(ads::CDockManager::DockAreaHasUndockButton, true);

	ads::CDockManager::setConfigFlag(ads::CDockManager::OpaqueSplitterResize, true);
	ads::CDockManager::setConfigFlag(ads::CDockManager::XmlCompressionEnabled, false);
	ads::CDockManager::setConfigFlag(ads::CDockManager::FocusHighlighting, true);
	ads::CDockManager::setAutoHideConfigFlags(ads::CDockManager::DefaultAutoHideConfig);
	ads::CDockManager::setConfigFlag(ads::CDockManager::AlwaysShowTabs, true);

	m_dockManager = new ads::CDockManager(this);

	connect(m_dockManager, &ads::CDockManager::dockAreaCreated, this,
		[this](ads::CDockAreaWidget* area)
		{
			if (!area)
				return;
			QPointer<ads::CDockAreaWidget> safeArea(area);
			auto titleBar = area->titleBar();
			auto tabBar = titleBar ? titleBar->tabBar() : nullptr;
			if (tabBar)
			{
				connect(tabBar, &ads::CDockAreaTabBar::tabInserted, this,
					[this, safeArea]() { if (safeArea) this->updateAreaTabStyle(safeArea); });
				connect(tabBar, &ads::CDockAreaTabBar::tabClosed, this,
					[this, safeArea]() { if (safeArea) this->updateAreaTabStyle(safeArea); });
				connect(tabBar, &ads::CDockAreaTabBar::tabOpened, this,
					[this, safeArea]() { if (safeArea) this->updateAreaTabStyle(safeArea); });
				connect(tabBar, &ads::CDockAreaTabBar::removingTab, this,
					[this, safeArea]()
					{
						QMetaObject::invokeMethod(this,
							[this, safeArea]()
							{
								if (safeArea)
									this->updateAreaTabStyle(safeArea);
							},
							Qt::QueuedConnection);
					});
			}
			if (safeArea)
				this->updateAreaTabStyle(safeArea);
		});

	m_dockManager->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	m_dockManager->setContentsMargins(0, 0, 0, 0);

	if (auto layout = m_dockManager->layout())
	{
		layout->setContentsMargins(0, 0, 0, 0);
		layout->setSpacing(0);
	}

	QWidget* central = new QWidget(this);
	QVBoxLayout* centralLayout = new QVBoxLayout(central);
	centralLayout->setContentsMargins(0, 0, 0, 0);
	centralLayout->setSpacing(0);
	centralLayout->addWidget(m_dockManager);
	setCentralWidget(central);
	setDockWidgetStyle();

	captureDefaultDockState();
}

ads::CDockAreaWidget* UiFrame::currentCenterDockArea()
{
    // Restoring an ADS layout replaces dock areas. Resolve the viewer's
    // current area rather than retaining its pre-restore address.
    if (auto* viewport = m_dockManager->findDockWidget(QStringLiteral("图形区")))
        if (auto* area = viewport->dockAreaWidget())
            m_centerDockArea = area;
    return m_centerDockArea.data();
}

QAction* UiFrame::addWidget(QWidget* widget, QString name)
{
	ads::CDockWidget* dockWidget = new ads::CDockWidget(name);
    // These panes already manage their own viewport or scrolling. An ADS
    // AutoScrollArea around the VTK viewer creates spurious horizontal bars
    // when its minimum width differs from the dock width.
    const bool noOuterScroll = widget &&
        (name == QStringLiteral("日志") ||
         name == QStringLiteral("图形区") ||
         name == QStringLiteral("模型管理") ||
         widget->property("dockForceNoScrollArea").toBool());
    dockWidget->setWidget(widget, noOuterScroll ? ads::CDockWidget::ForceNoScrollArea
                                                : ads::CDockWidget::AutoScrollArea);
    if (widget) widget->setProperty("uiFrameDockWidget", QVariant::fromValue(static_cast<QObject*>(dockWidget)));
    registerDockWindowAction(dockWidget);

	dockWidget->setFeature(ads::CDockWidget::DockWidgetClosable, true);
	dockWidget->setFeature(ads::CDockWidget::DockWidgetMovable, true);
	dockWidget->setFeature(ads::CDockWidget::DockWidgetFloatable,
	                       !widget || !widget->property("keepDocked").toBool());

	const ads::DockWidgetArea area = preferDockArea(name);
	ads::CDockAreaWidget* targetArea = currentCenterDockArea();
	const bool visualControl = widget && widget->property("visualControlPanel").toBool();
	if (visualControl && m_visualControlAnchor && m_visualControlAnchor->dockAreaWidget())
	{
		m_dockManager->addDockWidgetTabToArea(dockWidget, m_visualControlAnchor->dockAreaWidget());
	}
	else if (!targetArea)
	{
		targetArea = m_dockManager->addDockWidget(area, dockWidget);
		if (area == ads::CenterDockWidgetArea)
			m_centerDockArea = targetArea;
	}
	else if (area == ads::CenterDockWidgetArea)
	{
		m_dockManager->addDockWidgetTabToArea(dockWidget, targetArea);
	}
	else
	{
		m_dockManager->addDockWidget(area, dockWidget, targetArea);
	}

	if (!m_centerDockArea && targetArea)
		m_centerDockArea = targetArea;

	if (visualControl && !m_visualControlAnchor)
		m_visualControlAnchor = dockWidget;
	captureDefaultDockState();
	updateAllContainersTabStyle();
	return dockWidget->toggleViewAction();
}

QAction* UiFrame::addWidgetForTabwidget(QWidget* widget, QString name)
{
	ads::CDockWidget* dockWidget = new ads::CDockWidget(name);
	dockWidget->setWidget(widget);
    if (widget) widget->setProperty("uiFrameDockWidget", QVariant::fromValue(static_cast<QObject*>(dockWidget)));
    registerDockWindowAction(dockWidget);

	dockWidget->setFeature(ads::CDockWidget::DockWidgetMovable, true);
	dockWidget->setFeature(ads::CDockWidget::DockWidgetClosable, true);
	dockWidget->setFeature(ads::CDockWidget::DockWidgetFloatable,
	                       !widget || !widget->property("keepDocked").toBool());
	dockWidget->toggleView(false);

	auto* center = currentCenterDockArea();
	if (!center)
		m_centerDockArea = m_dockManager->addDockWidget(ads::CenterDockWidgetArea, dockWidget);
	else
		m_dockManager->addDockWidgetTabToArea(dockWidget, center);

	captureDefaultDockState();
	updateAllContainersTabStyle();
	return dockWidget->toggleViewAction();
}

void UiFrame::setWidgetVisible(QWidget* widget, bool visible)
{
    if (!widget) return;
    auto* dock = qobject_cast<ads::CDockWidget*>(widget->property("uiFrameDockWidget").value<QObject*>());
    if (!dock) return;
    if (visible && (!dock->dockAreaWidget() ||
        (widget->property("keepDocked").toBool() && dock->isFloating()))) {
        const bool visualControl = widget->property("visualControlPanel").toBool();
        if (visualControl && m_visualControlAnchor && m_visualControlAnchor->dockAreaWidget()) {
            m_dockManager->addDockWidgetTabToArea(dock, m_visualControlAnchor->dockAreaWidget());
        } else {
            auto* viewport = m_dockManager->findDockWidget(QStringLiteral("图形区"));
            m_dockManager->addDockWidget(preferDockArea(dock->objectName()), dock,
                viewport ? viewport->dockAreaWidget() : nullptr);
        }
    }
    dock->toggleView(visible);
    if (visible) dock->raise();
}

void UiFrame::restoreUiState()
{
	if (!m_dockManager)
		return;

	const QString path = UserUiSettings::filePath();
	QSettings settings(path, QSettings::IniFormat);
	const QByteArray savedState = settings.value(QStringLiteral("stateData")).toByteArray();
	if (!savedState.isEmpty() && !m_dockManager->restoreState(savedState))
	{
		qWarning() << "[UI layout] Saved dock state could not be restored:" << path;
		if (!m_defaultDockState.isEmpty())
			m_dockManager->restoreState(m_defaultDockState);
	}

    // Existing layouts may predate right-hand control panes ("材料" / "网格显示").
    // Insert only missing panes into the right control tab group without altering
    // recorded sizes or visibility of other docks.
    if (!savedState.isEmpty()) {
        QXmlStreamReader reader(savedState);
        bool hasMaterials = false;
        bool hasMeshDisplay = false;
        while (!reader.atEnd()) {
            reader.readNext();
            if (reader.isStartElement() && reader.name() == QLatin1String("Widget")) {
                const auto name = reader.attributes().value(QStringLiteral("Name"));
                if (name == QStringLiteral("材料")) hasMaterials = true;
                else if (name == QStringLiteral("网格显示")) hasMeshDisplay = true;
            }
        }
        if (!reader.hasError()) {
            auto* viewport = m_dockManager->findDockWidget(QStringLiteral("图形区"));
            auto attachControlDock = [&](const QString& dockName) {
                auto* dock = m_dockManager->findDockWidget(dockName);
                if (!dock) return;
                if (m_visualControlAnchor && m_visualControlAnchor->dockAreaWidget())
                    m_dockManager->addDockWidgetTabToArea(dock, m_visualControlAnchor->dockAreaWidget());
                else
                    m_dockManager->addDockWidget(ads::RightDockWidgetArea, dock,
                        viewport ? viewport->dockAreaWidget() : nullptr);
                dock->toggleView(true);
            };
            if (!hasMaterials) attachControlDock(QStringLiteral("材料"));
            if (!hasMeshDisplay) attachControlDock(QStringLiteral("网格显示"));
        }
    }

	const QByteArray geometry = settings.value(QStringLiteral("windowGeometry")).toByteArray();
	if (!geometry.isEmpty())
	{
		if (!restoreGeometry(geometry))
			qWarning() << "[UI layout] Cannot restore window geometry:" << path;
	}
	else if (settings.contains(QStringLiteral("windowSize")))
		resize(settings.value(QStringLiteral("windowSize")).toSize());

    activateRibbonCategory(settings.value(QStringLiteral("ribbon/activeCategory"),
        QStringLiteral("geomObj")).toString());

	// m_defaultDockState is the actual newly constructed default state,
	// not the user's last layout. Keep it for the explicit Reset action.
	setDockWidgetStyle();
	updateAllContainersTabStyle();
	// Start with the viewport attached and visible before Qt creates the main
	// window surface. A saved monitor tab must not defer OpenGL initialization
	// until the first manual tab switch.
	if (auto* viewport = m_dockManager->findDockWidget(QStringLiteral("图形区"))) {
		viewport->toggleView(true);
		viewport->setAsCurrentTab();
	}
	if (auto* visual = ServiceRegistry::instance().getService<VisualWidgetService>())
		visual->showVisualizationView();
	show();
}

void UiFrame::storeUiState()
{
	if (!m_dockManager)
		return;

	const QString path = UserUiSettings::filePath();
	QSettings settings(path, QSettings::IniFormat);
	settings.setValue(QStringLiteral("stateData"), m_dockManager->saveState());
	settings.setValue(QStringLiteral("windowSize"), size());
	settings.setValue(QStringLiteral("windowGeometry"), saveGeometry());
    if (m_ribbon)
        if (auto* category = m_ribbon->categoryByIndex(m_ribbon->currentIndex()))
            settings.setValue(QStringLiteral("ribbon/activeCategory"), category->objectName());
    settings.remove(QStringLiteral("workbench"));
	m_dockManager->savePerspectives(settings);
	settings.sync();
	if (settings.status() != QSettings::NoError)
		qWarning() << "[UI layout] Failed to save layout:" << path
		           << "status:" << settings.status();
}

void UiFrame::setDockWidgetStyle()
{
	if (!m_dockManager)
		return;

	const ThemeColors colors = currentThemeColors();
	QString qss = QString::fromUtf8(R"(
        ads--CDockManager,
        ads--CDockContainerWidget {
            background: @manager@;
        }

        ads--CDockAreaWidget {
            background: @surface@;
            border: none;
        }

        /* Keep the 4px drag target but use a distinct splitter color so it
           remains visible against both the white panels and the dock background. */
        QSplitter::handle {
            width: 4px;
            height: 4px;
            background: @splitter@;
            border: none;
        }
        QSplitter::handle:hover,
        QSplitter::handle:pressed {
            background: @splitterHover@;
        }

        QScrollArea#dockWidgetScrollArea {
            padding: 0px;
            border: none;
        }

        ads--CDockAreaWidget #tabsMenuButton::menu-indicator {
            image: none;
        }

        #dockAreaAutoHideButton {
            qproperty-icon: url(:/resources/images/dock-pin-dark.svg);
            qproperty-iconSize: 14px;
        }

        ads--CAutoHideDockContainer #dockAreaAutoHideButton {
            qproperty-icon: url(:/resources/images/dock-pin-pinned-dark.svg);
            qproperty-iconSize: 14px;
        }

        ads--CAutoHideSideBar {
            background: @surfaceAlt@;
            border: none;
            qproperty-spacing: 8;
        }

        ads--CAutoHideTab {
            color: @text@;
            background: transparent;
            border: none;
            border-radius: 2px;
            padding: 4px;
            qproperty-iconSize: 14px 14px;
        }

        ads--CAutoHideTab:hover,
        ads--CAutoHideTab[activeTab="true"] {
            color: @accent@;
            background: @hover@;
        }

        ads--CAutoHideDockContainer {
            background: @surface@;
            border: 1px solid @borderStrong@;
        }

        QMenu {
            background-color: @surface@;
            color: @text@;
            border: 1px solid @borderStrong@;
            border-radius: 6px;
            padding: 4px;
            font-family: "Microsoft YaHei UI", "Microsoft YaHei", "Segoe UI";
            font-size: 9pt;
        }
        QMenu::item {
            background-color: transparent;
            color: @text@;
            padding: 6px 24px 6px 14px;
            min-width: 112px;
            border-radius: 4px;
            margin: 1px 2px;
        }
        QMenu::item:selected {
            background-color: @hover@;
            color: @accent@;
        }
        QMenu::item:disabled {
            color: @secondaryText@;
            background-color: transparent;
        }
        QMenu::separator {
            height: 1px;
            background: @border@;
            margin: 4px 8px;
        }
        QMenu::right-arrow {
            width: 10px;
            height: 10px;
            margin-right: 6px;
        }
    )");

	if (colors.id == QStringLiteral("dark"))
	{
		qss += QString::fromUtf8(R"(
            #dockAreaAutoHideButton {
                qproperty-icon: url(:/resources/images/dock-pin-light.svg);
            }
            ads--CAutoHideDockContainer #dockAreaAutoHideButton {
                qproperty-icon: url(:/resources/images/dock-pin-pinned-light.svg);
            }
        )");
	}

	m_dockManager->setStyleSheet(themedStyle(qss, colors));
}

void UiFrame::updateAreaTabStyle(ads::CDockAreaWidget* area)
{
    if (!area)
        return;

    const ThemeColors colors = currentThemeColors();
    const bool single = area->openDockWidgetsCount() <= 1;
    auto* titleBar = area->titleBar();
    if (!titleBar)
        return;
    auto* tabBar = titleBar->tabBar();

    // One source of truth for dock titles: old per-case styles were immediately
    // overwritten further down, leaving inconsistent white/blue/dark remnants.
    QString titleQss = QString::fromUtf8(R"(
        ads--CDockAreaTitleBar {
            background: @surfaceAlt@;
            border: none;
            border-bottom: 1px solid @border@;
            min-height: 29px;
            max-height: 29px;
        }
        ads--CDockAreaTitleBar ads--CTitleBarButton {
            background: transparent;
            border: none;
            border-radius: 4px;
            min-width: 20px;
            min-height: 20px;
            max-width: 20px;
            max-height: 20px;
            margin: 3px 2px;
            padding: 2px;
            qproperty-iconSize: 14px;
        }
        ads--CDockAreaTitleBar ads--CTitleBarButton:hover {
            background: @hover@;
        }
        ads--CDockAreaTitleBar ads--CTitleBarButton:pressed {
            background: @pressed@;
        }
        ads--CDockAreaTitleBar #tabsMenuButton::menu-indicator {
            image: none;
        }
        ads--CDockAreaTitleBar #dockAreaCloseButton:hover {
            background: #d94c4c;
            qproperty-icon: url(:/resources/images/dock-close-light.svg);
        }
    )");
    if (colors.id == QStringLiteral("dark"))
    {
        titleQss += QString::fromUtf8(R"(
            ads--CDockAreaTitleBar #dockAreaCloseButton {
                qproperty-icon: url(:/resources/images/dock-close-light.svg);
            }
            ads--CDockAreaTitleBar #dockAreaAutoHideButton {
                qproperty-icon: url(:/resources/images/dock-pin-light.svg);
            }
            ads--CAutoHideDockContainer ads--CDockAreaTitleBar #dockAreaAutoHideButton {
                qproperty-icon: url(:/resources/images/dock-pin-pinned-light.svg);
            }
            ads--CDockAreaTitleBar #tabsMenuButton {
                qproperty-icon: url(:/resources/images/dock-menu-light.svg);
            }
            ads--CDockAreaTitleBar #dockAreaUndockButton {
                qproperty-icon: url(:/resources/images/dock-detach-light.svg);
            }
        )");
    }
    else
    {
        titleQss += QString::fromUtf8(R"(
            ads--CDockAreaTitleBar #dockAreaCloseButton {
                qproperty-icon: url(:/resources/images/dock-close-dark.svg);
            }
            ads--CDockAreaTitleBar #dockAreaAutoHideButton {
                qproperty-icon: url(:/resources/images/dock-pin-dark.svg);
            }
            ads--CAutoHideDockContainer ads--CDockAreaTitleBar #dockAreaAutoHideButton {
                qproperty-icon: url(:/resources/images/dock-pin-pinned-dark.svg);
            }
            ads--CDockAreaTitleBar #tabsMenuButton {
                qproperty-icon: url(:/resources/images/dock-menu-dark.svg);
            }
            ads--CDockAreaTitleBar #dockAreaUndockButton {
                qproperty-icon: url(:/resources/images/dock-detach-dark.svg);
            }
        )");
    }
    titleBar->setStyleSheet(themedStyle(titleQss, colors));
    if (!tabBar)
        return;
    tabBar->setStyleSheet(QStringLiteral(
        "ads--CDockAreaTabBar { background: transparent; border: none; }"));

    const QString singleQss = themedStyle(QString::fromUtf8(R"(
        ads--CDockWidgetTab,
        ads--CDockWidgetTab:hover,
        ads--CDockWidgetTab[activeTab="true"],
        ads--CDockWidgetTab[focused="true"] {
            background: transparent;
            border: none;
            min-height: 27px;
            max-height: 27px;
            margin: 0px;
            padding: 0px 9px;
        }
        ads--CDockWidgetTab QLabel#dockWidgetTabLabel,
        ads--CDockWidgetTab:hover QLabel#dockWidgetTabLabel,
        ads--CDockWidgetTab[activeTab="true"] QLabel#dockWidgetTabLabel,
        ads--CDockWidgetTab[focused="true"] QLabel#dockWidgetTabLabel {
            color: @text@;
            background: transparent;
            font-family: "Microsoft YaHei UI", "Microsoft YaHei", "Segoe UI";
            font-size: 9pt;
            font-weight: 600;
        }
    )"), colors);

    const QString multiQss = themedStyle(QString::fromUtf8(R"(
        ads--CDockWidgetTab {
            background: transparent;
            border: none;
            border-bottom: 2px solid transparent;
            min-height: 27px;
            max-height: 27px;
            margin: 0px;
            padding: 0px 11px;
        }
        ads--CDockWidgetTab:hover {
            background: @hover@;
            border-bottom-color: @border@;
        }
        ads--CDockWidgetTab[activeTab="true"],
        ads--CDockWidgetTab[focused="true"] {
            background: transparent;
            border-bottom: 2px solid @accent@;
        }
        ads--CDockWidgetTab QLabel#dockWidgetTabLabel {
            color: @secondaryText@;
            background: transparent;
            font-family: "Microsoft YaHei UI", "Microsoft YaHei", "Segoe UI";
            font-size: 9pt;
            font-weight: 500;
        }
        ads--CDockWidgetTab:hover QLabel#dockWidgetTabLabel,
        ads--CDockWidgetTab[activeTab="true"] QLabel#dockWidgetTabLabel,
        ads--CDockWidgetTab[focused="true"] QLabel#dockWidgetTabLabel {
            color: @accent@;
            font-weight: 600;
        }
    )"), colors);

    const QString& tabQss = single ? singleQss : multiQss;
    for (int i = 0; i < tabBar->count(); ++i)
    {
        if (auto* tab = tabBar->tab(i))
            tab->setStyleSheet(tabQss);
    }
}

void UiFrame::updateAllContainersTabStyle()
{
	if (!m_dockManager)
		return;

	for (auto area : m_dockManager->findChildren<ads::CDockAreaWidget*>())
		updateAreaTabStyle(area);
}

ads::DockWidgetArea UiFrame::preferDockArea(const QString& name) const
{
	const QString lower = name.toLower();

	if (lower.contains(QString("模型")) || lower.contains("model") ||
		lower.contains(QString("工程")) || lower.contains("tree"))
		return ads::LeftDockWidgetArea;

	if (lower.contains(QString("日志")) || lower.contains("log") ||
		lower.contains(QString("输出")) || lower.contains(QString("进度")) ||
		lower.contains("console") || lower.contains("message"))
		return ads::BottomDockWidgetArea;

	if (lower.contains(QString("图形")) || lower.contains(QString("视图")) ||
		lower.contains("render") || lower.contains("viewer"))
		return ads::CenterDockWidgetArea;

	if (lower.contains(QString("属性")) || lower.contains(QString("设置")) ||
		lower.contains("property") || lower.contains("panel"))
		return ads::RightDockWidgetArea;

	return ads::RightDockWidgetArea;
}

void UiFrame::captureDefaultDockState()
{
	if (!m_dockManager)
		return;
	m_defaultDockState = m_dockManager->saveState();
}

void UiFrame::initSARibbon()
{
	SARibbonBar::initHighDpi();
	setWindowTitle(QGuiApplication::applicationDisplayName());

	auto* ribbon = new RibbonTabGapBar(this);
	ribbon->setContentsMargins(3, 0, 3, 0);
	setRibbonBar(ribbon);

	m_ribbon = ribbonBar();
	m_ribbon->setRibbonStyle(SARibbonBar::RibbonStyleLooseTwoRow);
	setRibbonTheme(SARibbonTheme::RibbonThemeOffice2013);

    // The native window already owns the title bar. Do not reserve a second
    // empty strip after removing the quick-access icons.
    m_ribbon->setTitleVisible(false);
	m_ribbon->setTitleBarHeight(0);
	m_ribbon->setTabBarHeight(28);
	m_ribbon->setPannelTitleHeight(16);
	m_ribbon->setPannelSpacing(5);
	m_ribbon->setPannelToolButtonIconSize(QSize(24, 24));
	m_ribbon->setTabBarBaseLineColor(QColor("#9aa3ad"));

	m_ribbon->setStyleSheet(R"(
        SARibbonBar {
            background-color: #ededf0;
            border-bottom: none;
        }
        SARibbonBar::title {
            color: #222222;
            font-weight: normal;
        }
        SARibbonApplicationButton {
            color: #ffffff;
            background-color: #1f4f86;
            border: none;
            border-radius: 0px;
            font-weight: bold;
            height: 27px;
            min-width: 46px;
            padding: 0px 8px;
            margin-top: 3px;
            margin-bottom: 0px;
            margin-left: 0px;
            margin-right: 0px;
        }
        SARibbonApplicationButton:hover {
            background-color: #2a5f99;
        }
        SARibbonApplicationButton:pressed {
            background-color: #183f6d;
        }
        SARibbonApplicationButton::menu-indicator {
            image: none;
        }
        SARibbonQuickAccessBar {
            background-color: transparent;
            border: none;
        }
        SARibbonQuickAccessBar QToolButton {
            background-color: transparent;
            border: 1px solid transparent;
            border-radius: 0px;
            padding: 1px;
            margin: 0px;
        }
        SARibbonQuickAccessBar QToolButton:hover {
            background-color: #dbe8f8;
            border: 1px solid #8aa6c9;
        }
    )");

	if (auto* tabBar = m_ribbon->ribbonTabBar())
	{
		tabBar->setStyleSheet(R"(
            QTabBar {
                background-color: transparent;
            }
            QTabBar::tab {
                color: #333333;
                background: transparent;
                border: 1px solid transparent;
                border-bottom: none;
                border-radius: 0px;
                font-weight: bold;
                height: 27px;
                padding: 0px 7px;
                margin-top: 3px;
                margin-bottom: 0px;
                margin-left: 0px;
                margin-right: 0px;
            }
            QTabBar::tab:hover:!selected {
                color: #222222;
                background-color: #e2e5ea;
                border-color: #aeb6c0;
            }
            QTabBar::tab:selected {
                color: #213b68;
                background-color: #f6f6f7;
                border: 1px solid #9aa3ad;
                border-bottom: 2px solid #f6f6f7;
                height: 28px;
                margin-top: 2px;
                margin-bottom: -2px;
                font-weight: bold;
            }
        )");
	}

	if (auto* stacked = m_ribbon->ribbonStackedWidget())
	{
		stacked->setStyleSheet(R"(
            SARibbonStackedWidget {
                background-color: #f6f6f7;
                border-top: none;
                border-bottom: 1px solid #b6bdc7;
                border-left: none;
                border-right: none;
                padding-top: 5px;
                padding-bottom: 2px;
            }
            SARibbonCategory {
                background-color: #f6f6f7;
            }
            SARibbonPannel {
                background-color: #f6f6f7;
                border: none;
                border-radius: 0px;
                color: #333333;
                margin: 0px 4px 0px 0px;
            }
            SARibbonSeparatorWidget {
                color: #b8bec7;
                background-color: transparent;
            }
            SARibbonPannelLabel {
                color: #444444;
                font-size: 9pt;
                padding-bottom: 2px;
            }
            SARibbonToolButton {
                border: 1px solid transparent;
                border-radius: 0px;
                color: #222222;
                background-color: transparent;
                margin: 0px 1px;
                padding: 0px;
            }
            SARibbonToolButton:hover {
                background-color: #dce9f8;
                border-color: #8aa6c9;
                color: #111111;
            }
            SARibbonToolButton:pressed {
                background-color: #c8dbf2;
                border-color: #6f90b6;
                color: #111111;
            }
            SARibbonToolButton:checked {
                background-color: #cfe0f5;
                border-color: #6f90b6;
                color: #111111;
            }
        )");
	}

	buildRibbonAppButton();
	buildRibbonTabs();
    if (auto* tabs = m_ribbon->ribbonTabBar()) tabs->show();
}

void UiFrame::buildRibbonAppButton()
{
    // One file menu and shared global actions for the entire project.
    m_applicationMenu = new SARibbonMenu(this);
    applyRibbonMenuStyle(m_applicationMenu);

    auto* actNew = makeAction(this, ":/resources/menu/minimal/app-new.svg", QStringLiteral("新建工程"));
    auto* actOpen = makeAction(this, ":/resources/menu/minimal/app-open.svg", QStringLiteral("打开工程"));
    auto* actSave = makeAction(this, ":/resources/menu/minimal/app-save.svg", QStringLiteral("保存工程"));
    auto* actExit = makeAction(this, ":/resources/menu/minimal/app-exit.svg", QStringLiteral("退出"));
    actNew->setToolTip(QStringLiteral("新建工程 (Ctrl+N)"));
    actOpen->setToolTip(QStringLiteral("打开工程 (Ctrl+O)"));
    actSave->setToolTip(QStringLiteral("保存工程 (Ctrl+S)"));
    actNew->setShortcut(QKeySequence::New);
    actOpen->setShortcut(QKeySequence::Open);
    actSave->setShortcut(QKeySequence::Save);
    for (QAction* action : {actNew, actOpen, actSave})
    {
        action->setShortcutContext(Qt::WindowShortcut);
        addAction(action);
    }

    m_applicationMenu->addAction(actNew);
    m_applicationMenu->addAction(actOpen);
    m_applicationMenu->addAction(actSave);
    auto* recentMenu=m_applicationMenu->addMenu(QStringLiteral("最近与固定工程"));
    connect(recentMenu,&QMenu::aboutToShow,this,[this,recentMenu]{
        recentMenu->clear();const auto pinned=ProjectHistory::pinned();auto recent=ProjectHistory::recent();
        auto addProject=[this,recentMenu](const QString& path,bool fixed){auto* action=recentMenu->addAction((fixed?QStringLiteral("★ "):QString())+QFileInfo(path).completeBaseName());action->setToolTip(QDir::toNativeSeparators(path));action->setEnabled(QFileInfo::exists(path));connect(action,&QAction::triggered,this,[path]{EventManager::instance().sendEvent(PublicConstants::kActionOpenProject,{{QStringLiteral("path"),path}});});};
        for(const auto& path:pinned)addProject(path,true);
        if(!pinned.isEmpty())recentMenu->addSeparator();
        for(const auto& path:recent)if(!pinned.contains(path))addProject(path,false);
        if(recent.isEmpty()&&pinned.isEmpty()){auto* empty=recentMenu->addAction(QStringLiteral("暂无工程记录"));empty->setEnabled(false);}
        recentMenu->addSeparator();const auto current=QSettings().value(QStringLiteral("project/currentManifest")).toString();const bool fixed=pinned.contains(current);
        auto* pin=recentMenu->addAction(fixed?QStringLiteral("取消固定当前工程"):QStringLiteral("固定当前工程"));pin->setEnabled(!current.isEmpty()&&QFileInfo::exists(current));connect(pin,&QAction::triggered,this,[current,fixed]{ProjectHistory::pin(current,!fixed);});
        auto* clear=recentMenu->addAction(QStringLiteral("清除未固定记录"));connect(clear,&QAction::triggered,this,[]{QSettings().setValue(QStringLiteral("project/recentFiles"),ProjectHistory::pinned());});
    });
    auto* autosaveMenu=m_applicationMenu->addMenu(QStringLiteral("定时保存"));auto* autosaveGroup=new QActionGroup(this);
    const int autosaveMinutes=QSettings().value(QStringLiteral("project/autosaveMinutes"),0).toInt();
    for(int minutes:{0,5,10,15,30}){auto* action=autosaveMenu->addAction(minutes?QStringLiteral("每 %1 分钟").arg(minutes):QStringLiteral("关闭"));action->setCheckable(true);action->setChecked(minutes==autosaveMinutes);autosaveGroup->addAction(action);connect(action,&QAction::triggered,this,[minutes]{QSettings().setValue(QStringLiteral("project/autosaveMinutes"),minutes);EventManager::instance().sendEvent(QStringLiteral("project.autosave.changed"));});}
    auto* parameters=m_applicationMenu->addAction(QStringLiteral("工程参数库…"));bindEvent(this,parameters,"project.parameters.open");
    auto* projectFiles=m_applicationMenu->addAction(QStringLiteral("工程检查与打包…"));bindEvent(this,projectFiles,"project.files.check");

    m_applicationMenu->addSeparator();
    m_applicationMenu->addAction(actExit);

    bindEvent(this, actNew, PublicConstants::kActionNewProject);
    bindEvent(this, actOpen, PublicConstants::kActionOpenProject);
    bindEvent(this, actSave, PublicConstants::kActionSaveProject);
    connect(actExit, &QAction::triggered, this, [this]() {
        EventManager::instance().sendEvent(PublicConstants::kEventQuitApp);
        close();
    });

    auto* fileButton = new SARibbonApplicationButton(QStringLiteral("文件"), m_ribbon);
    fileButton->setObjectName(QStringLiteral("projectFileMenuButton"));
    fileButton->setMenu(m_applicationMenu);
    fileButton->setPopupMode(QToolButton::InstantPopup);
    m_ribbon->setApplicationButton(fileButton);
    if (auto* quickAccess = m_ribbon->quickAccessBar()) {
        quickAccess->setEnableShowIcon(false);
        quickAccess->hide();
    }
}

void UiFrame::registerDockWindowAction(ads::CDockWidget* dock)
{
    if (!dock || !m_windowMainPanel || !m_windowOtherPanel)
        return;

    // Use ADS's own toggle action. ADS updates its checked state whenever the
    // pane is closed, restored, floated or shown through another entry point.
    // A second QAction with an independent bool would easily become stale.
    QAction* action = dock->toggleViewAction();
    if (!action)
        return;
    const auto update = [action](const QString& title) {
        const QString text = title.trimmed();
        action->setText(text);
        action->setIcon(QIcon(windowDockIcon(text)));
        action->setToolTip(QStringLiteral("显示/隐藏 %1 窗口").arg(text));
        action->setStatusTip(action->toolTip());
    };
    update(dock->windowTitle());
    connect(dock, &QWidget::windowTitleChanged, action, update);

    SARibbonPannel* panel = isPrimaryWindow(dock->windowTitle())
        ? m_windowMainPanel : m_windowOtherPanel;
    addActionToPanel(panel, action, 3);
}

void UiFrame::buildRibbonTabs()
{
	// =========================
	// 自定义参数
	// =========================
	//    {
	//        auto* cate = m_ribbon->addCategoryPage("自定义参数");
	//        cate->setObjectName("paramObj");

	//        auto* panel = cate->addPannel("参数");
	//        auto* actParam = makeAction(this,
	//        ":/resources/menu/minimal/param.svg", "&参数"); auto* actFunc  =
	//        makeAction(this, ":/resources/menu/minimal/function.svg",  "&函数");

	//        addActionToPanel(panel, actParam, 3);
	//        addActionToPanel(panel, actFunc,  3);

	//        bindEvent(this, actParam, PublicConstants::kActionCustomParam);
	//        bindEvent(this, actFunc,  PublicConstants::kActionCustomFunction);
	//    }

	// =========================
	// 几何
	// =========================
	// 由原来的 9 个面板精简为 6 个面板：
	//   - "构建"+"工作平面" → "草图与工作平面"
	//   - "操作"+"编辑"     → "特征"
	//   - "专用几何"        → 合并进"实体"
	//   - "图元"/"布尔"/"变换" 保持不变
		// 所有 action 统一使用 medium(2) 尺寸，图标 22x22（由 setPannelToolButtonIconSize 控制）。
	{
		auto* cate = m_ribbon->addCategoryPage("几何");
		cate->setObjectName("geomObj");

		// ---------------------------------
		// 1) 导入导出
		// ---------------------------------
		{
			auto* importExportPanel = cate->addPannel("文件");

			auto* actImportG = makeAction(this, ":/resources/icon/geometry_tree_icons/import.svg", "&导入");
			auto* actExportG = makeAction(this, ":/resources/icon/geometry_tree_icons/export.svg", "&导出");

			addActionToPanel(importExportPanel, actImportG, 1);
			addActionToPanel(importExportPanel, actExportG, 1);

			bindEvent(this, actImportG, PublicConstants::kActionPreprocessImportGeometry);
			bindEvent(this, actExportG, PublicConstants::kActionPreprocessExportGeometry);
		}

		// ---------------------------------
		// 2) 草图
		// ---------------------------------
		{
			auto* sketchPanel = cate->addPannel("草图");

			auto* actSketchG = makeAction(this,
				":/resources/icon/geometry_tree_icons/sketch.svg",
				"&创建2D草图");

            addActionToPanel(sketchPanel, actSketchG, 3);
            bindEvent(this, actSketchG, PublicConstants::kActionGeomSketch2D);
		}

        // ---------------------------------
        // 3) 建模：二维平面 / 三维实体 / 三维组件库 三个下拉放到同一个 Panel
        // ---------------------------------
        {
            auto* panel = cate->addPannel("图元");

            // ==============================
            // 3.1 二维平面
            // ==============================
            auto* actPlaneMain = makeAction(this,
                                            ":/resources/icon/geometry_tree_icons/rectangle.svg",
                                            "&二维图元");

            auto* planeMenu = new SARibbonMenu(this);
            applyRibbonMenuStyle(planeMenu);

            auto* actPointG = makeAction(this,
                                         ":/resources/icon/geometry_tree_icons/point.svg",
                                         "&点");

            auto* actLineG = makeAction(this,
                                        ":/resources/icon/geometry_tree_icons/line.svg",
                                        "&直线");

            auto* actRectG = makeAction(this,
                                        ":/resources/icon/geometry_tree_icons/rectangle.svg",
                                        "&矩形");

            auto* actCircleG = makeAction(this,
                                          ":/resources/icon/geometry_tree_icons/circle.svg",
                                          "&圆");

            auto* actPolygonG = makeAction(this,
                                           ":/resources/icon/geometry_tree_icons/polygon.svg",
                                           "&多边形");

            planeMenu->addAction(actPointG);
            planeMenu->addAction(actLineG);
            planeMenu->addSeparator();
            planeMenu->addAction(actRectG);
            planeMenu->addAction(actCircleG);
            planeMenu->addAction(actPolygonG);

            actPlaneMain->setMenu(planeMenu);
            addActionToPanel(panel, actPlaneMain, 3);

            bindEvent(this, actPointG, PublicConstants::kActionGeomSketch2D,
                      {{QStringLiteral("initialSketchTool"), QStringLiteral("point")}});
            bindEvent(this, actLineG, PublicConstants::kActionGeomSketch2D,
                      {{QStringLiteral("initialSketchTool"), QStringLiteral("line")}});
            bindEvent(this, actRectG, PublicConstants::kActionGeomCreatePlanarRect);
            bindEvent(this, actCircleG, PublicConstants::kActionGeomCreatePlanarCircle);
            bindEvent(this, actPolygonG, PublicConstants::kActionGeomCreatePlanarPolygon);

            // ==============================
            // 3.2 三维实体
            // ==============================
            auto* actSolidMain = makeAction(this,
                                            ":/resources/icon/geometry_tree_icons/box.svg",
                                            "&三维图元");

            auto* solidMenu = new SARibbonMenu(this);
            applyRibbonMenuStyle(solidMenu);

            auto* actBoxG = makeAction(this,
                                       ":/resources/icon/geometry_tree_icons/box.svg",
                                       "&长方体");

            auto* actCylinderG = makeAction(this,
                                            ":/resources/icon/geometry_tree_icons/cylinder.svg",
                                            "&圆柱体");

            auto* actSphereG = makeAction(this,
                                          ":/resources/icon/geometry_tree_icons/sphere.svg",
                                          "&球体");

            auto* actConeG = makeAction(this,
                                        ":/resources/icon/geometry_tree_icons/cone.svg",
                                        "&圆锥体");

            auto* actTorusG = makeAction(this,
                                         ":/resources/icon/geometry_tree_icons/torus.svg",
                                         "&圆环");

            solidMenu->addAction(actBoxG);
            solidMenu->addAction(actCylinderG);
            solidMenu->addAction(actSphereG);
            solidMenu->addAction(actConeG);
            solidMenu->addAction(actTorusG);

            actSolidMain->setMenu(solidMenu);
            addActionToPanel(panel, actSolidMain, 3);

            bindEvent(this, actBoxG, PublicConstants::kActionPreprocessBox);
            bindEvent(this, actCylinderG, PublicConstants::kActionPreprocessCylinder);
            bindEvent(this, actSphereG, PublicConstants::kActionPreprocessSphere);
            bindEvent(this, actConeG, PublicConstants::kActionPreprocessCone);
            bindEvent(this, actTorusG, PublicConstants::kActionPreprocessTorus);

            // ==============================
            // 3.3 三维组件库：参数建模统一放这里
            // ==============================
            auto* actComponentMain = makeAction(this,
                                                ":/resources/icon/geometry_tree_icons/fuel_bundle.svg",
                                                "&专用几何");

            auto* componentMenu = new SARibbonMenu(this);
            applyRibbonMenuStyle(componentMenu);

            auto* actSingleChannelG = makeAction(this,
                                                 ":/resources/icon/geometry_tree_icons/cylinder.svg",
                                                 "&单流道");
            auto* actChannelArrayG = makeAction(this,
                                                ":/resources/icon/geometry_tree_icons/fuel_bundle.svg",
                                                "&流道阵列 / 石墨慢化组件");
            auto* actFuelBundleG = makeAction(this,
                                              ":/resources/icon/geometry_tree_icons/fuel_bundle.svg",
                                              "&管束 / 流体域");
            auto* actCoreThermalG = makeAction(this,
                                               ":/resources/icon/geometry_tree_icons/fuel_bundle.svg",
                                               "&堆芯热工计算域");

            componentMenu->addAction(actSingleChannelG);
            componentMenu->addAction(actChannelArrayG);
            componentMenu->addAction(actFuelBundleG);
            componentMenu->addAction(actCoreThermalG);

            actComponentMain->setMenu(componentMenu);
            addActionToPanel(panel, actComponentMain, 3);

            bindEvent(this, actSingleChannelG, PublicConstants::kActionGeomSingleChannel);
            bindEvent(this, actChannelArrayG, PublicConstants::kActionGeomChannelArray);
            bindEvent(this, actFuelBundleG, PublicConstants::kActionGeomFuelBundle);
            bindEvent(this, actCoreThermalG, PublicConstants::kActionGeomCoreThermalDomain);
        }

        // ---------------------------------
        // 4) 编辑历史
        // ---------------------------------
        {
            auto* panel = cate->addPannel("编辑");
            auto* actUndoG = makeAction(this, QString(), "&撤销");
            auto* actRedoG = makeAction(this, QString(), "&重做");
            actUndoG->setShortcut(QKeySequence::Undo);
            actRedoG->setShortcut(QKeySequence::Redo);
            actUndoG->setShortcutContext(Qt::WindowShortcut);
            actRedoG->setShortcutContext(Qt::WindowShortcut);
            actUndoG->setToolTip(tr("撤销最近一次几何修改（Ctrl+Z）"));
            actRedoG->setToolTip(tr("重做最近一次撤销（Ctrl+Y）"));
            addActionToPanel(panel, actUndoG, 2);
            addActionToPanel(panel, actRedoG, 2);
            bindEvent(this, actUndoG, PublicConstants::kActionGeomUndo);
            bindEvent(this, actRedoG, PublicConstants::kActionGeomRedo);
        }

		// ---------------------------------
		// 6) 特征
		// ---------------------------------
		{
			auto* panel = cate->addPannel("特征");

			auto* actExtrudeG = makeAction(this,
				":/resources/icon/geometry_tree_icons/feature_extrude.svg",
				"&拉伸");

			auto* actRevolveG = makeAction(this,
				":/resources/icon/geometry_tree_icons/feature_revolve.svg",
				"&旋转生成");

			auto* actSweepG = makeAction(this,
				":/resources/icon/geometry_tree_icons/feature_sweep.svg",
				"&扫掠");

			auto* actLoftG = makeAction(this,
				":/resources/icon/geometry_tree_icons/feature_loft.svg",
				"&放样");

			auto* actCutExtrudeG = makeAction(this,
				":/resources/icon/geometry_tree_icons/feature_cut.svg",
				"&拉伸切除");

			auto* actChamferG = makeAction(this,
				":/resources/icon/geometry_tree_icons/feature_chamfer.svg",
				"&倒角");

			auto* actFilletG = makeAction(this,
				":/resources/icon/geometry_tree_icons/feature_fillet.svg",
				"&圆角");

			addActionToPanel(panel, actExtrudeG, 2);
			addActionToPanel(panel, actRevolveG, 2);
			addActionToPanel(panel, actSweepG, 2);
			addActionToPanel(panel, actLoftG, 2);
			addActionToPanel(panel, actCutExtrudeG, 2);
			addActionToPanel(panel, actChamferG, 2);
			addActionToPanel(panel, actFilletG, 2);

			bindEvent(this, actExtrudeG, PublicConstants::kActionGeomAddExtrude);
			bindEvent(this, actRevolveG, PublicConstants::kActionGeomAddRevolve);
			bindEvent(this, actSweepG, PublicConstants::kActionGeomAddSweep);
			bindEvent(this, actLoftG, PublicConstants::kActionGeomAddLoft);
			bindEvent(this, actCutExtrudeG, PublicConstants::kActionGeomAddCutExtrude);
			bindEvent(this, actChamferG, PublicConstants::kActionGeomAddChamfer);
			bindEvent(this, actFilletG, PublicConstants::kActionGeomAddFillet);
		}

		// ---------------------------------
		// 7) 布尔
		// ---------------------------------
		{
			auto* panel = cate->addPannel("布尔");

			auto* actFuseG = makeAction(this,
				":/resources/icon/geometry_tree_icons/boolean_fuse.svg",
				"&并集");

			auto* actCutG = makeAction(this,
				":/resources/icon/geometry_tree_icons/boolean_cut.svg",
				"&差集");

			auto* actCommonG = makeAction(this,
				":/resources/icon/geometry_tree_icons/boolean_common.svg",
				"&交集");

			auto* actSplitG = makeAction(this,
				":/resources/icon/geometry_tree_icons/feature_split.svg",
				"&分割");

			addActionToPanel(panel, actFuseG, 2);
			addActionToPanel(panel, actCutG, 2);
			addActionToPanel(panel, actCommonG, 2);
			addActionToPanel(panel, actSplitG, 2);

			bindEvent(this, actFuseG, PublicConstants::kActionGeomFuse);
			bindEvent(this, actCutG, PublicConstants::kActionGeomCut);
			bindEvent(this, actCommonG, PublicConstants::kActionGeomCommon);
			bindEvent(this, actSplitG, PublicConstants::kActionGeomAddSplit);
		}

		// ---------------------------------
		// 8) 变换
		// ---------------------------------
		{
			auto* panel = cate->addPannel("变换");

			auto* actTransformG = makeAction(this,
				":/resources/icon/geometry_tree_icons/feature_transform.svg",
				"&对象变换");

			auto* actMirrorG = makeAction(this,
				":/resources/icon/geometry_tree_icons/feature_mirror.svg",
				"&镜像");

			auto* actPatternG = makeAction(this,
				":/resources/icon/geometry_tree_icons/feature_pattern.svg",
				"&阵列");

			addActionToPanel(panel, actTransformG, 2);
			addActionToPanel(panel, actMirrorG, 2);
			addActionToPanel(panel, actPatternG, 2);

			bindEvent(this, actTransformG, PublicConstants::kActionGeomAddTransform);
			bindEvent(this, actMirrorG, PublicConstants::kActionGeomAddMirror);
			bindEvent(this, actPatternG, PublicConstants::kActionGeomAddPattern);
		}

		// ---------------------------------
		// 9) 检查与测量
		// ---------------------------------
		{
			auto* panel = cate->addPannel("检查测量");

			auto* actCheckRepair = makeAction(
				this,
				":/resources/icon/geometry_tree_icons/geometry.svg",
				"&检查修复");
			auto* actMeasure = makeAction(
				this,
				":/resources/icon/geometry_tree_icons/line.svg",
				"&测量");

			actCheckRepair->setToolTip(tr("检查几何有效性，并对当前对象执行保守修复"));
			actMeasure->setToolTip(tr("测量边长、面积、体积、半径、距离和夹角"));

			addActionToPanel(panel, actCheckRepair, 2);
			addActionToPanel(panel, actMeasure, 2);

			bindEvent(this, actCheckRepair, PublicConstants::kActionGeomCheckRepair);
			bindEvent(this, actMeasure, PublicConstants::kActionGeomMeasure);
		}

		// ---------------------------------
		// 11) 显示与测量
		// 暂时保留注释，不恢复“选择模式”控件
		// ---------------------------------
		// {
		//     auto* panel = cate->addPannel("显示测量");
		//
		//     auto* actSolid = makeAction(this, "", "&实体显示");
		//     auto* actWire  = makeAction(this, "", "&线框显示");
		//     auto* actTrans = makeAction(this, "", "&透明显示");
		//
		//     addActionToPanel(panel, actSolid, 3);
		//     addActionToPanel(panel, actWire,  3);
		//     addActionToPanel(panel, actTrans, 3);
		//
		//     bindEvent(this, actSolid, PublicConstants::kActionPreprocessSolidView);
		//     bindEvent(this, actWire,  PublicConstants::kActionPreprocessLineView);
		//     bindEvent(this, actTrans, PublicConstants::kActionPreprocessTransmissionView);
		//
		//     auto* actShowFace  = makeAction(this, "", "&显示面");
		//     auto* actShowLine  = makeAction(this, "", "&显示线");
		//     auto* actShowPoint = makeAction(this, "", "&显示点");
		//
		//     addActionToPanel(panel, actShowFace,  3);
		//     addActionToPanel(panel, actShowLine,  2);
		//     addActionToPanel(panel, actShowPoint, 2);
		//
		//     bindEvent(this, actShowFace,  PublicConstants::kActionPreprocessShowFace);
		//     bindEvent(this, actShowLine,  PublicConstants::kActionPreprocessShowLine);
		//     bindEvent(this, actShowPoint, PublicConstants::kActionPreprocessShowPoint);
		//
		//     auto* actMeasureMain = makeAction(this, "", "&测量");
		//     auto* measureMenu = new SARibbonMenu(this);
		//
		//     auto* actPos = makeAction(this, "", "&位置测量");
		//     auto* actCen = makeAction(this, "", "&质心测量");
		//     auto* actDis = makeAction(this, "", "&距离测量");
		//
		//     measureMenu->addAction(actPos);
		//     measureMenu->addAction(actCen);
		//     measureMenu->addAction(actDis);
		//
		//     actMeasureMain->setMenu(measureMenu);
		//     addActionToPanel(panel, actMeasureMain, 3);
		//
		//     bindEvent(this, actMeasureMain, PublicConstants::kActionPreprocessMeasure);
		//     bindEvent(this, actPos, PublicConstants::kActionPreprocessMeasurePosition);
		//     bindEvent(this, actCen, PublicConstants::kActionPreprocessMeasureCentroid);
		//     bindEvent(this, actDis, PublicConstants::kActionPreprocessMeasureDistance);
		// }
	}
	// =========================
	// 网格
	// =========================
	{
		auto* cate = m_ribbon->addCategoryPage("网格");
		cate->setObjectName("gridObj");

		// A single formal Mesh object. "整体 / 混合 / 单体" are no longer
		// parallel product modes. The base method applies to the model; Sweep and
		// local controls override only their selected regions.
		auto* panelIO = cate->addPannel("导入导出");
		auto* actImport = makeAction(this, ":/resources/menu/minimal/import.svg", "&导入网格");
		auto* actExport = makeAction(this, ":/resources/menu/minimal/export.svg", "&导出网格");
		actImport->setToolTip("导入已有网格作为当前网格结果。");
		actExport->setToolTip("导出当前有效网格。");
		addActionToPanel(panelIO, actImport, 2);
		addActionToPanel(panelIO, actExport, 2);
		bindEvent(this, actImport, PublicConstants::kActionPreprocessImportGrid);
		bindEvent(this, actExport, PublicConstants::kActionPreprocessExportGrid);
		registerMeshContextAction(QStringLiteral("export"), actExport);

		auto* panelGenerate = cate->addPannel("生成");
		auto* actSettings = makeAction(this, ":/resources/menu/minimal/mesh-global.svg", "&总网格设置");
		auto* actGenerate = makeAction(this, ":/resources/menu/minimal/mesh-global.svg", "&生成网格");
		auto* actClear = makeAction(this, ":/resources/menu/minimal/mesh-delete.svg", "&清除网格");
		actSettings->setToolTip("设置基础网格方法和全局尺寸。基础方法默认作用于整个模型。");
		actGenerate->setToolTip("按当前设置生成完整网格。已指定扫掠的区域采用扫掠，其他区域自动使用基础网格。");
		actClear->setToolTip("清除当前网格结果，保留网格设置。");
		addActionToPanel(panelGenerate, actSettings, 3);
		addActionToPanel(panelGenerate, actGenerate, 3);
		addActionToPanel(panelGenerate, actClear, 3);
		bindEvent(this, actSettings, PublicConstants::kActionPreprocessMeshGlobal);
		bindEvent(this, actGenerate, PublicConstants::kActionPreprocessMeshGenerate);
		bindEvent(this, actClear, PublicConstants::kActionPreprocessClearGrid);
		registerMeshContextAction(QStringLiteral("settings"), actSettings);
		registerMeshContextAction(QStringLiteral("generate"), actGenerate);
		registerMeshContextAction(QStringLiteral("clear"), actClear);

		auto* panelMethod = cate->addPannel("区域划分");
        auto* actRegion = makeAction(this, ":/resources/menu/minimal/mesh-vol.svg", "&区域网格");
        actRegion->setToolTip("添加区域四面体网格，并设置范围和目标尺寸。");
        addActionToPanel(panelMethod, actRegion, 3);
        bindEvent(this, actRegion, PublicConstants::kActionPreprocessMeshRegion);
        registerMeshContextAction(QStringLiteral("region"), actRegion);
		auto* actSweep = makeAction(this, ":/resources/menu/minimal/analysis-block.svg", "&扫掠");
		actSweep->setToolTip("为指定区域设置扫掠方法；未指定区域继续使用基础网格。复杂区域的分块从扫掠页面进入。");
		addActionToPanel(panelMethod, actSweep, 3);
		bindEvent(this, actSweep, PublicConstants::kActionPreprocessMeshSweep);
		registerMeshContextAction(QStringLiteral("sweep"), actSweep);

		auto* panelCtrl = cate->addPannel("局部加密");
		auto* actVolCtrl = makeAction(this, ":/resources/menu/minimal/mesh-vol.svg", "&体尺寸");
		auto* actFaceCtrl = makeAction(this, ":/resources/menu/minimal/mesh-face.svg", "&面尺寸");
		auto* actEdgeCtrl = makeAction(this, ":/resources/menu/minimal/mesh-edge.svg", "&边尺寸");
		actVolCtrl->setToolTip("为选中的几何体设置局部目标尺寸。扫掠体的横向/纵向密度请在“扫掠”中用起始面尺寸和层数控制。");
		actFaceCtrl->setToolTip("为选中的几何面设置局部目标尺寸。扫掠体上的面由扫掠参数优先控制。");
		actEdgeCtrl->setToolTip("为选中的几何边设置目标分段数。扫掠体上的边由扫掠参数优先控制。");
		addActionToPanel(panelCtrl, actVolCtrl, 3);
		addActionToPanel(panelCtrl, actFaceCtrl, 3);
		addActionToPanel(panelCtrl, actEdgeCtrl, 3);

		auto* panelBoundary = cate->addPannel("边界层");
		auto* actBoundaryLayer = makeAction(this, ":/resources/menu/minimal/mesh-face.svg", "&边界层");
		actBoundaryLayer->setToolTip("在选定壁面附近设置边界层网格。边界层属于特殊网格控制，不是普通尺寸细化。");
		addActionToPanel(panelBoundary, actBoundaryLayer, 3);
		bindEvent(this, actVolCtrl, PublicConstants::kActionPreprocessCtrlVolume);
		bindEvent(this, actFaceCtrl, PublicConstants::kActionPreprocessCtrlSurface);
		bindEvent(this, actEdgeCtrl, PublicConstants::kActionPreprocessCtrlEdge);
		bindEvent(this, actBoundaryLayer, PublicConstants::kActionPreprocessBoundaryLayer);
		registerMeshContextAction(QStringLiteral("volume"), actVolCtrl);
		registerMeshContextAction(QStringLiteral("surface"), actFaceCtrl);
		registerMeshContextAction(QStringLiteral("edge"), actEdgeCtrl);
		registerMeshContextAction(QStringLiteral("boundaryLayer"), actBoundaryLayer);

		auto* panelResult = cate->addPannel("网格结果");
		auto* actMeshEdit = makeAction(this, ":/resources/menu/minimal/mesh-edit.svg", "&网格显示");
		auto* actQuality = makeAction(this, ":/resources/menu/minimal/mesh-quality.svg", "&质量检查");
		actMeshEdit->setToolTip("查看并调整当前网格的显示方式。");
		actQuality->setToolTip("检查当前网格的质量和异常单元。");
		addActionToPanel(panelResult, actMeshEdit, 3);
		addActionToPanel(panelResult, actQuality, 3);
		bindEvent(this, actMeshEdit, PublicConstants::kActionPreprocessMeshEdit);
		bindEvent(this, actQuality, PublicConstants::kActionPreprocessQualityStd);
		registerMeshContextAction(QStringLiteral("meshEdit"), actMeshEdit);
		registerMeshContextAction(QStringLiteral("quality"), actQuality);

		QVariantMap initialMeshState;
		initialMeshState[QStringLiteral("configurationEnabled")] = false;
		initialMeshState[QStringLiteral("configurationReason")] = QStringLiteral("请先新建或打开工程。");
		initialMeshState[QStringLiteral("generateEnabled")] = false;
		initialMeshState[QStringLiteral("sweepEnabled")] = false;
        initialMeshState[QStringLiteral("regionEnabled")] = false;
		initialMeshState[QStringLiteral("volumeEnabled")] = false;
		initialMeshState[QStringLiteral("surfaceEnabled")] = false;
		initialMeshState[QStringLiteral("edgeEnabled")] = false;
		initialMeshState[QStringLiteral("boundaryLayerEnabled")] = false;
		initialMeshState[QStringLiteral("resultEnabled")] = false;
		initialMeshState[QStringLiteral("exportEnabled")] = false;
		initialMeshState[QStringLiteral("clearEnabled")] = false;
		initialMeshState[QStringLiteral("generateReason")] = QStringLiteral("请先打开网格设置。");
		initialMeshState[QStringLiteral("sweepReason")] = QStringLiteral("当前基础网格方法不支持扫掠。");
        initialMeshState[QStringLiteral("regionReason")] = QStringLiteral("当前网格模式不支持此操作，或尚未打开工程。");
		initialMeshState[QStringLiteral("volumeReason")] = QStringLiteral("当前基础网格方法不支持体尺寸。");
		initialMeshState[QStringLiteral("surfaceReason")] = QStringLiteral("当前基础网格方法不支持面尺寸。");
		initialMeshState[QStringLiteral("edgeReason")] = QStringLiteral("当前基础网格方法不支持边尺寸。");
		initialMeshState[QStringLiteral("boundaryLayerReason")] = QStringLiteral("当前基础网格方法不支持边界层。");
		initialMeshState[QStringLiteral("resultReason")] = QStringLiteral("请先生成或导入网格。");
		initialMeshState[QStringLiteral("exportReason")] = QStringLiteral("请先生成或导入网格。");
		initialMeshState[QStringLiteral("clearReason")] = QStringLiteral("当前没有可清除的网格结果。");
		applyMeshUiState(initialMeshState);
	}

    {
        auto* category = m_ribbon->addCategoryPage("材料");
        category->setObjectName("materialObj");
        auto* projectPanel = category->addPannel("工程材料");
        auto* libraryPanel = category->addPannel("材料库与曲线");
        auto addMatAction = [this](SARibbonPannel* panel, const QString& title, const QString& icon,
                                   const char* eventKey, const QString& tip = QString()) {
            auto* action = makeAction(this, icon, title);
            if (!tip.isEmpty()) action->setToolTip(tip);
            addActionToPanel(panel, action, 3);
            bindEvent(this, action, eventKey);
            return action;
        };
        addMatAction(projectPanel, QStringLiteral("材料管理"), ":/resources/menu/minimal/mat-assign.svg",
                     PublicConstants::kActionCorrosionMaterialManage,
                     QStringLiteral("打开工程材料管理与材料库浏览器"));
        addMatAction(projectPanel, QStringLiteral("新建金属材料"), ":/resources/menu/minimal/mat-add.svg",
                     PublicConstants::kActionCorrosionNewMetal,
                     QStringLiteral("新建金属电极材料并配置极化动力学"));
        addMatAction(projectPanel, QStringLiteral("新建电解液"), ":/resources/menu/minimal/mat-seepage.svg",
                     PublicConstants::kActionCorrosionNewElectrolyte,
                     QStringLiteral("新建电解液介质并配置电导率与盐度"));
        addMatAction(projectPanel, QStringLiteral("新建大气液膜"), ":/resources/menu/minimal/mat-library.svg",
                     PublicConstants::kActionCorrosionNewThinFilm,
                     QStringLiteral("导入温湿度环境序列并解析大气液膜参数"));
        addMatAction(libraryPanel, QStringLiteral("标准材料库"), ":/resources/menu/minimal/mat-builtin-material.svg",
                     PublicConstants::kActionCorrosionMaterialLibrary,
                     QStringLiteral("浏览 37 种内置腐蚀材料及实验极化曲线"));
        addMatAction(libraryPanel, QStringLiteral("导入极化曲线"), ":/resources/menu/minimal/mat-import.svg",
                     PublicConstants::kActionCorrosionImportPolarization,
                     QStringLiteral("导入 .txt / .csv / .dat 极化曲线并执行线性 Tafel 解析"));
    }

	// =========================
	// 仿真分析
	// =========================
	{
		auto* cate = m_ribbon->addCategoryPage("仿真分析");
		cate->setObjectName("analysisObj");

		auto* panelSetup = cate->addPannel("物理与边界");
		auto* actPhysics =
			makeAction(this, ":/resources/menu/minimal/function.svg", "物理模型");
		auto* actBoundary =
			makeAction(this, ":/resources/menu/minimal/constraint.svg", "边界条件");
		auto* actSolver =
			makeAction(this, ":/resources/menu/minimal/param.svg", "求解设置");
		actPhysics->setIcon(CaeWorkflowIcons::icon("analysis-physics"));
		actSolver->setIcon(CaeWorkflowIcons::icon("analysis-numerics"));
		actPhysics->setToolTip("设置腐蚀环境（全浸/大气）及电解质计算域电导率");
		actBoundary->setToolTip("设置电极表面（Tafel/BV/极化曲线）、电位、接地、阴保电流与绝缘边界");
		actSolver->setToolTip("设置 MFEM 一次/二次电流分布及准稳态历程求解参数");
		addActionToPanel(panelSetup, actPhysics, 3);
		addActionToPanel(panelSetup, actBoundary, 3);
		addActionToPanel(panelSetup, actSolver, 3);
		bindEvent(this, actPhysics, PublicConstants::kActionCorrosionPhysicsSetup);
		bindEvent(this, actBoundary, PublicConstants::kActionCorrosionBoundarySetup);
		bindEvent(this, actSolver, PublicConstants::kActionCorrosionSolverSetup);

		auto* panelBcAdd = cate->addPannel("新增边界");
		auto addBcAction = [&](const QString& title, const QString& iconPath,
		                       const char* eventKey, const QString& tip) {
			auto* a = makeAction(this, iconPath, title);
			a->setToolTip(tip);
			addActionToPanel(panelBcAdd, a, 3);
			bindEvent(this, a, eventKey);
			return a;
		};
		addBcAction(QStringLiteral("电极表面"), ":/resources/menu/minimal/constraint.svg",
		            PublicConstants::kActionCorrosionAddBcElectrode,
		            QStringLiteral("新增一个“电极表面”边界条件节点（Tafel / BV / 实测极化曲线）"));
		addBcAction(QStringLiteral("接地"), ":/resources/menu/minimal/tree-initial.svg",
		            PublicConstants::kActionCorrosionAddBcGround,
		            QStringLiteral("新增一个“接地 (φ = 0 V)”边界条件节点"));
		addBcAction(QStringLiteral("电极电位"), ":/resources/menu/minimal/tree-thermal.svg",
		            PublicConstants::kActionCorrosionAddBcPotential,
		            QStringLiteral("新增一个“指定电极电位”边界条件节点"));
		addBcAction(QStringLiteral("阴保电流"), ":/resources/menu/minimal/tree-numerics.svg",
		            PublicConstants::kActionCorrosionAddBcImpressedCurrent,
		            QStringLiteral("新增一个“外加阴极保护电流”边界条件节点"));
		addBcAction(QStringLiteral("绝缘"), ":/resources/menu/minimal/tree-mesh-face.svg",
		            PublicConstants::kActionCorrosionAddBcInsulation,
		            QStringLiteral("新增一个“绝缘 (零法向电流)”边界条件节点"));

		auto* panelSolve = cate->addPannel("计算控制");
		auto* actRun =
			makeAction(this, ":/resources/menu/minimal/analysis.svg", "运行求解");
		auto* actStop =
			makeAction(this, ":/resources/menu/minimal/app-exit.svg", "停止求解");
		actRun->setIcon(CaeWorkflowIcons::icon("analysis-run"));
		actStop->setIcon(CaeWorkflowIcons::icon("analysis-stop"));
		actRun->setObjectName(QStringLiteral("corrosionRunAction"));
		actStop->setObjectName(QStringLiteral("corrosionStopAction"));
		actRun->setToolTip("导出网格并使用 MFEM 求解器计算电流分布与腐蚀速率（F5）");
		actRun->setShortcut(QKeySequence(Qt::Key_F5));
		actStop->setToolTip("停止当前求解任务（Shift+F5）");
		actStop->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F5));
		addActionToPanel(panelSolve, actRun, 3);
		addActionToPanel(panelSolve, actStop, 3);
		bindEvent(this, actRun, PublicConstants::kActionCorrosionRunSolve);
		bindEvent(this, actStop, PublicConstants::kActionCorrosionStopSolve);
	}

	// =========================
	// 后处理：显示 / 查询分析 / 场处理 / 输出
	// =========================
	{
        auto* cate = m_ribbon->addCategoryPage("后处理");
        cate->setObjectName("extThorResultObj");

        // Large actions are the most frequent operations. Compact actions
        // keep the ribbon usable on the narrower dock-oriented workbench.
        auto* displayPanel = cate->addPannel("结果显示");
        auto* cloud = makeAction(this, ":/resources/menu/minimal/post-nephogram.svg", "云图");
        auto* vector = makeAction(this, ":/resources/menu/minimal/post-vector.svg", "矢量");
        auto* display = makeAction(this, ":/resources/menu/minimal/post-display.svg", "显示设置");
        cloud->setToolTip(QStringLiteral("显示当前计算结果云图"));
        vector->setToolTip(QStringLiteral("显示速度等矢量场"));
        display->setToolTip(QStringLiteral("设置结果图层、色标与显示范围"));
        addActionToPanel(displayPanel, cloud, 3);
        addActionToPanel(displayPanel, vector, 3);
        addActionToPanel(displayPanel, display, 3);
		bindEvent(this, cloud, PublicConstants::kActionPostProcessNephogram);
		bindEvent(this, vector, PublicConstants::kActionPostProcessVector);
		bindEvent(this, display, PublicConstants::kActionPostProcessDisplayControl);

        auto* analysisPanel = cate->addPannel("查询分析");
        auto* probe = makeAction(this, ":/resources/menu/minimal/post-probe.svg", "拾取值");
        probe->setToolTip(QStringLiteral("显示物理量窗口，在图形中拾取结果数值"));
        addActionToPanel(analysisPanel, probe, 3);
        connect(probe, &QAction::triggered, this, [this]() {
            if (!m_dockManager) return;
            if (auto* dock = m_dockManager->findDockWidget(QStringLiteral("物理量"))) {
                dock->toggleView(true);
                dock->raise();
            } else {
                qWarning() << "[UI] 物理量窗口不存在：请检查 Base_PostProcessing 是否启动";
            }
        });
        const struct { const char* title; const char* tool; const char* icon; const char* hint; } analysisTools[] = {
            {"结果对比", "compare", "post-compare", "对比不同计算结果或优化方案"},
            {"坐标查询", "query", "post-query", "查看模型位置与坐标"},
        };
        for (const auto& tool : analysisTools) {
            auto* action = makeAction(this, QStringLiteral(":/resources/menu/minimal/")
                + QString::fromLatin1(tool.icon) + QStringLiteral(".svg"), QString::fromUtf8(tool.title));
            action->setToolTip(QString::fromUtf8(tool.hint));
            addActionToPanel(analysisPanel, action, 2);
            connect(action, &QAction::triggered, this, [key=QString::fromLatin1(tool.tool)] {
                EventManager::instance().sendEvent(QStringLiteral("post.tool.open"), {{QStringLiteral("tool"), key}});
            });
        }
        // Time-history, XY curve and derived-value commands were removed.
        // Result comparison and coordinate query remain available as dialogs.

        auto* fieldPanel = cate->addPannel("场处理");
        const struct { const char* title; const char* event; const char* icon; int size; } fieldTools[] = {
            {"流线", "post.streamline.create", "post-streamline", 3},
            {"切面", PublicConstants::kActionPostProcessSection, "post-slice", 3},
            {"切块", PublicConstants::kActionPostProcessDice, "post-block", 3},
            {"等值面", PublicConstants::kActionPostProcessIsosurface, "post-isosurface", 2},
            {"动画", PublicConstants::kActionPostProcessAnimation, "post-animation", 2},
        };
        for (const auto& tool : fieldTools) {
            auto* action = makeAction(this, QStringLiteral(":/resources/menu/minimal/")
                + QString::fromLatin1(tool.icon) + QStringLiteral(".svg"), QString::fromUtf8(tool.title));
            addActionToPanel(fieldPanel, action, tool.size);
            bindEvent(this, action, tool.event);
        }

        auto* exportPanel = cate->addPannel("输出");
        const struct { const char* title; const char* tool; const char* icon; } exports[] = {
            {"导出数据", "export", "post-export"},
            {"导出图片", "image", "post-image"},
            {"视图模板", "views", "post-views"},
        };
        for (const auto& tool : exports) {
            auto* action = makeAction(this, QStringLiteral(":/resources/menu/minimal/")
                + QString::fromLatin1(tool.icon) + QStringLiteral(".svg"), QString::fromUtf8(tool.title));
            addActionToPanel(exportPanel, action, 2);
            connect(action, &QAction::triggered, this, [key=QString::fromLatin1(tool.tool)] {
                EventManager::instance().sendEvent(QStringLiteral("post.tool.open"), {{QStringLiteral("tool"), key}});
            });
        }
        // Optimization results already have an entry in the Optimization ribbon
        // and are selectable through the normal result-source dropdown. Avoid
        // adding a third, visually duplicated shortcut here.
	}

    // The Window ribbon uses one direct icon action for each dock, not a popup
    // menu. Docks are registered later by plugins via addWidget(), so the
    // panels are kept and populated as registration happens.
    {
        auto* category = m_ribbon->addCategoryPage(QStringLiteral("窗口"));
        category->setObjectName(QStringLiteral("windowObj"));
        m_windowMainPanel = category->addPannel(QStringLiteral("常用窗口"));
        m_windowOtherPanel = category->addPannel(QStringLiteral("其他窗口"));

        auto* dialogs = category->addPannel(QStringLiteral("独立窗口"));
        struct DialogButton { const char* title; const char* tool; const char* icon; };
        const DialogButton dialogButtons[] = {
            {"结果对比", "compare", "window-compare"},
            {"坐标查询", "query", "window-query"},
        };
        for (const auto& item : dialogButtons)
        {
            const QString iconPath = QStringLiteral(":/resources/menu/minimal/")
                + QString::fromLatin1(item.icon) + QStringLiteral(".svg");
            auto* action = makeAction(this, iconPath, QString::fromUtf8(item.title));
            action->setToolTip(QStringLiteral("打开%1弹窗").arg(action->text()));
            addActionToPanel(dialogs, action, 3);
            connect(action, &QAction::triggered, this, [tool = QString::fromLatin1(item.tool)]() {
                EventManager::instance().sendEvent(QStringLiteral("post.tool.open"),
                    {{QStringLiteral("tool"), tool}});
            });
        }

        auto* layoutPanel = category->addPannel(QStringLiteral("布局"));
        auto* reset = makeAction(this, QStringLiteral(":/resources/menu/minimal/window-reset.svg"),
                                 QStringLiteral("恢复默认布局"));
        reset->setToolTip(QStringLiteral("恢复所有停靠窗口的默认位置与显示状态"));
        addActionToPanel(layoutPanel, reset, 3);
        connect(reset, &QAction::triggered, this, [this]() {
            if (m_dockManager && !m_defaultDockState.isEmpty())
            {
                m_dockManager->restoreState(m_defaultDockState);
                updateAllContainersTabStyle();
            }
        });
    }

	// // =========================
	// // 显示（视图）
	// // =========================
	// {
	//     auto* cate = m_ribbon->addCategoryPage("显示");
	//     cate->setObjectName("viewObj");

	//     auto* panel = cate->addPannel("显示");

	//     auto* actPX = makeAction(this, ":/resources/icon/view_right.png",
	//     "&+X"); auto* actNX = makeAction(this,
	//     ":/resources/icon/view_left.png",  "&-X"); auto* actPY =
	//     makeAction(this, ":/resources/icon/view_top.png",   "&+Y"); auto* actNY
	//     = makeAction(this, ":/resources/icon/view_bottom.png","&-Y"); auto*
	//     actPZ = makeAction(this, ":/resources/icon/view_front.png", "&+Z");
	//     auto* actNZ = makeAction(this, ":/resources/icon/view_back.png",
	//     "&-Z"); auto* actFit= makeAction(this, ":/resources/icon/autofit.png",
	//     "&重置相机"); auto* actLay= makeAction(this,
	//     ":/resources/icon/reset_default_setting.png", "&恢复默认布局");

	//     addActionToPanel(panel, actPX, 2);
	//     addActionToPanel(panel, actNX, 2);
	//     addActionToPanel(panel, actPY, 2);
	//     addActionToPanel(panel, actNY, 2);
	//     addActionToPanel(panel, actPZ, 2);
	//     addActionToPanel(panel, actNZ, 2);
	//     addActionToPanel(panel, actFit,3);
	//     addActionToPanel(panel, actLay,3);

	//     bindEvent(this, actPX, PublicConstants::kActionViewPosX);
	//     bindEvent(this, actNX, PublicConstants::kActionViewNegX);
	//     bindEvent(this, actPY, PublicConstants::kActionViewPosY);
	//     bindEvent(this, actNY, PublicConstants::kActionViewNegY);
	//     bindEvent(this, actPZ, PublicConstants::kActionViewPosZ);
	//     bindEvent(this, actNZ, PublicConstants::kActionViewNegZ);
	//     bindEvent(this, actFit, PublicConstants::kActionViewResetCamera);

	//     connect(actLay, &QAction::triggered, this, [this]() {
	//         if (m_dockManager && !m_defaultDockState.isEmpty())
	//             m_dockManager->restoreState(m_defaultDockState);
	//         EventManager::instance().sendEvent(PublicConstants::kActionViewResetLayout);
	//     });

	//     // checkbox：标尺/光照
	//     auto* staff = new SARibbonCheckBox(this);
	//     staff->setText("标尺显示");
	//     staff->setChecked(true);
	//     panel->addSmallWidget(staff);
	//     connect(staff, &QCheckBox::toggled, this, [](bool on) {
	//         QVariantMap data; data["checked"] = on;
	//         EventManager::instance().sendEvent(PublicConstants::kActionViewToggleStaff,
	//         data);
	//     });

	//     auto* light = new SARibbonCheckBox(this);
	//     light->setText("光照");
	//     light->setChecked(false);
	//     panel->addSmallWidget(light);
	//     connect(light, &QCheckBox::toggled, this, [](bool on) {
	//         QVariantMap data; data["checked"] = on;
	//         EventManager::instance().sendEvent(PublicConstants::kActionViewToggleLight,
	//         data);
	//     });

	//     // 透明度 slider + label
	//     auto* container = new QWidget(this);
	//     auto* lay = new QHBoxLayout(container);
	//     lay->setContentsMargins(0,0,0,0);e
	//     lay->setSpacing(5);

	//     auto* lbl = new QLabel("透明度:", container);
	//     auto* slider = new QSlider(Qt::Horizontal, container);
	//     slider->setRange(1, 100);
	//     slider->setValue(100);
	//     slider->setFixedWidth(120);
	//     auto* val = new QLabel("100", container);
	//     val->setFixedWidth(40);

	//     lay->addWidget(lbl);
	//     lay->addWidget(slider);
	//     lay->addWidget(val);

	//     panel->addWidget(container, SARibbonPannelItem::Small);

	//     connect(slider, &QSlider::valueChanged, this, [val](int v) {
	//         val->setText(QString::number(v));
	//         QVariantMap data; data["value"] = v;
	//         EventManager::instance().sendEvent(PublicConstants::kActionViewSetTransparency,
	//         data);
	//     });

	//     // 主题下拉
	//     auto* groupWidget = new SARibbonButtonGroupWidget(panel);
	//     groupWidget->setMinimumWidth(170);
	//     groupWidget->setContentsMargins(0, 0, 0, 0);
	//     groupWidget->setWindowTitle("颜色主题");

	//     auto* tlabel = new QLabel(groupWidget);
	//     tlabel->setText("颜色主题");
	//     groupWidget->addWidget(tlabel);

	//     auto* combo = new SARibbonComboBox(groupWidget);
	//     combo->addItems(QStringList() << "亮色主题" << "暗色主题");
	//     combo->setMinimumWidth(100);
	//     groupWidget->addWidget(combo);

	//     panel->addWidget(groupWidget, SARibbonPannelItem::Large);

	//     connect(combo, &QComboBox::currentTextChanged, this, [](const QString&
	//     text) {
	//         QVariantMap data; data["theme"] = text;
	//         EventManager::instance().sendEvent(PublicConstants::kActionViewSetTheme,
	//         data);
	//     });
	// }

	// // =========================
	// // 代理模型（你已有常量）
	// // =========================
	// {
	//     auto* cate = m_ribbon->addCategoryPage("代理模型");
	//     cate->setObjectName("modelObj");

	//     auto* panel = cate->addPannel("代理模型");
	//     auto* actSampling = makeAction(this,
	//     ":/resources/menu/DataSampling.png", "&数据采样");

	//     auto* menu = new SARibbonMenu(this);
	//     auto* actOrtho = makeAction(this,
	//     ":/resources/menu/OrthogonalSampling.png", "&正交采样"); auto* actLatin
	//     = makeAction(this, ":/resources/menu/LatinHypercubeSampling.png",
	//     "&拉丁超立方采样"); menu->addAction(actOrtho);
	//     menu->addAction(actLatin);

	//     actSampling->setMenu(menu);
	//     addActionToPanel(panel, actSampling, 3);

	//     bindEvent(this, actOrtho,
	//     PublicConstants::kActionSurrogateModelOrthogonal); bindEvent(this,
	//     actLatin, PublicConstants::kActionSurrogateModelLatin);

	//     auto* actEval = makeAction(this,
	//     ":/resources/menu/DatasetEvaluation.png", "&数据集评估"); auto* actDnn
	//     = makeAction(this, ":/resources/menu/DNN.png", "&DNN"); auto* actPod  =
	//     makeAction(this, ":/resources/menu/POD.png", "&POD");
	//     addActionToPanel(panel, actEval, 3);
	//     addActionToPanel(panel, actDnn,  2);
	//     addActionToPanel(panel, actPod,  2);

	//     bindEvent(this, actEval,
	//     PublicConstants::kActionSurrogateModelDataEvaluation); bindEvent(this,
	//     actDnn,  PublicConstants::kActionSurrogateModelDnn); bindEvent(this,
	//     actPod,  PublicConstants::kActionSurrogateModelPod);
	// }
}


void UiFrame::activateRibbonCategory(const QString& objectName)
{
    if (!m_ribbon) return;
    if (auto* category = m_ribbon->categoryByObjectName(objectName))
        m_ribbon->raiseCategory(category);
}
