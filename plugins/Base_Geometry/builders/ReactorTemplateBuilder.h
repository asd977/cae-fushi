#pragma once

#include <QString>
#include <CadTypes.h>

class ReactorTemplateBuilder
{
public:
    static bool recreateSingleChannel(const QString& uuid, const QString& name,
                                      const SingleChannelParameters& parameters);
    static bool recreateChannelArray(const QString& uuid, const QString& name,
                                     const ChannelArrayParameters& parameters);
    static bool recreateFuelBundle(const QString& uuid, const QString& name,
                                   const FuelBundleParameters& parameters);
    static bool recreateCoreThermalDomain(const QString& uuid, const QString& name,
                                          const CoreThermalDomainParameters& parameters);
};
