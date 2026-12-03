#pragma once

#include <PluginInterface.h>
#include <QObject>

class PhysicalField;

class PhysicalFieldActivator : public QObject, public PluginInterface
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PluginInterface_iid)
    Q_INTERFACES(PluginInterface)

public:
    PhysicalFieldActivator() = default;
    ~PhysicalFieldActivator() override = default;

    QString pluginName() const override { return QStringLiteral("PhysicalField"); }
    void start() override;
    void stop() override;

private:
    PhysicalField* m_field = nullptr;
};
