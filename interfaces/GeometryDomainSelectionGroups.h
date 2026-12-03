#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>

// User selections reference original CAD objects, never mesh/partition numbers.
// A selection group does not imply a Boolean union or a solver Region.
namespace GeometryDomainSelectionGroups {
inline constexpr char ChangedEvent[] = "geometry.domainSelectionGroupsChanged";
inline QMap<QString, QJsonObject> byMember(const QJsonArray& groups)
{
    QMap<QString, QJsonObject> result;
    for (const auto& value : groups) {
        const auto group = value.toObject();
        for (const auto& member : group.value("members").toArray())
            result.insert(member.toString(), group);
    }
    return result;
}
}
