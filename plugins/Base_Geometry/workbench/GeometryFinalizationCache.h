#pragma once

// Project-owned snapshot of the source BREP and its OCC Partition result.
// We keep the original UI ID map: only the Mesh face candidate list coalesces
// *exact* aliases, never side-specific material or physical-field references.

#include <mesh/SmeshShapeIndexMap.h>
#include <mesh/MeshWorkingPaths.h>
#include <PublicConstants.h>
#include <PublicVariables.h>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QStringList>

namespace GeometryFinalizationCache {

inline QString sourceDir() { return MeshWorkingPaths::dataDir(); }
inline QString cacheDir() {
    const QString project = PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();
    return project.isEmpty() ? QString() : QDir(project).filePath(QStringLiteral("geometry-finalization"));
}
inline QString sourceBase() { return QDir(sourceDir()).filePath(QStringLiteral("ExportedModel.brep")); }
inline QString preparedBase() { return sourceBase() + QStringLiteral(".finalized.brep"); }
inline QStringList fileNames() { return {
    QStringLiteral("ExportedModel.brep"),
    QStringLiteral("ExportedModel.brep.shape-index.json"),
    QStringLiteral("ExportedModel.brep.finalized.brep"),
    QStringLiteral("ExportedModel.brep.finalized.brep.topology-map.json")
}; }
inline bool json(const QString& path, QJsonObject* obj) {
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly)) return false;
    const QJsonDocument doc = QJsonDocument::fromJson(input.readAll());
    if (!doc.isObject()) return false;
    *obj = doc.object();
    return true;
}
inline bool writeJson(const QString& path, const QJsonObject& obj) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    const QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    if (file.write(bytes) != bytes.size()) return false;
    return file.commit();
}
inline bool copyAtomic(const QString& src, const QString& dst) {
    QFile in(src);
    if (!in.open(QIODevice::ReadOnly)) return false;
    QSaveFile out(dst);
    if (!out.open(QIODevice::WriteOnly)) return false;
    while (!in.atEnd()) {
        const QByteArray chunk = in.read(65536);
        if (chunk.isEmpty() && in.error() != QFile::NoError) return false;
        if (out.write(chunk) != chunk.size()) return false;
    }
    return out.commit();
}
// Reuse project-owned files directly. CAD edits invalidate their marker rather
// than serializing/hashing every shape and every cache file on project open.
inline QString& restoredDirectory() { static QString value; return value; }
inline bool hasSnapshotFiles(const QString& directory) {
    const auto names = fileNames();
    for (int i=0;i<4;++i) {
        const QFileInfo file(QDir(directory).filePath(names[i]));
        if (!file.isFile() || file.size()==0) return false;
    }
    return true;
}
inline void invalidate() {
    restoredDirectory().clear();
    const QString directory=cacheDir();
    if (!directory.isEmpty()) QFile::remove(QDir(directory).filePath(QStringLiteral("cache.json")));
}
inline void resetRuntime() { restoredDirectory().clear(); }
inline bool persist(const QStringList& activeUuids) {
    Q_UNUSED(activeUuids);
    const QString directory=cacheDir();
    if (directory.isEmpty() || !hasSnapshotFiles(sourceDir()) || !QDir().mkpath(directory)) return false;
    const auto names=fileNames();
    for (int i=0;i<names.size();++i) {
        const QString src=QDir(sourceDir()).filePath(names[i]);
        if (!copyAtomic(src,QDir(directory).filePath(names[i]))) return false;
    }
    if (!writeJson(QDir(directory).filePath(QStringLiteral("cache.json")),QJsonObject{{QStringLiteral("format"),3}})) return false;
    restoredDirectory()=directory;
    return true;
}
inline bool restore(const QStringList& activeUuids,QString* failureReason=nullptr) {
    Q_UNUSED(activeUuids);
    if (failureReason) failureReason->clear();
    const auto reject=[&](const QString& message) {
        if (failureReason) *failureReason=message;
        return false;
    };
    const QString directory=cacheDir();
    QJsonObject marker;
    if (directory.isEmpty() || !json(QDir(directory).filePath(QStringLiteral("cache.json")),&marker))
        return reject(QStringLiteral("工程没有可用的最终化快照"));
    const int format=marker.value(QStringLiteral("format")).toInt();
    if (format<1 || format>3 || !hasSnapshotFiles(directory))
        return reject(QStringLiteral("工程最终化快照文件缺失或格式不受支持"));
    if (restoredDirectory()==directory && hasSnapshotFiles(sourceDir())) return true;
    if (!QDir().mkpath(sourceDir())) return reject(QStringLiteral("无法创建工作几何目录"));
    const auto names=fileNames();
    for (int i=0;i<names.size();++i) {
        const QString src=QDir(directory).filePath(names[i]);
        if (!copyAtomic(src,QDir(sourceDir()).filePath(names[i])))
            return reject(QStringLiteral("无法恢复工程最终化快照：%1").arg(names[i]));
    }
    restoredDirectory()=directory;
    return true;
}
} // namespace GeometryFinalizationCache
