#pragma once
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>

namespace FlowInputSnapshot
{
inline QString digest(QJsonObject settings, const QJsonObject& physicalProject,
                      QJsonObject material, const QString& meshId)
{
    for (const auto& key : {"thorswan_install_dir", "output_directory", "openfoam_case_directory", "thorswan_case_directory"})
        settings.remove(key);
    QJsonArray boundaries;
    for (const auto& value : physicalProject.value("pages").toArray()) {
        auto page = value.toObject();
        for (const auto& key : {"uuid", "title", "display_name"}) page.remove(key);
        // Reopening a pre-mesh page can fill its runtime mesh token. CAD-bound
        // selections resolve by geometry identity, so that bookkeeping is not
        // a changed simulation input. Keep tokens for unbound imported patches.
        auto bindings = page.value("geometry_bindings").toObject();
        const auto selections = page.value("boundary_phys_ids").toArray();
        bool allGeometryBound = !selections.isEmpty();
        for (const auto& selection : selections) {
            const auto key = QString::number(selection.toInt());
            if (bindings.value(key).toArray().isEmpty()) allGeometryBound = false;
            else bindings.remove(QStringLiteral("mesh_id:%1").arg(selection.toInt()));
        }
        if (allGeometryBound) page.remove("mesh_id");
        if (page.contains("geometry_bindings")) page["geometry_bindings"] = bindings;
        boundaries.append(page);
    }
    for (const auto& key : {"id", "source", "source_id", "source_hash", "source_entry"}) material.remove(key);
    auto entry = material.value("entry").toObject();
    entry.remove("displayName");
    material["entry"] = entry;
    const QJsonObject input{{"settings", settings}, {"boundaries", boundaries}, {"material", material}, {"mesh_id", meshId}};
    return QString::fromLatin1(QCryptographicHash::hash(
        QJsonDocument(input).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256).toHex());
}
}
