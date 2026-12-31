/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "support/logging/Log.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageLogContext>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QString>
#include <QtGlobal>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

// Upstream Fluent-Qt implements this file on top of spdlog. This desktop build
// keeps the same public API and log format without pulling in spdlog.

namespace {

constexpr const char* kLoggerName = "fluentqt";
constexpr const char* kLevelEnvVar = "SPDLOG_LEVEL";
constexpr const char* kFileEnvVar = "SPDLOG_FILE";

struct LoggerState {
    bool initialized = false;
    fluent::support::logging::Level defaultLevel = fluent::support::logging::Level::Warn;
    fluent::support::logging::Level activeLevel = fluent::support::logging::Level::Warn;
    QString filePath;
    qint64 maxFileSizeBytes = 5 * 1024 * 1024;
    int maxRotatedFiles = 2;
    QFile file;
    bool fileOpen = false;
};

QMutex g_mutex;
LoggerState g_state;
QtMessageHandler g_previousQtHandler = nullptr;
bool g_qtHandlerInstalled = false;
thread_local bool g_inQtMessageHandler = false;

const char* levelName(fluent::support::logging::Level level)
{
    switch (level) {
    case fluent::support::logging::Level::Trace:
        return "trace";
    case fluent::support::logging::Level::Debug:
        return "debug";
    case fluent::support::logging::Level::Info:
        return "info";
    case fluent::support::logging::Level::Warn:
        return "warn";
    case fluent::support::logging::Level::Error:
        return "error";
    case fluent::support::logging::Level::Critical:
        return "critical";
    case fluent::support::logging::Level::Off:
        return "off";
    }
    return "warn";
}

bool enabledLocked(fluent::support::logging::Level level)
{
    return level != fluent::support::logging::Level::Off
        && static_cast<int>(level) >= static_cast<int>(g_state.activeLevel);
}

void rotateLocked(const QString& path, int maxRotatedFiles)
{
    if (maxRotatedFiles <= 0)
        return;
    for (int index = maxRotatedFiles; index >= 2; --index) {
        const QString from = path + QStringLiteral(".") + QString::number(index - 1);
        const QString to = path + QStringLiteral(".") + QString::number(index);
        QFile::remove(to);
        if (QFile::exists(from))
            QFile::rename(from, to);
    }
    const QString first = path + QStringLiteral(".1");
    QFile::remove(first);
    if (QFile::exists(path))
        QFile::rename(path, first);
}

bool openLogFileLocked()
{
    if (g_state.filePath.isEmpty())
        return false;
    if (g_state.fileOpen)
        return true;

    const QFileInfo fileInfo(g_state.filePath);
    const QString dirPath = fileInfo.absolutePath();
    if (!dirPath.isEmpty())
        QDir().mkpath(dirPath);

    g_state.file.setFileName(g_state.filePath);
    g_state.fileOpen = g_state.file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text);
    if (!g_state.fileOpen) {
        std::fprintf(stderr, "fluentqt logging: failed to open log file '%s': %s\n",
            g_state.filePath.toLocal8Bit().constData(), g_state.file.errorString().toLocal8Bit().constData());
    }
    return g_state.fileOpen;
}

void writeLineLocked(const QByteArray& line)
{
    if (!openLogFileLocked())
        return;

    const qint64 maxFileSize = std::max<qint64>(g_state.maxFileSizeBytes, 1024);
    if (g_state.file.size() > 0 && g_state.file.size() + line.size() > maxFileSize) {
        g_state.file.close();
        g_state.fileOpen = false;
        rotateLocked(g_state.filePath, g_state.maxRotatedFiles);
        if (!openLogFileLocked())
            return;
    }

    g_state.file.write(line);
    g_state.file.write("\n");
    g_state.file.flush();
}

void writeQtMessage(QtMsgType type, const QMessageLogContext& context, const QString& message)
{
    if (g_inQtMessageHandler)
        return;

    g_inQtMessageHandler = true;
    fluent::support::logging::forwardDiagnosticMessage(type,
        QString::fromLatin1(context.category ? context.category : "default"), message);

    fluent::support::logging::Level level = fluent::support::logging::Level::Debug;
    switch (type) {
    case QtDebugMsg:
        level = fluent::support::logging::Level::Debug;
        break;
    case QtInfoMsg:
        level = fluent::support::logging::Level::Info;
        break;
    case QtWarningMsg:
        level = fluent::support::logging::Level::Warn;
        break;
    case QtCriticalMsg:
        level = fluent::support::logging::Level::Error;
        break;
    case QtFatalMsg:
        level = fluent::support::logging::Level::Critical;
        break;
    }

    const QString categorizedMessage = context.category && *context.category
        ? QStringLiteral("[%1] %2").arg(QString::fromLatin1(context.category), message)
        : message;
    fluent::support::logging::log(level, context.file ? context.file : "", context.line,
        context.function ? context.function : "", categorizedMessage);

    g_inQtMessageHandler = false;
}

void qtMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& message)
{
    writeQtMessage(type, context, message);

    if (type == QtFatalMsg)
        std::abort();
}

} // namespace

namespace fluent::support::logging {

void initialize(const InitializationOptions& options)
{
    QMutexLocker lock(&g_mutex);
    g_state.defaultLevel = options.defaultLevel;
    const Level resolved = levelFromName(qEnvironmentVariable(kLevelEnvVar), options.defaultLevel);
    g_state.activeLevel = resolved;
    if (!g_state.initialized) {
        g_state.filePath = options.logFilePath.isEmpty() ? qEnvironmentVariable(kFileEnvVar) : options.logFilePath;
        g_state.maxFileSizeBytes = options.maxFileSizeBytes;
        g_state.maxRotatedFiles = options.maxRotatedFiles;
        g_state.initialized = true;
        if (!g_state.filePath.isEmpty())
            openLogFileLocked();
    }
    lock.unlock();

    if (options.installQtMessageHandler)
        installQtMessageHandler();
}

void shutdown()
{
    QMutexLocker lock(&g_mutex);
    if (g_qtHandlerInstalled) {
        qInstallMessageHandler(g_previousQtHandler);
        g_previousQtHandler = nullptr;
        g_qtHandlerInstalled = false;
    }
    if (g_state.fileOpen) {
        g_state.file.flush();
        g_state.file.close();
        g_state.fileOpen = false;
    }
    g_state.initialized = false;
    g_state.filePath.clear();
}

void flush()
{
    QMutexLocker lock(&g_mutex);
    if (g_state.fileOpen)
        g_state.file.flush();
}

bool isInitialized()
{
    QMutexLocker lock(&g_mutex);
    return g_state.initialized;
}

Level level()
{
    QMutexLocker lock(&g_mutex);
    return g_state.initialized ? g_state.activeLevel : g_state.defaultLevel;
}

Level levelFromName(const QString& name, Level fallback)
{
    const QString normalized = name.trimmed().toLower();
    if (normalized == QStringLiteral("trace"))
        return Level::Trace;
    if (normalized == QStringLiteral("debug"))
        return Level::Debug;
    if (normalized == QStringLiteral("info"))
        return Level::Info;
    if (normalized == QStringLiteral("warn") || normalized == QStringLiteral("warning"))
        return Level::Warn;
    if (normalized == QStringLiteral("error") || normalized == QStringLiteral("err"))
        return Level::Error;
    if (normalized == QStringLiteral("critical") || normalized == QStringLiteral("fatal"))
        return Level::Critical;
    if (normalized == QStringLiteral("off"))
        return Level::Off;

    return fallback;
}

void setLevel(Level newLevel)
{
    QMutexLocker lock(&g_mutex);
    g_state.activeLevel = newLevel;
}

void installQtMessageHandler()
{
    QMutexLocker lock(&g_mutex);
    if (g_qtHandlerInstalled)
        return;

    g_previousQtHandler = qInstallMessageHandler(qtMessageHandler);
    g_qtHandlerInstalled = true;
}

QString defaultLogFilePath()
{
    const QString appName =
        QCoreApplication::applicationName().isEmpty() ? QStringLiteral("app") : QCoreApplication::applicationName();
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (dir.isEmpty())
        return {};
    return dir + QStringLiteral("/logs/") + appName + QStringLiteral(".log");
}

void log(Level messageLevel, const char* file, int line, const char* function, const QString& message)
{
    Q_UNUSED(function);
    if (messageLevel == Level::Off)
        return;

    if (!g_inQtMessageHandler) {
        forwardDiagnosticMessage(messageLevel >= Level::Error ? QtCriticalMsg
                : messageLevel == Level::Warn                ? QtWarningMsg
                : messageLevel == Level::Info
                ? QtInfoMsg
                : QtDebugMsg,
            QStringLiteral("gallery"), message);
    }

    if (!isInitialized())
        initialize();

    QMutexLocker lock(&g_mutex);
    if (!enabledLocked(messageLevel))
        return;

    const QString timestamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    const QString source = QStringLiteral("%1:%2").arg(QString::fromLatin1(file ? file : ""), QString::number(line));
    const QString formatted = QStringLiteral("[%1] [%2] [%3] [%4] %5")
                                  .arg(timestamp, QString::fromLatin1(kLoggerName), QString::fromLatin1(levelName(messageLevel)),
                                      source, message);
    const QByteArray utf8 = formatted.toUtf8();
    std::fprintf(stderr, "%s\n", utf8.constData());
    writeLineLocked(utf8);
}

void log(Level messageLevel, const char* file, int line, const char* function, const std::string& message)
{
    log(messageLevel, file, line, function, QString::fromStdString(message));
}

void log(Level messageLevel, const char* file, int line, const char* function, const char* message)
{
    log(messageLevel, file, line, function, QString::fromLocal8Bit(message ? message : ""));
}

} // namespace fluent::support::logging
