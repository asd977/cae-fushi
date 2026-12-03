#pragma once

#include "PostResultAutoPrepare.h"
#include "OptimizationFieldResults.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <optional>

namespace OptimizationResultCatalog {
inline std::optional<double> singleObjectiveScore(const QJsonObject& record,
                                                  const QJsonObject& config)
{
    if (config.value(QStringLiteral("mode")) == QStringLiteral("moga"))
        return std::nullopt;
    const auto metrics = record.value(QStringLiteral("metrics")).toObject();
    const auto objective = metrics.value(config.value(QStringLiteral("objective")).toString());
    if (!objective.isDouble() || !std::isfinite(objective.toDouble()))
        return std::nullopt;
    if (config.value(QStringLiteral("constraintEnabled")).toBool()) {
        const auto constraint = metrics.value(config.value(QStringLiteral("constraint")).toString());
        const double limit = config.value(QStringLiteral("limit")).toDouble();
        const bool greater = config.value(QStringLiteral("relation")) == QStringLiteral("ge");
        if (!constraint.isDouble() || !std::isfinite(constraint.toDouble()) ||
            (greater ? constraint.toDouble() < limit : constraint.toDouble() > limit))
            return std::nullopt;
    }
    return config.value(QStringLiteral("maximize")).toBool()
        ? -objective.toDouble() : objective.toDouble();
}

// Start with the preferred evaluation in the latest task with usable data.
// Only callers offering an evaluation selector need the remaining sources.
inline QVector<PostResultAutoPrepare::ResultGroup> latestOptimizationGroups(
    const QDir& project, bool includeEvaluations = false)
{
    QVector<PostResultAutoPrepare::ResultGroup> found;
    QFile configFile(project.filePath(QStringLiteral("optimization.json")));
    if (!configFile.open(QIODevice::ReadOnly)) return found;
    const QJsonDocument document = QJsonDocument::fromJson(configFile.readAll());
    if (!document.isObject()) return found;
    const QJsonObject config = document.object();
    QJsonArray schemes = config.value(QStringLiteral("profiles")).toArray();
    if (schemes.isEmpty())
        schemes.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("default")},
                                   {QStringLiteral("name"), QStringLiteral("默认方案")},
                                   {QStringLiteral("lastStudy"), config.value(QStringLiteral("lastStudy"))}});
    const QString runsRoot = QFileInfo(project.filePath(QStringLiteral("optimization/runs")))
                                 .canonicalFilePath();
    if (runsRoot.isEmpty()) return found;
    auto within = [](const QString& root, const QString& path) {
        return !root.isEmpty() && !path.isEmpty() &&
            QDir::fromNativeSeparators(path).startsWith(
                QDir::fromNativeSeparators(root) + QLatin1Char('/'), Qt::CaseInsensitive);
    };
    auto readObject = [](const QString& filename) {
        QFile f(filename);
        if (!f.open(QIODevice::ReadOnly)) return QJsonObject{};
        const auto json = QJsonDocument::fromJson(f.readAll());
        return json.isObject() ? json.object() : QJsonObject{};
    };
    for (const QJsonValue& value : schemes)
    {
        const QJsonObject scheme = value.toObject();
        const QString profileId = scheme.value(QStringLiteral("id")).toString();
        static const QRegularExpression safeProfileId(QStringLiteral("^[A-Za-z0-9_-]{1,80}$"));
        if (!safeProfileId.match(profileId).hasMatch()) continue;
        const QString label = scheme.value(QStringLiteral("name"))
            .toString(QStringLiteral("优化方案"));
        QString requestedStudy = scheme.value(QStringLiteral("lastStudy")).toString();
        if (!requestedStudy.isEmpty() && !QDir::isAbsolutePath(requestedStudy))
            requestedStudy = project.filePath(requestedStudy);
        auto validStudy = [&](const QString& path) {
            return within(runsRoot, path) &&
                QFileInfo::exists(QDir(path).filePath(QStringLiteral("study.json")));
        };
        QStringList studyCandidates;
        auto appendStudy = [&](const QString& path) {
            const QString study = QFileInfo(path).canonicalFilePath();
            if (validStudy(study) && !studyCandidates.contains(study))
                studyCandidates.push_back(study);
        };
        appendStudy(requestedStudy);
        // Moved projects may still contain an absolute lastStudy from the old
        // machine. Try the exact task name under this profile first.
        const QString taskName = QFileInfo(requestedStudy).fileName();
        if (!taskName.isEmpty())
            appendStudy(QDir(runsRoot).filePath(profileId + QLatin1Char('/') + taskName));
        // If the latest run is stopped or has no saved field, fall back to the
        // most recent prior run that actually contains cloud data.
        const QDir profileHome(QDir(runsRoot).filePath(profileId));
        for (const QFileInfo& candidate : profileHome.entryInfoList(
                 QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Time))
            appendStudy(candidate.absoluteFilePath());

        for (const QString& study : studyCandidates)
        {
            const QString casesRoot = QFileInfo(QDir(study).filePath(QStringLiteral("cases")))
                                          .canonicalFilePath();
            if (casesRoot.isEmpty()) continue;
            const auto studyConfig = readObject(QDir(study).filePath(QStringLiteral("study.json")))
                .value(QStringLiteral("config")).toObject();
            const QDir records(QDir(study).filePath(QStringLiteral("evaluations")));
            struct Evaluation {
                int number;
                QDateTime updated;
                QJsonObject record;
                std::optional<double> score;
            };
            QVector<Evaluation> evaluations;
            int number = 0;
            for (const QFileInfo& entry : records.entryInfoList(
                     {QStringLiteral("*.json")}, QDir::Files | QDir::NoSymLinks, QDir::Name))
            {
                ++number; // Match the row number in the optimization results table.
                const QJsonObject record = readObject(entry.absoluteFilePath());
                if (record.value(QStringLiteral("status")) != QStringLiteral("completed") ||
                    record.value(QStringLiteral("fieldResults")) == QStringLiteral("removed"))
                    continue;
                evaluations.push_back({number, entry.lastModified(), record,
                                       singleObjectiveScore(record, studyConfig)});
            }
            std::stable_sort(evaluations.begin(), evaluations.end(), [](const auto& a, const auto& b) {
                if (a.score && b.score) return *a.score < *b.score;
                if (a.score.has_value() != b.score.has_value()) return a.score.has_value();
                return a.updated > b.updated;
            });

            QVector<PostResultAutoPrepare::ResultGroup> taskGroups;
            for (const auto& evaluation : evaluations)
            {
                const auto& record = evaluation.record;
                QString candidatePath = record.value(QStringLiteral("relativeDirectory")).toString();
                if (candidatePath.isEmpty()) candidatePath = record.value(QStringLiteral("directory")).toString();
                if (!QDir::isAbsolutePath(candidatePath)) candidatePath = QDir(study).filePath(candidatePath);
                QString casePath = QFileInfo(candidatePath).canonicalFilePath();
                // Recover old absolute paths only by the basename in this study.
                if (!within(casesRoot, casePath)) {
                    const QString oldName = QFileInfo(candidatePath).fileName();
                    if (oldName.startsWith(QStringLiteral("eval-")) &&
                        oldName == QFileInfo(oldName).fileName())
                        casePath = QFileInfo(QDir(casesRoot).filePath(oldName)).canonicalFilePath();
                }
                if (!within(casesRoot, casePath) ||
                    !QFileInfo::exists(QDir(casePath).filePath(QStringLiteral("case.yaml"))))
                    continue;
                const QString source = OptimizationFieldResults::sourceDirectory(
                    casePath, QStringLiteral("T"));
                if (source.isEmpty()) continue;
                PostResultAutoPrepare::ResultGroup group;
                group.sourcePath = source;
                group.analysisKey = QStringLiteral("optimization:") + profileId;
                group.analysisName = QStringLiteral("优化 · ") + label;
                if (includeEvaluations) {
                    group.stageName = QStringLiteral("评价 %1").arg(evaluation.number);
                    if (taskGroups.isEmpty())
                        group.stageName.prepend(evaluation.score
                            ? QStringLiteral("最优可用 · ") : QStringLiteral("最近可用 · "));
                    const auto metrics = record.value(QStringLiteral("metrics")).toObject();
                    const auto temperature = metrics.value(QStringLiteral("T_max"));
                    if (temperature.isDouble())
                        group.stageName += QStringLiteral(" · 最高温度 %1 K").arg(temperature.toDouble(), 0, 'g', 7);
                    const auto pressureDrop = metrics.value(QStringLiteral("p_drop"));
                    if (pressureDrop.isDouble())
                        group.stageName += QStringLiteral(" · 压差 %1").arg(pressureDrop.toDouble(), 0, 'g', 6);
                } else {
                    group.stageName = evaluation.score ? QStringLiteral("最优可用结果")
                                                       : QStringLiteral("最近可用结果");
                }
                group.displayName = group.analysisName + QStringLiteral(" - ") + group.stageName;
                group.order = evaluation.number;
                taskGroups.push_back(group);
                if (!includeEvaluations)
                    break;
            }
            if (taskGroups.isEmpty()) continue;
            std::sort(taskGroups.begin()+1, taskGroups.end(), [](const auto& a, const auto& b) {
                return a.order < b.order;
            });
            for (auto& group : taskGroups) {
                group.order = found.size();
                found.push_back(group);
            }
            break;
        }
    }
    return found;
}

} // namespace OptimizationResultCatalog
