#include "Logging.h"

#include <QDateTime>
#include <QDir>
#include <QHash>
#include <QLoggingCategory>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QString>

#include <cstdio>
#include <cstring>

#if defined(__linux__)
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#endif

namespace nbeditor {
namespace {

bool g_verbose = false;
QMutex g_mutex;
QHash<QString, int> g_seen;        // message -> how often it was seen
constexpr int kRingSize = 12288;
char g_ring[kRingSize];            // the most recent log lines, for the crash report
int g_ringPosition = 0;
int g_crashFile = -1;

void ringAppend(const QByteArray &line)
{
    for (char c : line) {
        g_ring[g_ringPosition] = c;
        g_ringPosition = (g_ringPosition + 1) % kRingSize;
    }
}

void messageHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    Q_UNUSED(context);
    if (type == QtDebugMsg && !g_verbose) return;
    QMutexLocker lock(&g_mutex);
    // A message that repeats is shown the first time, then only as a short note.
    if (type == QtWarningMsg || type == QtCriticalMsg) {
        int &count = g_seen[message];
        ++count;
        if (g_seen.size() > 4000) g_seen.clear();
        if (count > 1) {
            if (count == 10 || count == 100 || count == 1000) {
                const QByteArray note = QStringLiteral("%1 (the previous warning repeated %2 times)\n")
                    .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz"))).arg(count).toLocal8Bit();
                std::fputs(note.constData(), stderr);
            }
            return;
        }
    }
    const char *label = type == QtWarningMsg ? "WARN " : (type == QtCriticalMsg || type == QtFatalMsg) ? "ERROR " : (type == QtDebugMsg ? "debug " : "");
    const QByteArray line = QStringLiteral("%1 %2%3\n")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz")), QString::fromLatin1(label), message).toLocal8Bit();
    std::fputs(line.constData(), stderr);
    std::fflush(stderr);
    ringAppend(line);
}

#if defined(__linux__)
void writeBoth(int fileDescriptor, const char *text, size_t length)
{
    if (write(2, text, length) < 0) {}
    if (fileDescriptor >= 0 && write(fileDescriptor, text, length) < 0) {}
}

void crashHandler(int signalNumber)
{
    static volatile sig_atomic_t entered = 0;
    if (entered) _exit(128 + signalNumber);
    entered = 1;
    const char header[] = "\n=== NB Editor crashed. Last log lines: ===\n";
    writeBoth(g_crashFile, header, sizeof(header) - 1);
    // The ring buffer in chronological order.
    writeBoth(g_crashFile, g_ring + g_ringPosition, static_cast<size_t>(kRingSize - g_ringPosition));
    writeBoth(g_crashFile, g_ring, static_cast<size_t>(g_ringPosition));
    const char trace[] = "\n=== Stack trace (use addr2line -e <binary> <address> for lines) ===\n";
    writeBoth(g_crashFile, trace, sizeof(trace) - 1);
    void *frames[64];
    const int count = backtrace(frames, 64);
    backtrace_symbols_fd(frames, count, 2);
    if (g_crashFile >= 0) backtrace_symbols_fd(frames, count, g_crashFile);
    signal(signalNumber, SIG_DFL);
    raise(signalNumber);
}

void installCrashReporter()
{
    const QString directory = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/nb-editor");
    QDir().mkpath(directory);
    const QByteArray path = (directory + QStringLiteral("/crash.log")).toLocal8Bit();
    g_crashFile = open(path.constData(), O_WRONLY | O_CREAT | O_APPEND, 0644);
    // Handle a stack overflow too: run the handler on its own stack.
    static char alternateStack[1 << 16];
    stack_t stack;
    stack.ss_sp = alternateStack;
    stack.ss_size = sizeof(alternateStack);
    stack.ss_flags = 0;
    sigaltstack(&stack, nullptr);
    struct sigaction action;
    std::memset(&action, 0, sizeof(action));
    action.sa_handler = crashHandler;
    action.sa_flags = SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    for (int number : {SIGSEGV, SIGABRT, SIGFPE, SIGBUS, SIGILL}) sigaction(number, &action, nullptr);
}
#endif

} // namespace

bool verboseLogging()
{
    return g_verbose;
}

void installLogging()
{
    g_verbose = qEnvironmentVariableIsSet("NB_EDITOR_VERBOSE") || qEnvironmentVariableIsSet("TRUCKVIZ_VERBOSE");
    // Qt prints a warning from the Wayland text input plugin whenever the focus moves
    // between widgets (docks, drop-down lists); it is harmless.
    QLoggingCategory::setFilterRules(QStringLiteral("qt.qpa.wayland.textinput.warning=false\n"
                                                    "qt.qpa.wayland.textinput.debug=false\n"
                                                    "qt.qpa.wayland.inputdevice.warning=false"));
    qInstallMessageHandler(messageHandler);
#if defined(__linux__)
    installCrashReporter();
#endif
}

} // namespace nbeditor
