// Android-only persistent diagnostics. Everything here is Android app-target only; desktop builds exclude it.
#include "app/androiddiag.h"
#include "account/store.h"
#include "fugue_version.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSysInfo>
#include <QTextStream>
#include <QtGlobal>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace fugue::app {
namespace {

int g_logFd = -1;
QtMessageHandler g_prevHandler = nullptr;
std::chrono::steady_clock::time_point g_started{};
bool g_startedValid = false;
bool g_previousRunCrashed = false;

long currentTid() {
    return long(::syscall(SYS_gettid));
}

void rawWrite(int fd, const char* data, size_t size) {
    if (fd < 0) return;
    while (size > 0) {
        const ssize_t n = ::write(fd, data, size);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            break;
        }
        data += n;
        size -= size_t(n);
    }
}

void appendDigits(char* buf, size_t& n, unsigned value) {
    char tmp[16];
    size_t k = 0;
    do {
        tmp[k++] = char('0' + value % 10);
        value /= 10;
    } while (value && k < sizeof tmp);
    while (k) buf[n++] = tmp[--k];
}

void crashSignalHandler(int sig) {
    char buf[96];
    size_t n = 0;
    const char prefix[] = "\n=== CRASH: signal ";
    for (char c : prefix) buf[n++] = c;
    appendDigits(buf, n, unsigned(sig));
    const char suffix[] = " ===\n";
    for (char c : suffix) buf[n++] = c;
    rawWrite(g_logFd >= 0 ? g_logFd : STDERR_FILENO, buf, n);
    // Restore the default disposition and re-raise so Android records the native crash.
    struct sigaction sa {};
    sa.sa_handler = SIG_DFL;
    sigemptyset(&sa.sa_mask);
    ::sigaction(sig, &sa, nullptr);
    ::raise(sig);
}

void terminateHandler() {
    static const char marker[] = "\n=== TERMINATE ===\n";
    rawWrite(g_logFd >= 0 ? g_logFd : STDERR_FILENO, marker, sizeof marker - 1);
    std::abort();
}

void qtMessageHandler(QtMsgType type, const QMessageLogContext& ctx, const QString& msg) {
    const char* level = "DEBUG";
    switch (type) {
        case QtDebugMsg: level = "DEBUG"; break;
        case QtInfoMsg: level = "INFO"; break;
        case QtWarningMsg: level = "WARN"; break;
        case QtCriticalMsg: level = "CRITICAL"; break;
        case QtFatalMsg: level = "FATAL"; break;
    }
    const QByteArray body = msg.toUtf8();
    const QByteArray line = QByteArray("=== Qt ") + level + " tid=" + QByteArray::number(currentTid()) + " " + body +
                            "\n";
    rawWrite(g_logFd >= 0 ? g_logFd : STDERR_FILENO, line.constData(), size_t(line.size()));
    if (g_prevHandler) g_prevHandler(type, ctx, msg);
}

void rotateLogIfNeeded(const QString& logPath) {
    constexpr qint64 kLimit = 1024 * 1024;
    constexpr qint64 kKeep = 512 * 1024;
    QFileInfo info(logPath);
    if (!info.exists() || info.size() <= kLimit) return;
    QFile f(logPath);
    if (!f.open(QIODevice::ReadOnly)) return;
    const qint64 size = f.size();
    if (!f.seek(qMax<qint64>(0, size - kKeep))) {
        f.close();
        return;
    }
    QByteArray tail = f.readAll();
    f.close();
    // Start at a line boundary so the kept tail is readable.
    const int nl = tail.indexOf('\n');
    if (nl >= 0 && nl + 1 < tail.size()) tail = tail.mid(nl + 1);
    std::string out = "=== log rotated; kept last " + std::to_string(tail.size()) + " bytes ===\n";
    out.append(tail.constData(), size_t(tail.size()));
    std::string err;
    account::atomicWrite(logPath.toStdString(), out, &err);
}

QString readTailLabeled(const QString& path, const QString& label, int maxLines) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QStringLiteral("===== %1 (missing or unreadable) =====\n").arg(label);
    const qint64 size = f.size();
    constexpr qint64 kReadCap = 512 * 1024;
    if (size > kReadCap) f.seek(size - kReadCap);
    QString text = QString::fromUtf8(f.readAll());
    QStringList lines = text.split('\n');
    if (size > kReadCap && !lines.isEmpty()) lines.removeFirst();  // partial first line
    while (!lines.isEmpty() && lines.constLast().isEmpty()) lines.removeLast();
    if (lines.size() > maxLines) lines = lines.mid(lines.size() - maxLines);
    return QStringLiteral("===== %1 (last %2 lines) =====\n%3\n").arg(label).arg(lines.size()).arg(lines.join('\n'));
}

}  // namespace

QString androidDiagLogPath(const QString& stateDir) { return QDir(stateDir).filePath(QStringLiteral("fugue.log")); }

namespace {
bool scanLastRunCrashed(const QString& logPath) {
    QFile f(logPath);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const qint64 size = f.size();
    constexpr qint64 kScanCap = 1024 * 1024;
    if (size > kScanCap && !f.seek(size - kScanCap)) return false;
    const QByteArray data = f.readAll();
    const int start = data.lastIndexOf("=== RUN START");
    if (start < 0) return false;
    const QByteArray last = data.mid(start);
    return last.contains("=== CRASH:") || last.contains("=== TERMINATE ===");
}
}  // namespace

void androidDiagSetup(const QString& stateDir) {
    QDir().mkpath(stateDir);
    const QString logPath = androidDiagLogPath(stateDir);
    g_previousRunCrashed = scanLastRunCrashed(logPath);  // before rotating/appending this run
    rotateLogIfNeeded(logPath);

    const int fd = ::open(logPath.toUtf8().constData(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd >= 0) {
        if (fd != STDERR_FILENO) {
            ::dup2(fd, STDERR_FILENO);
            ::close(fd);
        }
        g_logFd = STDERR_FILENO;
    } else {
        g_logFd = STDERR_FILENO;
    }
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    g_started = std::chrono::steady_clock::now();
    g_startedValid = true;

    const QString when = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
#if defined(__aarch64__)
    const char* abi = "arm64-v8a";
#elif defined(__arm__)
    const char* abi = "armeabi-v7a";
#elif defined(__x86_64__)
    const char* abi = "x86_64";
#else
    const char* abi = "unknown";
#endif
    std::fprintf(stderr, "\n=== RUN START %s ===\n", when.toUtf8().constData());
    std::fprintf(stderr,
                 "[android] version=%s pid=%ld tid=%ld device=%s product=%s/%s android=%s abi=%s kernel=%s %s\n",
                 fugue::kVersion, long(::getpid()), currentTid(),
                 QSysInfo::prettyProductName().toUtf8().constData(), QSysInfo::productType().toUtf8().constData(),
                 QSysInfo::productVersion().toUtf8().constData(), QSysInfo::productVersion().toUtf8().constData(), abi,
                 QSysInfo::kernelType().toUtf8().constData(), QSysInfo::kernelVersion().toUtf8().constData());
    std::fprintf(stderr, "[android] stateDir=%s log=%s\n", stateDir.toUtf8().constData(),
                 logPath.toUtf8().constData());
    std::fflush(stderr);

    g_prevHandler = qInstallMessageHandler(qtMessageHandler);
    std::set_terminate(terminateHandler);
    struct sigaction sa {};
    sa.sa_handler = crashSignalHandler;
    sigemptyset(&sa.sa_mask);
    ::sigaction(SIGSEGV, &sa, nullptr);
    ::sigaction(SIGABRT, &sa, nullptr);
    ::sigaction(SIGBUS, &sa, nullptr);
    ::sigaction(SIGILL, &sa, nullptr);
    ::sigaction(SIGFPE, &sa, nullptr);
}

void androidDiagCheckpoint(const QString& text) {
    long ms = 0;
    if (g_startedValid)
        ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - g_started).count();
    std::fprintf(stderr, "[android][tid=%ld][+%ldms] %s\n", currentTid(), ms, text.toUtf8().constData());
    std::fflush(stderr);
}

void androidDiagFinish(int rc) {
    const QString when = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    std::fprintf(stderr, "=== RUN END rc=%d %s ===\n", rc, when.toUtf8().constData());
    std::fflush(stderr);
}

bool androidDiagPreviousRunCrashed(const QString&) { return g_previousRunCrashed; }

QString androidDiagReadTail(const QString& stateDir, int maxLines) {
    if (maxLines < 20) maxLines = 20;
    const int appLines = maxLines * 3 / 4;
    const int sessionLines = maxLines - appLines;
    QString out;
    out += readTailLabeled(androidDiagLogPath(stateDir), QStringLiteral("fugue.log"), appLines);
    out += readTailLabeled(QDir(stateDir).filePath(QStringLiteral("session.log")), QStringLiteral("session.log"),
                           sessionLines);
    return out;
}

}  // namespace fugue::app
