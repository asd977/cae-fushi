#pragma once

#include <PluginInterface.h>
#include <QObject>

class MaterialManager;

class MaterialManagerActivator : public QObject, public PluginInterface
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PluginInterface_iid)
    Q_INTERFACES(PluginInterface)

public:
    MaterialManagerActivator() = default;
    ~MaterialManagerActivator() override = default;

    QString pluginName() const override { return QStringLiteral("MaterialManager"); }
    void start() override;
    void stop() override;

private:
    MaterialManager* m_manager = nullptr;
};
