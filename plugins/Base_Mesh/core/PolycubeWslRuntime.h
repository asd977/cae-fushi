#pragma once

#include <QByteArray>
#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

namespace PolycubeWslRuntime
{
struct Result
{
    bool ok = false;
    QString message;
    QString executable;
    QString distro;
    QString output;
    qint64 elapsedMs = 0;
};

inline QString shellQuote(const QString& s)
{
    QString q = s;
    q.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QStringLiteral("'") + q + QStringLiteral("'");
}

inline QString configuredDistro()
{
    return QString::fromLocal8Bit(qgetenv("CAE_POLYCUBE_WSL_DISTRO")).trimmed();
}

inline QString configuredExecutable()
{
    return QString::fromLocal8Bit(qgetenv("CAE_POLYCUBE_WSL_EXE")).trimmed();
}

inline QStringList wslPrefix(const QString& distro)
{
    QStringList args;
    if (!distro.isEmpty())
        args << QStringLiteral("-d") << distro;
    args << QStringLiteral("--");
    return args;
}

inline void configureWslProcess(QProcess& process)
{
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    // wsl.exe otherwise writes its own diagnostics as UTF-16 on some Windows
    // versions, while Linux commands write UTF-8.  A single UTF-8 stream keeps
    // status/error text readable in the Qt UI.
    environment.insert(QStringLiteral("WSL_UTF8"), QStringLiteral("1"));
    process.setProcessEnvironment(environment);
}

inline bool runWsl(const QStringList& commandArgs, QByteArray* stdOut, QByteArray* stdErr,
                   int timeoutMs, const QString& distro, QString* errorText = nullptr)
{
    QProcess p;
    configureWslProcess(p);
    QStringList args = wslPrefix(distro);
    args << commandArgs;
    p.start(QStringLiteral("wsl.exe"), args);
    if (!p.waitForStarted(5000))
    {
        if (errorText) *errorText = QStringLiteral("无法启动 wsl.exe：%1").arg(p.errorString());
        return false;
    }
    if (!p.waitForFinished(timeoutMs))
    {
        p.kill();
        p.waitForFinished(2000);
        if (errorText) *errorText = QStringLiteral("WSL 命令执行超时。");
        return false;
    }
    if (stdOut) *stdOut = p.readAllStandardOutput();
    if (stdErr) *stdErr = p.readAllStandardError();
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
    {
        if (errorText)
        {
            QString detail = QString::fromUtf8(p.readAllStandardError()).trimmed();
            if (detail.isEmpty() && stdErr) detail = QString::fromUtf8(*stdErr).trimmed();
            *errorText = QStringLiteral("WSL 命令失败(exit=%1)%2")
                .arg(p.exitCode())
                .arg(detail.isEmpty() ? QString() : QStringLiteral("：") + detail);
        }
        return false;
    }
    return true;
}

inline QString toWslPath(const QString& windowsPath, const QString& distro, QString* errorText = nullptr)
{
    QByteArray out, err;
    QString localError;
    if (!runWsl(QStringList{QStringLiteral("wslpath"), QStringLiteral("-a"), QStringLiteral("-u"),
                            QDir::fromNativeSeparators(windowsPath)},
                &out, &err, 10000, distro, &localError))
    {
        if (errorText) *errorText = localError;
        return QString();
    }
    const QString path = QString::fromLocal8Bit(out).trimmed();
    if (path.isEmpty() && errorText)
        *errorText = QStringLiteral("wslpath 没有返回 Linux 路径。");
    return path;
}

inline QString detectExecutable(const QString& distro, QString* errorText = nullptr)
{
    const QString configured = configuredExecutable();
    if (!configured.isEmpty())
    {
        if (runWsl(QStringList{QStringLiteral("test"), QStringLiteral("-x"), configured},
                   nullptr, nullptr, 10000, distro, nullptr))
            return configured;
        if (errorText)
            *errorText = QStringLiteral("CAE_POLYCUBE_WSL_EXE 指向的程序不存在或不可执行：%1")
                .arg(configured);
        return QString();
    }

    QByteArray out, err;
    QString localError;
    // Do not pass a shell loop containing $variables through wsl.exe.  On some
    // WSL versions that command is parsed once before bash receives it, which
    // expands $p to an empty string and makes every existing path look absent.
    if (runWsl(QStringList{QStringLiteral("sh"), QStringLiteral("-lc"),
                           QStringLiteral("command -v automatic_polycube 2>/dev/null")},
               &out, &err, 10000, distro, nullptr))
    {
        const QString path = QString::fromUtf8(out).trimmed();
        if (!path.isEmpty())
            return path;
    }

    out.clear();
    err.clear();
    const QStringList findArgs{
        QStringLiteral("find"), QStringLiteral("-L"),
        QStringLiteral("/usr/local/bin"), QStringLiteral("/opt"),
        QStringLiteral("/root"), QStringLiteral("/home"),
        QStringLiteral("-maxdepth"), QStringLiteral("7"),
        QStringLiteral("-type"), QStringLiteral("f"),
        QStringLiteral("-name"), QStringLiteral("automatic_polycube"),
        QStringLiteral("-perm"), QStringLiteral("-u+x"),
        QStringLiteral("-print"), QStringLiteral("-quit")};
    if (runWsl(findArgs, &out, &err, 15000, distro, &localError))
    {
        const QString path = QString::fromUtf8(out).trimmed();
        if (!path.isEmpty())
            return path;
    }

    if (errorText)
        *errorText = QStringLiteral(
            "WSL 中未检测到 automatic_polycube。可设置 CAE_POLYCUBE_WSL_EXE，"
            "或按 POLYCUBE_WSL_BACKEND.md 构建原版程序。%1")
            .arg(localError.isEmpty() ? QString() : QStringLiteral(" ") + localError);
    return QString();
}

inline bool isAvailable(QString* executable = nullptr, QString* detail = nullptr)
{
    const QString distro = configuredDistro();
    QString error;
    const QString exe = detectExecutable(distro, &error);
    if (executable) *executable = exe;
    if (detail) *detail = error;
    return !exe.isEmpty();
}

inline Result run(const QString& objWindowsPath, const QString& labelingWindowsPath, int timeoutMs = 180000)
{
    Result r;
    r.distro = configuredDistro();

    QString error;
    r.executable = detectExecutable(r.distro, &error);
    if (r.executable.isEmpty())
    {
        r.message = error;
        return r;
    }

    const QString obj = toWslPath(QFileInfo(objWindowsPath).absoluteFilePath(), r.distro, &error);
    if (obj.isEmpty())
    {
        r.message = QStringLiteral("无法把 OBJ 路径转换到 WSL：%1").arg(error);
        return r;
    }
    const QString labels = toWslPath(QFileInfo(labelingWindowsPath).absoluteFilePath(), r.distro, &error);
    if (labels.isEmpty())
    {
        r.message = QStringLiteral("无法把 labeling 路径转换到 WSL：%1").arg(error);
        return r;
    }

    QProcess p;
    configureWslProcess(p);
    QStringList args = wslPrefix(r.distro);
    args << r.executable << obj << (QStringLiteral("output=") + labels) << QStringLiteral("gui=false");

    const qint64 started = QDateTime::currentMSecsSinceEpoch();
    p.start(QStringLiteral("wsl.exe"), args);
    if (!p.waitForStarted(5000))
    {
        r.message = QStringLiteral("无法启动 WSL Polycube：%1").arg(p.errorString());
        return r;
    }
    if (!p.waitForFinished(timeoutMs))
    {
        p.kill();
        p.waitForFinished(2000);
        r.elapsedMs = QDateTime::currentMSecsSinceEpoch() - started;
        r.message = QStringLiteral("automatic_polycube 执行超时（%1 ms）。").arg(r.elapsedMs);
        return r;
    }
    r.elapsedMs = QDateTime::currentMSecsSinceEpoch() - started;
    r.output = QString::fromUtf8(p.readAllStandardOutput());
    const QString err = QString::fromUtf8(p.readAllStandardError());
    if (!err.trimmed().isEmpty())
    {
        if (!r.output.isEmpty()) r.output += QLatin1Char('\n');
        r.output += err;
    }

    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
    {
        r.message = QStringLiteral("automatic_polycube 失败(exit=%1)：%2")
            .arg(p.exitCode()).arg(r.output.trimmed());
        return r;
    }
    if (!QFileInfo::exists(labelingWindowsPath) || QFileInfo(labelingWindowsPath).size() <= 0)
    {
        r.message = QStringLiteral("automatic_polycube 已结束，但没有生成 labeling.txt。输出：%1")
            .arg(r.output.trimmed());
        return r;
    }

    r.ok = true;
    r.message = QStringLiteral("原版 automatic_polycube 完成，用时 %1 ms。").arg(r.elapsedMs);
    return r;
}

inline Result runWithInitialLabeling(const QString& objWindowsPath,
                                     const QString& initialLabelingWindowsPath,
                                     const QString& outputLabelingWindowsPath,
                                     int timeoutMs = 180000)
{
    Result r;
    r.distro = configuredDistro();

    QString error;
    r.executable = detectExecutable(r.distro, &error);
    if (r.executable.isEmpty())
    {
        r.message = error;
        return r;
    }

    const QString obj = toWslPath(QFileInfo(objWindowsPath).absoluteFilePath(), r.distro, &error);
    const QString initial = toWslPath(QFileInfo(initialLabelingWindowsPath).absoluteFilePath(), r.distro, &error);
    const QString output = toWslPath(QFileInfo(outputLabelingWindowsPath).absoluteFilePath(), r.distro, &error);
    if (obj.isEmpty() || initial.isEmpty() || output.isEmpty())
    {
        r.message = QStringLiteral("无法把 Polycube 编辑路径转换到 WSL：%1").arg(error);
        return r;
    }

    QFile::remove(outputLabelingWindowsPath);
    QProcess p;
    configureWslProcess(p);
    QStringList args = wslPrefix(r.distro);
    // automatic_polycube accepts an optional initial labeling as its second
    // positional argument, then still runs validity/monotonicity correction.
    args << r.executable << obj << initial
         << (QStringLiteral("output=") + output) << QStringLiteral("gui=false");

    const qint64 started = QDateTime::currentMSecsSinceEpoch();
    p.start(QStringLiteral("wsl.exe"), args);
    if (!p.waitForStarted(5000))
    {
        r.message = QStringLiteral("无法启动 WSL Polycube Chart 修正：%1").arg(p.errorString());
        return r;
    }
    if (!p.waitForFinished(timeoutMs))
    {
        p.kill(); p.waitForFinished(2000);
        r.elapsedMs = QDateTime::currentMSecsSinceEpoch() - started;
        r.message = QStringLiteral("automatic_polycube Chart 修正超时（%1 ms）。").arg(r.elapsedMs);
        return r;
    }
    r.elapsedMs = QDateTime::currentMSecsSinceEpoch() - started;
    r.output = QString::fromUtf8(p.readAllStandardOutput());
    const QString err = QString::fromUtf8(p.readAllStandardError());
    if (!err.trimmed().isEmpty())
    {
        if (!r.output.isEmpty()) r.output += QLatin1Char('\n');
        r.output += err;
    }
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
    {
        r.message = QStringLiteral("automatic_polycube Chart 修正失败(exit=%1)：%2")
            .arg(p.exitCode()).arg(r.output.trimmed());
        return r;
    }
    if (!QFileInfo::exists(outputLabelingWindowsPath) || QFileInfo(outputLabelingWindowsPath).size() <= 0)
    {
        r.message = QStringLiteral("Chart 修正已结束，但没有生成新的 labeling。输出：%1").arg(r.output.trimmed());
        return r;
    }
    r.ok = true;
    r.message = QStringLiteral("Polycube Chart 修正完成，用时 %1 ms。").arg(r.elapsedMs);
    return r;
}
} // namespace PolycubeWslRuntime
