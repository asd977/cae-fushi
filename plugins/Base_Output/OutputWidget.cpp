#include "OutputWidget.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTextEdit>
#include <QRegularExpression>
#include <QScrollBar>
#include <QShowEvent>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>

#include "ui_OutputWidget.h"

OutputWidget::OutputWidget(QWidget* parent) : QWidget(parent), ui(new Ui::OutputWidget)
{
    ui->setupUi(this);
    setProperty("dockForceNoScrollArea", true);
    ui->textEdit->setReadOnly(true);
    ui->textEdit->setUndoRedoEnabled(false);
    ui->textEdit->document()->setMaximumBlockCount(kMaxLogLines);
    ui->textEdit->setLineWrapMode(QTextEdit::NoWrap);
    ui->textEdit->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->textEdit, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QMenu menu(this);
        const bool hasSelection = ui->textEdit->textCursor().hasSelection();
        const bool hasText = !ui->textEdit->document()->isEmpty();

        QAction* copyAction = menu.addAction(QStringLiteral("复制"));
        copyAction->setEnabled(hasSelection);
        connect(copyAction, &QAction::triggered, ui->textEdit, &QTextEdit::copy);

        QAction* selectAllAction = menu.addAction(QStringLiteral("全选"));
        selectAllAction->setEnabled(hasText);
        connect(selectAllAction, &QAction::triggered, ui->textEdit, &QTextEdit::selectAll);

        QAction* copyAllAction = menu.addAction(QStringLiteral("复制全部日志"));
        copyAllAction->setEnabled(hasText);
        connect(copyAllAction, &QAction::triggered, this, [this]() {
            if (auto* cb = QApplication::clipboard())
                cb->setText(ui->textEdit->toPlainText());
        });

        menu.addSeparator();

        QAction* wrapAction = menu.addAction(QStringLiteral("自动换行"));
        wrapAction->setCheckable(true);
        wrapAction->setChecked(ui->textEdit->lineWrapMode() != QTextEdit::NoWrap);
        connect(wrapAction, &QAction::toggled, this, [this](bool checked) {
            ui->textEdit->setLineWrapMode(checked ? QTextEdit::WidgetWidth : QTextEdit::NoWrap);
        });

        menu.addSeparator();

        QAction* exportAction = menu.addAction(QStringLiteral("导出日志…"));
        exportAction->setEnabled(hasText);
        connect(exportAction, &QAction::triggered, this, [this]() {
            const QString path = QFileDialog::getSaveFileName(
                this, QStringLiteral("导出日志"),
                QStringLiteral("运行日志.log"),
                QStringLiteral("日志文件 (*.log *.txt);;所有文件 (*.*)"));
            if (path.isEmpty())
                return;
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
            {
                QMessageBox::warning(this, QStringLiteral("导出日志"),
                                     QStringLiteral("无法写入文件：%1").arg(file.errorString()));
                return;
            }
            file.write(ui->textEdit->toPlainText().toUtf8());
        });

        QAction* clearAction = menu.addAction(QStringLiteral("清空日志"));
        clearAction->setEnabled(hasText || !m_entries.isEmpty());
        connect(clearAction, &QAction::triggered, this, &OutputWidget::onClearClicked);

        menu.exec(ui->textEdit->mapToGlobal(pos));
    });
    ui->levelFilterComboBox->setCurrentIndex(0);
    ui->jumpToLatestButton->hide();

    connect(ui->levelFilterComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &OutputWidget::onFilterChanged);
    connect(ui->clearPushButton, &QPushButton::clicked, this, &OutputWidget::onClearClicked);
    connect(ui->jumpToLatestButton, &QPushButton::clicked, this, [this]() {
        m_followLatest = true;
        m_unreadLines = 0;
        m_updatingView = true;
        ui->textEdit->verticalScrollBar()->setValue(ui->textEdit->verticalScrollBar()->maximum());
        m_updatingView = false;
        updateLatestButton();
    });
    connect(ui->textEdit->verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this](int value) {
                if (m_updatingView) return;
                auto* bar = ui->textEdit->verticalScrollBar();
                m_followLatest = value >= bar->maximum() - 2;
                if (m_followLatest) m_unreadLines = 0;
                updateLatestButton();
            });
}

void OutputWidget::outputMessage(const QString& str, const QDateTime& receivedAt)
{
    const LogEntry entry = parseEntry(str, receivedAt);
    m_entries.append(entry);
    m_newEntries.append(entry);
    if (m_newEntries.size() > kMaxLogLines)
        m_newEntries.remove(0, m_newEntries.size() - kMaxLogLines);
    trimOverflow();
    scheduleRefresh();
}

void OutputWidget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (m_followLatest)
    {
        m_updatingView = true;
        ui->textEdit->verticalScrollBar()->setValue(ui->textEdit->verticalScrollBar()->maximum());
        m_updatingView = false;
    }
}

void OutputWidget::onFilterChanged(int)
{
    m_rebuildRequired = true;
    scheduleRefresh();
}

void OutputWidget::onClearClicked()
{
    m_entries.clear();
    m_newEntries.clear();
    m_rebuildRequired = false;
    m_unreadLines = 0;
    m_followLatest = true;
    m_updatingView = true;
    ui->textEdit->clear();
    m_updatingView = false;
    updateLatestButton();
    // A previously scheduled timer is harmless: it will see an empty queue.
}

void OutputWidget::scheduleRefresh()
{
    if (m_refreshPending) return;
    m_refreshPending = true;
    QTimer::singleShot(35, this, [this]() {
        m_refreshPending = false;
        refreshView();
    });
}

void OutputWidget::trimOverflow()
{
    const int excess = m_entries.size() - kMaxLogLines;
    if (excess > 0)
        m_entries.remove(0, excess);
    // The QTextDocument has the same bounded number of blocks; incremental
    // append and its native trimming keep it in sync without re-rendering.
}

void OutputWidget::refreshView()
{
    if (!m_rebuildRequired && m_newEntries.isEmpty()) return;

    auto* bar = ui->textEdit->verticalScrollBar();
    const int oldPosition = bar->value();
    const bool follow = m_followLatest;
    m_updatingView = true;
    ui->textEdit->setUpdatesEnabled(false);
    QTextCursor cursor(ui->textEdit->document());
    cursor.movePosition(QTextCursor::End);
    bool written = !ui->textEdit->document()->isEmpty();
    int newVisible = 0;

    if (m_rebuildRequired)
    {
        ui->textEdit->clear();
        cursor = QTextCursor(ui->textEdit->document());
        written = false;
        for (const auto& entry : m_entries)
            if (shouldDisplay(entry.level))
                appendEntry(cursor, entry, written);
        m_rebuildRequired = false;
        m_unreadLines = 0;
    }
    else
    {
        for (const auto& entry : m_newEntries)
        {
            if (!shouldDisplay(entry.level)) continue;
            appendEntry(cursor, entry, written);
            ++newVisible;
        }
        if (!follow)
            m_unreadLines += newVisible;
    }
    m_newEntries.clear();
    ui->textEdit->setUpdatesEnabled(true);
    if (follow)
    {
        bar->setValue(bar->maximum());
        m_unreadLines = 0;
    }
    else
    {
        bar->setValue(qMin(oldPosition, bar->maximum()));
    }
    m_updatingView = false;
    updateLatestButton();
    // QTextEdit may finish its document layout after insertText returns.
    // A deferred bottom jump makes the newest line reliably visible without
    // stealing the view if the user scrolls back meanwhile.
    if (follow)
        QTimer::singleShot(0, this, [this]() {
            if (!m_followLatest) return;
            m_updatingView = true;
            auto* latestBar = ui->textEdit->verticalScrollBar();
            latestBar->setValue(latestBar->maximum());
            m_updatingView = false;
        });
}

void OutputWidget::appendEntry(QTextCursor& cursor, const LogEntry& entry, bool& hasWritten)
{
    if (hasWritten) cursor.insertBlock();
    hasWritten = true;
    QTextCharFormat muted;
    muted.setForeground(QColor(QStringLiteral("#89939c")));
    cursor.insertText(QStringLiteral("[") + entry.timestamp + QStringLiteral("] "), muted);

    QTextCharFormat label;
    label.setFontWeight(QFont::DemiBold);
    QString levelText = QStringLiteral("信息");
    switch (entry.level)
    {
    case LogLevel::Warning: levelText = QStringLiteral("警告"); label.setForeground(QColor(QStringLiteral("#bd7007"))); break;
    case LogLevel::Error: levelText = QStringLiteral("错误"); label.setForeground(QColor(QStringLiteral("#d32f2f"))); break;
    case LogLevel::Debug: levelText = QStringLiteral("调试"); label.setForeground(QColor(QStringLiteral("#0277bd"))); break;
    default: label.setForeground(QColor(QStringLiteral("#2e7d32"))); break;
    }
    cursor.insertText(QStringLiteral("[") + levelText + QStringLiteral("] "), label);
    QTextCharFormat body;
    body.setForeground(ui->textEdit->palette().text());
    body.setFontWeight(QFont::Normal);
    cursor.insertText(entry.message, body);
}

void OutputWidget::updateLatestButton()
{
    const bool show = !m_followLatest && m_unreadLines > 0;
    ui->jumpToLatestButton->setVisible(show);
    if (show)
        ui->jumpToLatestButton->setText(QStringLiteral("新日志 %1 条 · 查看").arg(m_unreadLines));
}

LogEntry OutputWidget::parseEntry(const QString& rawText, const QDateTime& receivedAt) const
{
    LogEntry entry;
    entry.timestamp = (receivedAt.isValid() ? receivedAt : QDateTime::currentDateTime())
                          .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    entry.message = rawText.trimmed();
    // Preserve a timestamp already supplied by the producer.  Do not sort by
    // it: concurrent producers are ordered by arrival at OutputService.
    static const QRegularExpression timestampPattern(
        QStringLiteral(R"(^\[(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}(?:\.\d{1,6})?)\]\s*)"));
    const auto timestampMatch = timestampPattern.match(entry.message);
    if (timestampMatch.hasMatch())
    {
        entry.timestamp = timestampMatch.captured(1);
        entry.message = entry.message.mid(timestampMatch.capturedLength()).trimmed();
    }

    struct Prefix { const char* value; LogLevel level; };
    static const Prefix prefixes[] = {
        {"[ERROR]", LogLevel::Error}, {"[错误]", LogLevel::Error},
        {"[WARN]", LogLevel::Warning}, {"[WARNING]", LogLevel::Warning},
        {"[警告]", LogLevel::Warning}, {"[DEBUG]", LogLevel::Debug},
        {"[调试]", LogLevel::Debug}, {"[INFO]", LogLevel::Info},
        {"[信息]", LogLevel::Info}
    };
    for (const auto& prefix : prefixes)
    {
        const QString marker = QString::fromUtf8(prefix.value);
        if (entry.message.startsWith(marker, Qt::CaseInsensitive))
        {
            entry.level = prefix.level;
            entry.message = entry.message.mid(marker.size()).trimmed();
            break;
        }
    }
    return entry;
}

bool OutputWidget::shouldDisplay(LogLevel level) const
{
    const int filter = ui->levelFilterComboBox->currentIndex();
    return filter == 0 || (filter == 1 && level == LogLevel::Info) ||
           (filter == 2 && level == LogLevel::Warning) ||
           (filter == 3 && level == LogLevel::Error) ||
           (filter == 4 && level == LogLevel::Debug);
}

OutputWidget::~OutputWidget()
{
    delete ui;
}
