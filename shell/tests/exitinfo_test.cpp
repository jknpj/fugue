// The previous-run section of the Android Logs viewer (shell/exitinfo.h): assembly, bounds, the trace excerpt, and that what
// reaches the clipboard is redacted (logredact.h). The JSON is what FugueExitInfo.java produces.
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>
#include "tests/testmain.h"
#include "shell/exitinfo.h"
#include "shell/logredact.h"

using namespace fugue::shell::exitinfo;

namespace {
QByteArray json(const QJsonObject& root) { return QJsonDocument(root).toJson(QJsonDocument::Compact); }
QJsonObject record(const QString& reason, int code, int status, qint64 ts, const QString& desc = {}, const QString& trace = {}) {
    QJsonObject r{{"reason", reason}, {"reasonCode", code}, {"status", status}, {"pid", 4242}, {"importance", "FOREGROUND"},
                  {"timestamp", double(ts)}, {"description", desc}, {"pss", 150000}, {"rss", 310000}};
    if (!trace.isEmpty()) r["trace"] = trace;
    return r;
}
QByteArray infoJson(const QList<QJsonObject>& recs, int api = 36) {
    QJsonArray a;
    for (const auto& r : recs) a.append(r);
    return json({{"api", api}, {"available", true}, {"records", a}});
}
const QString kAnrTrace =
    "----- pid 4242 at 2026-12-16 10:00:00.000 -----\nCmd line: io.github.toomykins.fugue\n\n\"main\" prio=5 tid=1 Blocked\n"
    "  | group=\"main\" sCount=1 ucsCount=0 flags=1 obj=0x7123 self=0xb4000\n  | sysTid=4242 nice=-10 cgrp=top-app\n"
    "  | registers: x0 0000000000000001 x1 00000071aabbccdd\n"
    "  native: #00 pc 000000000004f3a8  /apex/com.android.runtime/lib64/bionic/libc.so (syscall+28)\n"
    "  at java.lang.Object.wait(Native Method)\n  at io.github.toomykins.fugue.FugueActivity.onBackPressed(FugueActivity.java:80)\n"
    "memory near x0: 41414141 42424242 password=hunter2\n";
}  // namespace

class ExitInfoTest : public QObject {
    Q_OBJECT
private slots:
    void parsesTheJavaJson() {
        const Info i = parse(infoJson({record("CRASH_NATIVE", 5, 11, 1766000000000, "crash: SIGSEGV")}));
        QVERIFY(i.available);
        QCOMPARE(i.api, 36);
        QCOMPARE(i.records.size(), 1);
        QCOMPARE(i.records[0].reason, QString("CRASH_NATIVE"));
        QCOMPARE(i.records[0].status, 11);
        QCOMPARE(i.records[0].pssKb, qint64(150000));
        QVERIFY(previousRunEndedAbnormally(i));
        QVERIFY(!parse("not json").available);
        QVERIFY(!parse("[1,2]").available);
        QVERIFY(!parse("{}").available);
    }
    void bannerReasonsAreTheAbnormalOnes() {
        for (const char* r : {"CRASH", "CRASH_NATIVE", "ANR", "LOW_MEMORY", "SIGNALED", "EXCESSIVE_RESOURCE_USAGE", "INITIALIZATION_FAILURE"})
            QVERIFY2(isAbnormal(r), r);
        for (const char* r : {"EXIT_SELF", "USER_REQUESTED", "USER_STOPPED", "OTHER", "UNKNOWN", "PERMISSION_CHANGE", "REASON_9"})
            QVERIFY2(!isAbnormal(r), r);
        // Only the NEWEST exit decides the banner: an old crash followed by a clean exit is not "ended unexpectedly".
        QVERIFY(!previousRunEndedAbnormally(parse(infoJson({record("EXIT_SELF", 1, 0, 2000), record("CRASH", 4, 0, 1000)}))));
        QVERIFY(previousRunEndedAbnormally(parse(infoJson({record("LOW_MEMORY", 3, 0, 2000), record("EXIT_SELF", 1, 0, 1000)}))));
        Info none;
        QVERIFY(!previousRunEndedAbnormally(none));
    }
    void sectionNamesEveryFieldAndStaysBounded() {
        const qint64 now = 1766000600000;
        QList<QJsonObject> recs;
        for (int i = 0; i < 6; i++) recs << record(i == 0 ? "CRASH_NATIVE" : "EXIT_SELF", i == 0 ? 5 : 1, i == 0 ? 11 : 0, now - 600000 * (i + 1), QString("desc %1").arg(i));
        const QString s = formatSection(parse(infoJson(recs)), now);
        QVERIFY(s.contains("reason=CRASH_NATIVE (5) status=11 importance=FOREGROUND pid=4242"));
        QVERIFY(s.contains("(10 min ago)"));
        QVERIFY(s.contains("description: desc 0"));
        QVERIFY(s.contains("memory: pss=146 MB rss=302 MB"));
        QVERIFY(s.contains("the previous run did not end by itself"));
        QVERIFY2(s.count("reason=") == kMaxRecords, "only the newest three exits are shown");
        QVERIFY(s.contains("(3 older exits not shown)"));
        // A description is one bounded line.
        const QString longDesc = QString("x").repeated(5000) + "\nsecond line";
        const QString s2 = formatSection(parse(infoJson({record("CRASH", 4, 0, now, longDesc)})), now);
        QVERIFY(s2.size() < 1200);
        QVERIFY(!s2.contains("second line\n"));
    }
    void oldAndroidAndFailuresSaySSo() {
        QVERIFY(formatSection(parse(json({{"api", 29}, {"available", false}, {"records", QJsonArray()}})), 0).contains("not available: Android 29 does not record process exit reasons"));
        QVERIFY(formatSection(parse(json({{"api", 34}, {"available", false}, {"error", "SecurityException: x"}, {"records", QJsonArray()}})), 0).contains("not available: SecurityException: x"));
        QVERIFY(formatSection(parse(infoJson({})), 0).contains("no earlier exits recorded"));
    }
    void textTracesKeepFramesAndDropDumps() {
        QString note;
        const QString ex = excerptTrace(kAnrTrace.toLatin1(), &note);
        QVERIFY(ex.contains("\"main\" prio=5 tid=1 Blocked"));
        QVERIFY(ex.contains("native: #00 pc 000000000004f3a8"));
        QVERIFY(ex.contains("at io.github.toomykins.fugue.FugueActivity.onBackPressed(FugueActivity.java:80)"));
        QVERIFY(ex.contains("Cmd line: io.github.toomykins.fugue"));
        QVERIFY2(!ex.contains("registers:") && !ex.contains("memory near") && !ex.contains("hunter2"), "dumps are not copied");
        QVERIFY(note.contains("text trace") && note.contains("other lines omitted"));
    }
    void traceExcerptsAreBounded() {
        QByteArray big;
        for (int i = 0; i < 5000; i++) big += QStringLiteral("  at some.pkg.Class.method%1(File.java:%1)\n").arg(i).toLatin1();
        const QString ex = excerptTrace(big);
        QVERIFY(ex.count('\n') <= kTraceMaxLines);
        QVERIFY(ex.size() <= kTraceMaxChars + 20);
        QByteArray wide = "  at " + QByteArray(2000, 'a') + "\n";
        QVERIFY(excerptTrace(wide).size() < kTraceMaxLineChars + 20);
        QVERIFY(excerptTrace({}).isEmpty());
    }
    void protobufTombstonesGiveOnlyStringsAndSaySo() {
        // A binary blob with the plain strings a tombstone holds, between protobuf-looking bytes.
        QByteArray pb;
        auto field = [&](const QByteArray& s) { pb += QByteArray("\x0a", 1) + char(s.size()) + s + QByteArray("\x10\x00\x80\xff", 4); };
        field("Segmentation fault");
        field("/data/app/~~x==/io.github.toomykins.fugue-y==/lib/arm64/libfugue-android_arm64-v8a.so");
        field("_ZN6fugue5audio10MidiPlayer4readEimPfb");
        field("tiny");
        field("SIGSEGV");
        QString note;
        QVERIFY2(pb.contains('\0') && looksBinary(pb), qPrintable(QString::number(pb.size()) + " nul=" + QString::number(pb.count('\0'))));
        const QString ex = excerptTrace(pb, &note);
        QVERIFY2(note.contains("protobuf tombstone") && note.contains("not decoded"), qPrintable(note));
        QVERIFY(ex.contains("libfugue-android_arm64-v8a.so"));
        QVERIFY2(ex.contains("_ZN6fugue5audio10MidiPlayer4read"), qPrintable(ex));
        QVERIFY(ex.contains("SIGSEGV"));
        QVERIFY(!ex.contains("tiny"));
        // And a big one stays bounded.
        QByteArray huge;
        for (int i = 0; i < 4000; i++) huge += QByteArray("\x0a\x20", 2) + QByteArray("/lib/arm64/libsomething") + QByteArray::number(i) + ".so\x00\xff";
        QVERIFY(excerptTrace(huge).count('\n') <= kTraceMaxLines);
    }
    void previousRunSectionIsTheRunBeforeThisOne() {
        const QString log =
            "\n=== RUN START 2026-12-16T09:00:00 ===\n[android] version=0.5.10\nold line\n=== RUN END rc=0 2026-12-16T09:30:00 ===\n"
            "\n=== RUN START 2026-12-16T10:00:00 ===\n[android] version=0.5.10\n[session] connected\n[android] SkinWindow: showing\n"
            "\n=== RUN START 2026-12-16T11:00:00 ===\n[android] version=0.5.10\nthis run\n";
        const QString s = previousRunSection(log);
        QVERIFY(s.contains("[session] connected"));
        QVERIFY(s.contains("SkinWindow: showing"));
        QVERIFY2(!s.contains("old line") && !s.contains("this run"), "neither the run before it nor this one");
        QVERIFY2(s.contains("no RUN END and no crash marker: the process was killed from outside"), qPrintable(s));
        // An orderly run says so; a crash marker says so.
        const QString orderly = previousRunSection("=== RUN START a ===\nx\n=== RUN END rc=0 t ===\n=== RUN START b ===\ny\n");
        QVERIFY2(orderly.contains("ended: RUN END rc=0"), qPrintable(orderly));
        const QString crashed = previousRunSection("=== RUN START a ===\n=== CRASH: signal 11 ===\n#0 pc libx.so\n=== RUN START b ===\n");
        QVERIFY(crashed.contains("a crash marker is in the log") && crashed.contains("#0 pc libx.so"));
        QVERIFY(previousRunSection("=== RUN START only ===\n").contains("no earlier run"));
    }
    void previousRunSectionIsBounded() {
        QString log = "=== RUN START a ===\n";
        for (int i = 0; i < 1000; i++) log += QString("line %1\n").arg(i);
        log += "=== RUN START b ===\n";
        const QString s = previousRunSection(log, 60);
        QVERIFY(s.contains("last 60 of 1001 lines"));
        QVERIFY(s.contains("line 999"));
        QVERIFY(!s.contains("line 900\n"));
    }

    // A worked example (printed with -v1 / in the test log): what Logs -> Copy shows for a native crash, after redaction.
    void theSectionAsTheUserWouldCopyIt() {
        const QString trace =
            "Build fingerprint: 'google/panther/panther:16/BP4A/12345:user/release-keys'\npid: 4242, tid: 4290, name: Fugue-audio  >>> io.github.toomykins.fugue <<<\n"
            "signal 11 (SIGSEGV), code 1 (SEGV_MAPERR), fault addr 0x0000000000000010\nAbort message: (none) for JohnDoe at http://127.0.0.1:41999/0123456789abcdef0123456789abcdef/\n"
            "backtrace:\n      #00 pc 000000000007f2c4  /data/app/~~x==/io.github.toomykins.fugue-y==/lib/arm64/libfugue-android_arm64-v8a.so (fugue::audio::MidiPlayer::read+84)\n"
            "      #01 pc 00000000000912a8  /data/app/~~x==/io.github.toomykins.fugue-y==/lib/arm64/libfugue-android_arm64-v8a.so (fugue::audio::Mixer::render+212)\n"
            "x0  0000007123456789  x1  00000071aabbccdd\nmemory near x0:\n    0000007123456780 6a6f686e646f6500\n";
        const QList<QJsonObject> recs = {record("CRASH_NATIVE", 5, 11, 1766000000000, "crash: Fugue-audio account=JohnDoe", trace),
                                         record("EXIT_SELF", 1, 0, 1765990000000, "")};
        const QString log = "=== RUN START 2026-12-16T09:00:00 ===\n[android] version=0.5.10 device=Pixel\n[session] connected to 10.0.0.5:7777 account=JohnDoe\n"
                            "[android] SkinWindow: shown\n[audio] midi: soundfont loaded (fugue-gm.sf3, 3299532 bytes, 22 presets, 390 ms)\n"
                            "=== RUN START 2026-12-16T10:00:00 ===\n[android] version=0.5.10\n";
        const QString text = formatSection(parse(infoJson(recs)), 1766000600000) + previousRunSection(log);
        const QString shown = fugue::shell::logredact::redactLog(text, QStringList() << "JohnDoe");
        qInfo("\n%s", qPrintable(shown));
        QVERIFY(!shown.contains("JohnDoe") && !shown.contains("0123456789abcdef0123456789abcdef"));
        QVERIFY(shown.contains("MidiPlayer::read+84"));
        QVERIFY(!shown.contains("memory near") && !shown.contains("6a6f686e"));
    }
    // Everything the section shows goes through logredact before the viewer or the clipboard has it.
    void theWholeSectionIsRedacted() {
        const QString trace =
            "Abort message: bad session http://127.0.0.1:34567/0123456789abcdef0123456789abcdef/index for JohnDoe key identity-jknpj\n"
            "  native: #00 pc 0000000000012345  /data/app/x/lib/libfugue.so (account=ExampleKey+4)\n";
        const QByteArray j = infoJson({record("CRASH_NATIVE", 5, 6, 1766000000000, "Abort: account=ExampleKey session for JohnDoe", trace)});
        const QString text = formatSection(parse(j), 1766000600000) +
                             previousRunSection("=== RUN START a ===\n[app] account JohnDoe: identity from key.txt\naccount=ExampleKey\n=== RUN START b ===\n");
        const QString out = fugue::shell::logredact::redactLog(text, QStringList() << "JohnDoe" << "Example Key");
        QVERIFY2(!out.contains("JohnDoe"), qPrintable(out));
        QVERIFY2(!out.contains("ExampleKey"), qPrintable(out));
        QVERIFY2(!out.contains("0123456789abcdef0123456789abcdef"), qPrintable(out));
        QVERIFY2(!out.contains("identity-jknpj"), qPrintable(out));
        // What explains the failure stays.
        QVERIFY(out.contains("CRASH_NATIVE"));
        QVERIFY(out.contains("libfugue.so"));
        QVERIFY(out.contains("127.0.0.1:34567"));
        QVERIFY(out.contains("<account>") && out.contains("<secret>"));
    }
};

int FUGUE_TEST_ENTRY(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    ExitInfoTest t;
    return QTest::qExec(&t, argc, argv);
}
#include "exitinfo_test.moc"