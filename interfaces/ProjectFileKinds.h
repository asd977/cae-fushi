#pragma once
#include <QDir>
#include <QRegularExpression>
#include <QStringList>

namespace ProjectFileKinds {
// Reports and repair backups are records of past operations, not project inputs.
// In particular, their "file" fields may contain JSON object IDs, not filenames.
inline bool archiveHistoryPath(const QString& relative){
    const auto parts=QDir::fromNativeSeparators(relative).split('/',Qt::SkipEmptyParts);
    for(const auto& value:parts){
        const auto part=value.toLower();
        if(QStringList{"验证","validation","quality-report","backups","backup",".git",".meshing-cache","display-cache"}.contains(part)
           ||part.startsWith(QStringLiteral("修复备份_")))return true;
    }
    const auto name=parts.value(parts.size()-1).toLower();
    static const QRegularExpression record(QStringLiteral("^工程.*记录[_-].*\\.json$"));
    // QSaveFile leaves a six-character temporary suffix if saving is interrupted.
    // Such files are not authoritative project inputs and can be very large.
    static const QRegularExpression atomicTemp(QStringLiteral("\\.(?:json|xml)\\.[a-z0-9]{6}$"));
    return record.match(name).hasMatch()||atomicTemp.match(name).hasMatch()||name=="mesh-variant.json"
        ||name.startsWith("platform-result-")||name.startsWith("solve-summary-")
        ||name.endsWith(".bak")||name.endsWith(".tmp")
        ||name.contains(".importing-")||name.contains(".tmsr-package-");
}
inline bool resultPath(const QString& relative,bool caseRelative=false){
    const auto parts=QDir::fromNativeSeparators(relative).split('/',Qt::SkipEmptyParts);
    static const QRegularExpression time(QStringLiteral("^[+-]?(?:\\d+(?:\\.\\d*)?|\\.\\d+)(?:[eE][+-]?\\d+)?$"));
    static const QRegularExpression processor(QStringLiteral("^processor\\d+$"));
    for(int i=0;i<parts.size();++i){const auto part=parts[i].toLower();
        if(QStringList{"vtk","results","result","postprocessing","post-processing","logs","log","后处理结果"}.contains(part)||processor.match(part).hasMatch())return true;
        if(part.startsWith("log.")||part.endsWith(".log")||part=="residuals"||part=="post_processing")return true;
        const bool atCaseRoot=caseRelative?i==0:(i==2&&parts.value(0).compare("tmsr_ext",Qt::CaseInsensitive)==0);
        if(atCaseRoot&&time.match(part).hasMatch()&&part.toDouble()!=0.0)return true;
    }
    return false;
}
inline bool archiveExcludedPath(const QString& relative,bool includeResults){
    return archiveHistoryPath(relative)||(!includeResults&&resultPath(relative));
}
}
