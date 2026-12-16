// Log redaction for the Android Logs viewer / Copy (pure, no I/O). Account names and session secrets are replaced;
// everything that explains a failure (server host:port, crash frames, checkpoints, timing) is left exactly as logged.
#pragma once
#include <QRegularExpression>
#include <QString>

namespace fugue::shell::logredact {

inline const QString& note() {
    static const QString n = QStringLiteral("Account names and session secrets are redacted.");
    return n;
}

inline QString redactLine(QString line) {
    struct Rule {
        QRegularExpression re;
        QString with;
    };
    static const Rule rules[] = {
        // account=<ckey> (value runs to whitespace, comma, semicolon or closing bracket)
        {QRegularExpression(QStringLiteral("\\baccount=[^\\s,;\\]\\)]+")), QStringLiteral("account=<account>")},
        // identity-<ckey> files; the --identity-file option name is not an account
        {QRegularExpression(QStringLiteral("identity-(?!file\\b)[A-Za-z0-9_.@\\-]+")),
         QStringLiteral("identity-<account>")},
        // "[session] account login: ... record for <ckey> (...)"
        {QRegularExpression(QStringLiteral("(account login:[^\\n]*?\\bfor )[^\\s]+")), QStringLiteral("\\1<account>")},
        // "[app] account <ckey>: identity ..." / "account <ckey> (signed in ...)"
        {QRegularExpression(QStringLiteral("\\baccount (?!login\\b)(?!<account>)[^\\s:(=]+(?=\\s*[:(])")),
         QStringLiteral("account <account>")},
        // LocalOrigin base http://127.0.0.1:<port>/<secret>/ and any bare 32-hex path segment
        {QRegularExpression(QStringLiteral("(/)[0-9a-fA-F]{32}(?=/|[\\s\"')\\]]|$)")), QStringLiteral("\\1<secret>")},
    };
    // /proc/self/maps lines (memory layout): never part of a shared log
    static const QRegularExpression mapsLine(QStringLiteral("^[0-9a-f]{8,16}-[0-9a-f]{8,16} [r-][w-][x-][ps-] "));
    if (mapsLine.match(line).hasMatch()) return QStringLiteral("<memory map line omitted>");
    for (const Rule& r : rules) line.replace(r.re, r.with);
    return line;
}

// Redacts every line; prepends the one-line note.
inline QString redactLog(const QString& text) {
    QStringList lines = text.split('\n');
    for (QString& l : lines) l = redactLine(l);
    return note() + QLatin1Char('\n') + lines.join('\n');
}

}  // namespace fugue::shell::logredact
