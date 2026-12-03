#pragma once
#include <QDebug>
#include <QElapsedTimer>
#include <QString>

// Opt-in timings for the production load path; no work when profiling is off.
class ProjectLoadTiming
{
public:
    explicit ProjectLoadTiming(const char* scope, bool always = false)
        : m_scope(QString::fromLatin1(scope)), m_enabled(always || qEnvironmentVariableIsSet("CAE_PROFILE_PROJECT_LOAD"))
    { if (m_enabled) m_clock.start(); }
    ~ProjectLoadTiming() { mark("remaining"); }
    void mark(const char* stage)
    {
        if (!m_enabled) return;
        const qint64 elapsed = m_clock.elapsed();
        qInfo().noquote() << QStringLiteral("[ProjectLoad] %1/%2: %3 ms (total %4 ms)")
            .arg(m_scope, QString::fromLatin1(stage)).arg(elapsed - m_last).arg(elapsed);
        m_last = elapsed;
    }
private:
    QString m_scope;
    bool m_enabled;
    QElapsedTimer m_clock;
    qint64 m_last = 0;
};
