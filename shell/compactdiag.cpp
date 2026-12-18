#include "shell/compactdiag.h"

#include <QMutex>
#include <QMutexLocker>

namespace fugue::shell::compactdiag {
namespace {
QMutex g_mu;
QString g_text;
}  // namespace

void set(const QString& text) {
    QString t = text;
    t.remove(QLatin1Char('\r')).remove(QLatin1Char('\n'));
    if (t.size() > 300) t = t.left(300);
    QMutexLocker lock(&g_mu);
    g_text = t;
}

QString section() {
    QMutexLocker lock(&g_mu);
    if (g_text.isEmpty()) return {};
    return QStringLiteral("===== compact diag (this run, latest layout line) =====\n%1\n").arg(g_text);
}

}  // namespace fugue::shell::compactdiag
