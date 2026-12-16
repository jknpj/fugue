// What the Android Logs viewer (and its Copy button) says about the PREVIOUS run, as pure helpers (no I/O, no JNI) so the assembly
// and its bounds are tested on the host:
//  - the tail of the previous run in fugue.log (the file is appended to across runs; a run is the stretch after "=== RUN START"),
//    with how it ended: "=== RUN END" (orderly), a crash marker, or neither (the process was killed from outside);
//  - Android's own record of why the previous process died (ActivityManager.getHistoricalProcessExitReasons, API 30+), parsed
//    from the JSON FugueExitInfo.java produces: reason, status/signal, importance, time, description, memory, and for a native
//    crash or an ANR a bounded excerpt of the trace the system kept.
// The caller redacts the assembled text once (logredact.h) like everything else the viewer shows, so nothing here needs to know
// about accounts; the trace excerpt is an allow-list of frame-like lines, not the raw trace (a tombstone also holds register and
// memory dumps).
#pragma once
#include <QByteArray>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <algorithm>

namespace fugue::shell::exitinfo {

constexpr int kMaxRecords = 3;         // exits reported
constexpr int kTraceMaxLines = 40;     // lines of one trace excerpt
constexpr int kTraceMaxChars = 6000;   // and characters
constexpr int kTraceMaxLineChars = 300;
constexpr int kDescriptionMaxChars = 400;
constexpr int kPreviousRunLines = 60;

struct Record {
    QString reason;  // "CRASH_NATIVE", "ANR", "USER_REQUESTED", ... (names from the platform's REASON_* constants)
    int reasonCode = 0;
    int status = 0;  // exit status, or the signal number for SIGNALED/CRASH_NATIVE
    int pid = 0;
    QString importance;  // "FOREGROUND", "CACHED", ...
    qint64 timestampMs = 0;
    QString description;
    qint64 pssKb = 0, rssKb = 0;
    QByteArray trace;       // raw bytes of getTraceInputStream() (bounded by the Java side); empty = none
    QString traceError;     // why there is none, when it was asked for
};

struct Info {
    int api = 0;
    bool available = false;  // API 30+ and the call worked
    QString error;
    QList<Record> records;  // newest first
};

// The reasons that mean the previous run did not end because the user or the app chose to.
inline bool isAbnormal(const QString& reason) {
    static const QStringList abnormal = {"CRASH", "CRASH_NATIVE", "ANR", "LOW_MEMORY", "SIGNALED", "EXCESSIVE_RESOURCE_USAGE",
                                         "INITIALIZATION_FAILURE"};
    return abnormal.contains(reason);
}

// The previous process is the newest record. (Older ones are history: shown in Logs, never a banner.)
inline bool previousRunEndedAbnormally(const Info& info) {
    return info.available && !info.records.isEmpty() && isAbnormal(info.records.first().reason);
}

inline Info parse(const QByteArray& json) {
    Info info;
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        info.error = QStringLiteral("unreadable exit info");
        return info;
    }
    const QJsonObject o = doc.object();
    info.api = o.value("api").toInt();
    info.error = o.value("error").toString();
    info.available = o.value("available").toBool(false);
    for (const QJsonValue& v : o.value("records").toArray()) {
        if (!v.isObject()) continue;
        const QJsonObject r = v.toObject();
        Record rec;
        rec.reason = r.value("reason").toString();
        rec.reasonCode = r.value("reasonCode").toInt();
        rec.status = r.value("status").toInt();
        rec.pid = r.value("pid").toInt();
        rec.importance = r.value("importance").toString();
        rec.timestampMs = qint64(r.value("timestamp").toDouble());
        rec.description = r.value("description").toString();
        rec.pssKb = qint64(r.value("pss").toDouble());
        rec.rssKb = qint64(r.value("rss").toDouble());
        rec.traceError = r.value("traceError").toString();
        // The trace travels as ISO-8859-1 text so no byte is lost (a protobuf tombstone is binary).
        rec.trace = r.value("trace").toString().toLatin1();
        info.records << rec;
        if (info.records.size() >= 12) break;  // whatever the Java side sent, never more than this is held
    }
    return info;
}

// ---- trace excerpts ----------------------------------------------------------------------------------------------------------

inline bool looksBinary(const QByteArray& raw) {
    const int n = std::min<int>(raw.size(), 4096);
    if (n == 0) return false;
    int odd = 0;
    for (int i = 0; i < n; i++) {
        const unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c == 0) return true;  // a text trace never holds a NUL; a protobuf one almost always does
        if ((c < 0x20 && c != '\n' && c != '\r' && c != '\t') || c >= 0x7f) odd++;
    }
    return odd * 100 / n > 12;
}

// Lines of a text trace (an ANR trace, or a pre-protobuf tombstone) that describe where the process was: frames, thread headers,
// signal/abort lines. Everything else (registers, "memory near ..." dumps, heap and lock tables) is dropped and counted.
inline bool isFrameLikeLine(const QString& line) {
    static const QRegularExpression keep(QStringLiteral(
        "^(\\s*#\\d+\\s+pc\\s|\\s*at\\s|\"[^\"]*\"\\s|----- pid \\d+ at |Cmd line:|Cmdline:|Build fingerprint:|ABI:|pid:|signal \\d+|"
        "Abort message:|backtrace:|Cause:|Process:|Subject:|Reason:|Timestamp:|\\s*native:\\s)"));
    return keep.match(line).hasMatch();
}

// Printable ASCII runs of a binary (protobuf) tombstone that look like where it crashed. This is not a decoder: the field
// numbers are ignored; the strings of interest (signal and abort text, library paths, function names) are plain UTF-8 in it.
inline QStringList printableRuns(const QByteArray& raw, int minLen = 5, int maxRuns = 4000) {
    QStringList runs;
    QByteArray cur;
    auto flush = [&] {
        if (cur.size() >= minLen && runs.size() < maxRuns) runs << QString::fromLatin1(cur);
        cur.clear();
    };
    for (char ch : raw) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c >= 0x20 && c < 0x7f) cur.append(ch);
        else flush();
    }
    flush();
    return runs;
}

// A protobuf string is preceded by its length byte, which is often printable and then sticks to the run ("%_ZN6fugue...").
// Cut such a one-character prefix off a path or a mangled name.
inline QString cleanRun(const QString& s) {
    const int z = s.indexOf(QStringLiteral("_Z"));
    if (z >= 1 && z <= 2) return s.mid(z);
    if (s.size() > 2 && s[1] == '/' && s[0] != '/') return s.mid(1);
    return s;
}

inline bool isInterestingRun(const QString& s) {
    static const QRegularExpression keep(QStringLiteral(
        "(\\.so\\b|/lib|SIG[A-Z]+|fault addr|Abort|abort|assert|signal|backtrace|_Z[A-Za-z0-9_$.]{6,}|^[A-Za-z_][A-Za-z0-9_:~<>$.]{7,}$)"));
    return keep.match(s).hasMatch();
}
// A bounded, human-readable excerpt of `raw`. `note` says what was done to it.
inline QString excerptTrace(const QByteArray& raw, QString* note = nullptr, int maxLines = kTraceMaxLines, int maxChars = kTraceMaxChars) {
    QStringList out;
    int dropped = 0;
    if (raw.isEmpty()) return {};
    if (looksBinary(raw)) {
        const QStringList runs = printableRuns(raw);
        QStringList seen;
        for (const QString& raw : runs) {
            const QString r = cleanRun(raw);
            if (!isInterestingRun(r) || seen.contains(r)) continue;
            seen << r;
            out << r.left(kTraceMaxLineChars);
            if (out.size() >= maxLines) break;
        }
        if (note) *note = QStringLiteral("protobuf tombstone (%1 bytes): strings only, not decoded - library paths and function names in file order, not a symbolised backtrace").arg(raw.size());
    } else {
        const QStringList lines = QString::fromUtf8(raw).split('\n');
        for (QString l : lines) {
            while (l.endsWith('\r')) l.chop(1);
            if (l.trimmed().isEmpty()) continue;
            if (!isFrameLikeLine(l)) {
                dropped++;
                continue;
            }
            if (out.size() < maxLines) out << l.left(kTraceMaxLineChars);
            else dropped++;
        }
        if (note) *note = QStringLiteral("text trace (%1 bytes): frame, thread and signal lines only (%2 other lines omitted)").arg(raw.size()).arg(dropped);
    }
    QString text = out.join('\n');
    if (text.size() > maxChars) text = text.left(maxChars) + QStringLiteral("\n... (cut)");
    return text;
}

// ---- the sections ---------------------------------------------------------------------------------------------------------------

inline QString importanceHint(const QString& imp) { return imp.isEmpty() ? QStringLiteral("?") : imp; }

inline QString agoText(qint64 timestampMs, qint64 nowMs) {
    if (timestampMs <= 0 || nowMs < timestampMs) return {};
    const qint64 s = (nowMs - timestampMs) / 1000;
    if (s < 120) return QStringLiteral(" (%1 s ago)").arg(s);
    if (s < 7200) return QStringLiteral(" (%1 min ago)").arg(s / 60);
    if (s < 172800) return QStringLiteral(" (%1 h ago)").arg(s / 3600);
    return QStringLiteral(" (%1 days ago)").arg(s / 86400);
}

// "===== Android exit info (why the previous process ended) =====" with the newest `maxRecords` exits.
inline QString formatSection(const Info& info, qint64 nowMs, int maxRecords = kMaxRecords) {
    QString out = QStringLiteral("===== Android exit info (why previous processes ended) =====\n");
    if (!info.available) {
        out += info.api > 0 && info.api < 30
                   ? QStringLiteral("not available: Android %1 does not record process exit reasons (needs Android 11 / API 30)\n").arg(info.api)
                   : QStringLiteral("not available%1\n").arg(info.error.isEmpty() ? QString() : QStringLiteral(": ") + info.error);
        return out;
    }
    if (info.records.isEmpty()) return out + QStringLiteral("no earlier exits recorded\n");
    const int n = std::min<int>(maxRecords, info.records.size());
    for (int i = 0; i < n; i++) {
        const Record& r = info.records[i];
        const QString when = r.timestampMs > 0 ? QDateTime::fromMSecsSinceEpoch(r.timestampMs, Qt::UTC).toString(Qt::ISODate) : QStringLiteral("?");  // an ISO UTC time ends in Z
        out += QStringLiteral("#%1 %2%3 reason=%4 (%5) status=%6 importance=%7 pid=%8\n")
                   .arg(i + 1)
                   .arg(when)
                   .arg(agoText(r.timestampMs, nowMs))
                   .arg(r.reason.isEmpty() ? QStringLiteral("?") : r.reason)
                   .arg(r.reasonCode)
                   .arg(r.status)
                   .arg(importanceHint(r.importance))
                   .arg(r.pid);
        if (!r.description.isEmpty()) out += QStringLiteral("    description: %1\n").arg(r.description.simplified().left(kDescriptionMaxChars));
        if (r.pssKb > 0 || r.rssKb > 0) out += QStringLiteral("    memory: pss=%1 MB rss=%2 MB\n").arg(r.pssKb / 1024).arg(r.rssKb / 1024);
        if (i == 0 && isAbnormal(r.reason)) out += QStringLiteral("    -> the previous run did not end by itself\n");
        if (!r.trace.isEmpty()) {
            QString note;
            const QString ex = excerptTrace(r.trace, &note);
            out += QStringLiteral("    trace: %1\n").arg(note);
            if (!ex.isEmpty()) {
                QStringList lines = ex.split('\n');
                for (QString& l : lines) l = QStringLiteral("      ") + l;
                out += lines.join('\n') + QLatin1Char('\n');
            }
        } else if (!r.traceError.isEmpty()) {
            out += QStringLiteral("    trace: %1\n").arg(r.traceError);
        }
    }
    if (info.records.size() > n) out += QStringLiteral("(%1 older exits not shown)\n").arg(info.records.size() - n);
    return out;
}

// The previous run's stretch of fugue.log: the lines between the second-to-last and the last "=== RUN START" (the last is this
// run, written by androidDiagSetup before the viewer can open). Empty string when there is no earlier run.
inline QString previousRunSection(const QString& logText, int maxLines = kPreviousRunLines) {
    QStringList lines = logText.split('\n');
    QList<int> starts;
    for (int i = 0; i < lines.size(); i++)
        if (lines[i].contains(QStringLiteral("=== RUN START"))) starts << i;
    if (starts.size() < 2) return QStringLiteral("===== previous run (fugue.log) =====\nno earlier run in the log\n");
    const int from = starts[starts.size() - 2], to = starts.last();
    QStringList run = lines.mid(from, to - from);
    while (!run.isEmpty() && run.constLast().trimmed().isEmpty()) run.removeLast();
    QString how = QStringLiteral("no RUN END and no crash marker: the process was killed from outside (swiped away, reclaimed for memory, or a crash with no handler)");
    for (const QString& l : run) {
        if (l.contains(QStringLiteral("=== RUN END"))) {
            how = l.trimmed();
            how.remove(QStringLiteral("==="));
            how = QStringLiteral("ended: ") + how.trimmed();
        }
    }
    for (const QString& l : run)
        if (l.contains(QStringLiteral("=== CRASH")) || l.contains(QStringLiteral("=== TERMINATE"))) {
            how = QStringLiteral("a crash marker is in the log (see the lines below)");
            break;
        }
    const int total = run.size();
    if (run.size() > maxLines) run = run.mid(run.size() - maxLines);
    return QStringLiteral("===== previous run (fugue.log, last %1 of %2 lines; %3) =====\n%4\n")
        .arg(run.size())
        .arg(total)
        .arg(how)
        .arg(run.join('\n'));
}

}  // namespace fugue::shell::exitinfo
