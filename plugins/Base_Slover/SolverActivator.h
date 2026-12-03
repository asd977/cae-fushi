#pragma once

#include <PluginInterface.h>
#include <QObject>

class Solver;

class SolverActivator : public QObject, public PluginInterface
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PluginInterface_iid)
    Q_INTERFACES(PluginInterface)

public:
    SolverActivator() = default;
    ~SolverActivator() override = default;

    QString pluginName() const override { return QStringLiteral("Solver"); }
    void start() override;
    void stop() override;

private:
    Solver* m_solver = nullptr;
};
