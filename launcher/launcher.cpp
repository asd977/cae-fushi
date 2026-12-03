#include <EventManager.h>
#include <PluginInterface.h>
#include <ViewportOpenGL.h>
#include <PublicConstants.h>
#include <StyleManager.h>
#include <UserUiSettings.h>

#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QDebug>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QGroupBox>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPluginLoader>
#include <QProxyStyle>
#include <QSettings>
#include <QStyleOption>
#include <QSurfaceFormat>
#include <QtGlobal>

void onAppAboutToQuit()
{
    EventManager::instance().sendEvent(PublicConstants::kEventQuitApp);
}

class NeutralCheckStyle final : public QProxyStyle
{
  public:
    NeutralCheckStyle() : QProxyStyle(nullptr) {}

    void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
                       const QWidget* widget = nullptr) const override
    {
        if (!option || !painter)
        {
            QProxyStyle::drawPrimitive(element, option, painter, widget);
            return;
        }

        const bool isCheck =
            element == PE_IndicatorCheckBox || element == PE_IndicatorItemViewItemCheck;
        const bool isRadio = element == PE_IndicatorRadioButton;
        if (!isCheck && !isRadio)
        {
            QProxyStyle::drawPrimitive(element, option, painter, widget);
            return;
        }

        const bool enabled = option->state.testFlag(State_Enabled);
        const bool hovered = option->state.testFlag(State_MouseOver);
        const bool pressed = option->state.testFlag(State_Sunken);
        const bool checked = option->state.testFlag(State_On);
        const bool partial = option->state.testFlag(State_NoChange);
        const QString theme =
            qApp ? qApp->property("uiTheme").toString().trimmed().toLower() : QString();

        QColor borderColor;
        QColor fillColor;
        QColor markColor;
        if (theme == QStringLiteral("dark"))
        {
            borderColor = !enabled   ? QColor(QStringLiteral("#4b535c"))
                          : hovered ? QColor(QStringLiteral("#91a0ad"))
                                    : QColor(QStringLiteral("#6f7a84"));
            fillColor = !enabled   ? QColor(QStringLiteral("#252a30"))
                        : pressed ? QColor(QStringLiteral("#353d45"))
                                  : QColor(QStringLiteral("#22272d"));
            markColor = enabled ? QColor(QStringLiteral("#79b4dc"))
                                : QColor(QStringLiteral("#737e87"));
        }
        else if (theme == QStringLiteral("blue"))
        {
            borderColor = !enabled   ? QColor(QStringLiteral("#afc4d2"))
                          : hovered ? QColor(QStringLiteral("#3f82b2"))
                                    : QColor(QStringLiteral("#739bb7"));
            fillColor = !enabled   ? QColor(QStringLiteral("#e8f1f6"))
                        : pressed ? QColor(QStringLiteral("#d2e5f2"))
                                  : QColor(QStringLiteral("#ffffff"));
            markColor = enabled ? QColor(QStringLiteral("#2878b0"))
                                : QColor(QStringLiteral("#9aaab6"));
        }
        else
        {
            borderColor = !enabled   ? QColor(QStringLiteral("#c5cbd0"))
                          : hovered ? QColor(QStringLiteral("#66727a"))
                                    : QColor(QStringLiteral("#8b959c"));
            fillColor = !enabled   ? QColor(QStringLiteral("#f2f4f5"))
                        : pressed ? QColor(QStringLiteral("#eef1f2"))
                                  : QColor(QStringLiteral("#ffffff"));
            markColor = enabled ? QColor(QStringLiteral("#30383d"))
                                : QColor(QStringLiteral("#9ea6ab"));
        }

        const int preferredSide = isRadio ? 15 : 16;
        const int side = qMin(preferredSide, qMin(option->rect.width(), option->rect.height()));
        QRect indicatorRect(0, 0, side, side);
        indicatorRect.moveCenter(option->rect.center());
        const QRectF outerRect = QRectF(indicatorRect).adjusted(0.65, 0.65, -0.65, -0.65);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(QPen(borderColor, 1.15));
        painter->setBrush(fillColor);

        if (isRadio)
        {
            painter->drawEllipse(outerRect);
            if (checked)
            {
                const qreal dotSide = qMax<qreal>(5.0, side * 0.42);
                QRectF dotRect(0.0, 0.0, dotSide, dotSide);
                dotRect.moveCenter(outerRect.center());
                painter->setPen(Qt::NoPen);
                painter->setBrush(markColor);
                painter->drawEllipse(dotRect);
            }
        }
        else
        {
            painter->drawRoundedRect(outerRect, 3.0, 3.0);
            if (checked)
            {
                const qreal x = indicatorRect.left();
                const qreal y = indicatorRect.top();
                QPainterPath checkPath;
                checkPath.moveTo(x + side * 0.22, y + side * 0.52);
                checkPath.lineTo(x + side * 0.43, y + side * 0.72);
                checkPath.lineTo(x + side * 0.79, y + side * 0.30);
                painter->setPen(
                    QPen(markColor, 1.65, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter->setBrush(Qt::NoBrush);
                painter->drawPath(checkPath);
            }
            else if (partial)
            {
                painter->setPen(QPen(markColor, 1.8, Qt::SolidLine, Qt::RoundCap));
                painter->drawLine(QPointF(indicatorRect.left() + side * 0.25,
                                          indicatorRect.top() + side * 0.50),
                                  QPointF(indicatorRect.left() + side * 0.75,
                                          indicatorRect.top() + side * 0.50));
            }
        }

        painter->restore();
    }

    int pixelMetric(PixelMetric metric, const QStyleOption* option = nullptr,
                    const QWidget* widget = nullptr) const override
    {
        if (metric == PM_IndicatorWidth || metric == PM_IndicatorHeight)
        {
            if (qobject_cast<const QGroupBox*>(widget))
                return 14;
            return 16;
        }
        if (metric == PM_ExclusiveIndicatorWidth || metric == PM_ExclusiveIndicatorHeight)
            return 15;
        return QProxyStyle::pixelMetric(metric, option, widget);
    }
};

class ComboBoxWheelGuard final : public QObject
{
  protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event && event->type() == QEvent::Wheel && qobject_cast<QComboBox*>(watched))
            return true;
        return QObject::eventFilter(watched, event);
    }
};

int main(int argc, char** argv)
{
    ViewportOpenGL::initializeApplication();
    QApplication app(argc, argv);

    app.setWindowIcon(QIcon(QStringLiteral(":/resources/tmsr.svg")));
    app.setStyle(new NeutralCheckStyle);
    ComboBoxWheelGuard comboBoxWheelGuard;
    app.installEventFilter(&comboBoxWheelGuard);
    // Keep the existing settings namespace so the user's projects and saved
    // dock layout survive the product/executable rename.
    app.setApplicationName(QStringLiteral("ElectroCorrCAE"));
    app.setApplicationDisplayName(QStringLiteral("电化学腐蚀仿真软件"));
    app.setOrganizationName(QStringLiteral("POWERCHINA"));

    const QString exePath = QCoreApplication::applicationDirPath();
    if (QFileInfo::exists(exePath + QStringLiteral("/portable.ini"))) {
        QDir().mkpath(exePath + QStringLiteral("/settings"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, exePath + QStringLiteral("/settings"));
    }
    QSettings uiSettings(UserUiSettings::filePath(), QSettings::IniFormat);
    const QString initialTheme =
        uiSettings.value(QStringLiteral("General/uiTheme"), QStringLiteral("light")).toString();
    StyleManager::applyTheme(app, initialTheme);

    QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, &onAppAboutToQuit);

    QString pluginDirPath = QDir::cleanPath(exePath) + "/plugins";
    qDebug() << "pluginDirPath " << pluginDirPath;
    QDir pluginDir(pluginDirPath);
    if (!pluginDir.exists())
    {
        qDebug() << "Plugin directory does not exist:" << pluginDirPath;
        return -1;
    }

    QMap<QString, PluginInterface*> loadedPlugins;

    QStringList pluginFiles = pluginDir.entryList(QStringList() << "*.dll" << "*.so", QDir::Files);
    for (const QString& fileName : pluginFiles)
    {
        QString pluginPath = pluginDir.absoluteFilePath(fileName);
        QPluginLoader* loader = new QPluginLoader(pluginPath);
        if (!loader->load())
        {
            qDebug() << "Failed to load plugin" << fileName << ":" << loader->errorString();
            delete loader;
            continue;
        }

        QObject* plugin = loader->instance();
        if (!plugin)
        {
            qDebug() << "Failed to get instance for" << fileName << ":" << loader->errorString();
            delete loader;
            continue;
        }

        PluginInterface* pluginInterface = qobject_cast<PluginInterface*>(plugin);
        if (pluginInterface)
        {
            QString name = pluginInterface->pluginName();
            loadedPlugins[name] = pluginInterface;
            qDebug() << "Loaded plugin:" << name;
        }
        else
        {
            qDebug() << "Plugin" << fileName << "does not implement PluginInterface";
            delete loader;
        }
    }

    QStringList runOrder = {"UiFrame",
                            "Visualization",
                            "ProjectManager",
                            "Output",
                            "Geometry",
                            "MeshModuleController",
                            "MaterialManager",
                            "PhysicalField",
                            "Solver",
                            "PostProcessing"};

    for (const QString& name : runOrder)
    {
        if (loadedPlugins.contains(name))
        {
            qDebug() << "Starting plugin:" << name;
            loadedPlugins[name]->start();
        }
        else
        {
            qWarning() << "Plugin with name" << name << "not found!";
        }
    }

    // Extension plugins are loaded after the platform services they consume.
    for (auto it = loadedPlugins.constBegin(); it != loadedPlugins.constEnd(); ++it)
    {
        if (it.key().startsWith(QStringLiteral("Ext")) && !runOrder.contains(it.key()))
        {
            qDebug() << "Starting ext plugin:" << it.key();
            it.value()->start();
        }
    }

    EventManager::instance().sendEvent(PublicConstants::kEventLoadComplete);
    return app.exec();
}
