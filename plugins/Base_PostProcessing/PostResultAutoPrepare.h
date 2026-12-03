#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace PostResultAutoPrepare
{
struct ResultFile
{
    QString displayName;
    QString filePath;
    QString kind;
    QString format;

    // 序列结果元数据。静态结果的 frameKey 为空。
    QString frameKey;
    QString frameLabel;
    double frameValue = 0.0;
    QString frameUnit;
    int frameOrder = -1;
};

struct ResultFrame
{
    QString key;
    QString displayName;
    double value = 0.0;
    QString unit;
    int order = -1;
};

struct ResultGroup
{
    QString displayName;
    QString sourcePath;
    QString analysisKey;
    QString analysisName;
    QString stageName;
    QString regionName;
    QString regionType;
    int order = 0;
};

struct PreparedResultSummary
{
    int groupCount = 0;
    bool hasRegularResults = false;
    QStringList resultTypes;
    QStringList resultConditions;
};

QStringList defaultResultDirectories();
QStringList discoverResultDirectories(const QString& projectDir);
QString firstResultDirectory(const QString& projectDir);
QString resultGroupDisplayName(const QString& projectDir, const QString& sourceDir);
QVector<ResultGroup> resultGroups(const QString& projectDir, bool includeOptimizationEvaluations = false);
QString preparedDirectory(const QString& projectDir, const QString& sourceDir);
bool prepareDirectory(const QString& projectDir, const QString& sourceDir);
bool prepareResultRoot(const QString& projectDir, const QString& resultRoot);
bool prepareProject(const QString& projectDir);
PreparedResultSummary preparedResultSummary(const QString& projectDir, const QString& resultRoot);
QVector<ResultFile> resultFiles(const QString& projectDir, const QString& sourceDir,
                                bool includeVtu = true);
QVector<ResultFrame> resultFrames(const QString& projectDir, const QString& sourceDir,
                                  bool includeVtu = true);
QVector<ResultFile> resultFilesForFrame(const QString& projectDir, const QString& sourceDir,
                                        const QString& frameKey,
                                        bool includeVtu = true);
}
