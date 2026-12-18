#include "shell/compactdiag.h"

#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QSaveFile>

namespace fugue::shell::compactdiag {
namespace {
QMutex g_mu;
QString g_text;
QString g_persistPath;
QString g_previous;  // the previous run's last line, read once from the state file
}  // namespace

void set(const QString& text) {
    QString t = text;
    t.remove(QLatin1Char('\r')).remove(QLatin1Char('\n'));
    if (t.size() > 300) t = t.left(300);
    QMutexLocker lock(&g_mu);
    g_text = t;
    if (g_persistPath.isEmpty()) return;
    QSaveFile f(g_persistPath);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(g_text.toUtf8());
    f.commit();
}

void setPersistPath(const QString& path) {
    QMutexLocker lock(&g_mu);
    if (g_persistPath == path) return;
    g_persistPath = path;
    g_previous.clear();
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) g_previous = QString::fromUtf8(f.read(16 * 1024)).trimmed();
}

QString section() {
    QMutexLocker lock(&g_mu);
    QString out;
    if (!g_previous.isEmpty())
        out += QStringLiteral("===== compact diag (previous run, its last line) =====\n%1\n").arg(g_previous);
    if (!g_text.isEmpty())
        out += QStringLiteral("===== compact diag (this run, latest layout line) =====\n%1\n").arg(g_text);
    return out;
}

}  // namespace fugue::shell::compactdiag
