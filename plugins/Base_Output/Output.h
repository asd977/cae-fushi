#ifndef OUTPUT_H
#define OUTPUT_H

#include <services/OutputService.h>
#include <services/UiFrameService.h>

#include <QDateTime>
#include <QMutex>
#include <QObject>
#include <QPair>
#include <QQueue>
#include <QString>

#include "OutputWidget.h"

// The service may be called from meshing/solver threads.  Only the GUI thread
// is allowed to touch OutputWidget; enqueue once and drain in FIFO order.
class Output : public QObject, public OutputService
{
    Q_OBJECT
public:
    Output();
    void outputLog(QString str) override;

private:
    void flushPending();

    UiFrameService* m_uiFrameService = nullptr;
    OutputWidget* m_logOutputWidget = nullptr;
    QMutex m_pendingMutex;
    QQueue<QPair<QString, QDateTime>> m_pendingMessages;
    bool m_deliveryScheduled = false;
};

#endif // OUTPUT_H
