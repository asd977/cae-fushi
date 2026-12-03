#ifndef OUTPUTWIDGET_H
#define OUTPUTWIDGET_H

#include <QDateTime>
#include <QVector>
#include <QWidget>

class QShowEvent;
class QTextCursor;

enum class LogLevel
{
    Info,
    Warning,
    Error,
    Debug
};

struct LogEntry
{
    QString timestamp;
    LogLevel level = LogLevel::Info;
    QString message;
};

namespace Ui { class OutputWidget; }

class OutputWidget : public QWidget
{
    Q_OBJECT
public:
    explicit OutputWidget(QWidget* parent = nullptr);
    ~OutputWidget() override;

    void outputMessage(const QString& str, const QDateTime& receivedAt = QDateTime());
    void showEvent(QShowEvent* event) override;

private slots:
    void onFilterChanged(int index);
    void onClearClicked();

private:
    void trimOverflow();
    void refreshView();
    void scheduleRefresh();
    void appendEntry(QTextCursor& cursor, const LogEntry& entry, bool& hasWritten);
    void updateLatestButton();
    LogEntry parseEntry(const QString& rawText, const QDateTime& receivedAt) const;
    bool shouldDisplay(LogLevel level) const;

    Ui::OutputWidget* ui = nullptr;
    static constexpr int kMaxLogLines = 5000;
    bool m_refreshPending = false;
    bool m_rebuildRequired = true;
    bool m_followLatest = true;
    bool m_updatingView = false;
    int m_unreadLines = 0;
    QVector<LogEntry> m_entries;
    QVector<LogEntry> m_newEntries;
};

#endif // OUTPUTWIDGET_H
