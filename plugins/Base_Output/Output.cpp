#include "Output.h"
#include "UserLogPresentation.h"

#include <ServiceRegistry.h>

#include <QAction>
#include <QMetaObject>
#include <QMutexLocker>
#include <utility>

Output::Output()
{
    ServiceRegistry::instance().registerService<OutputService>(this);
    m_logOutputWidget = new OutputWidget;
    m_uiFrameService = ServiceRegistry::instance().getService<UiFrameService>();
    QAction* toggleAction = m_uiFrameService->addWidget(m_logOutputWidget, QStringLiteral("日志"));
    Q_UNUSED(toggleAction);
}

void Output::outputLog(QString str)
{
    // One final presentation boundary for all plugins, including calls that
    // bypass the mesh controller. Do not mutate the diagnostic log sources.
    str = UserLogPresentation::message(std::move(str));
    if (str.isEmpty()) return;
    // Never update QTextEdit from a worker.  The mutex also establishes a
    // deterministic arrival order before the queued GUI notification.
    bool postDelivery = false;
    {
        QMutexLocker locker(&m_pendingMutex);
        m_pendingMessages.enqueue(qMakePair(std::move(str), QDateTime::currentDateTime()));
        if (!m_deliveryScheduled)
        {
            m_deliveryScheduled = true;
            postDelivery = true;
        }
    }
    if (postDelivery)
        QMetaObject::invokeMethod(this, [this]() { flushPending(); }, Qt::QueuedConnection);
}

void Output::flushPending()
{
    // Bounded batches keep the event loop interactive even for huge bursts.
    QQueue<QPair<QString, QDateTime>> batch;
    bool more = false;
    {
        QMutexLocker locker(&m_pendingMutex);
        constexpr int kMaxDeliveryBatch = 512;
        for (int i = 0; i < kMaxDeliveryBatch && !m_pendingMessages.isEmpty(); ++i)
            batch.enqueue(m_pendingMessages.dequeue());
        more = !m_pendingMessages.isEmpty();
        if (!more)
            m_deliveryScheduled = false;
    }
    while (!batch.isEmpty())
    {
        auto entry = batch.dequeue();
        if (m_logOutputWidget)
            m_logOutputWidget->outputMessage(entry.first, entry.second);
    }
    if (more)
        QMetaObject::invokeMethod(this, [this]() { flushPending(); }, Qt::QueuedConnection);
}
