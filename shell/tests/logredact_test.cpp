// Log redaction (shell/logredact.h): accounts and session secrets go, diagnostics stay.
#include <QtTest>
#include "tests/testmain.h"
#include "shell/logredact.h"

using namespace fugue::shell::logredact;

class LogRedactTest : public QObject {
    Q_OBJECT
private slots:
    void accountEqualsValue() {
        QCOMPARE(redactLine("[android] decideAccount result kind=2 account=JohnDoe reason=ok"),
                 QString("[android] decideAccount result kind=2 account=<account> reason=ok"));
        QCOMPARE(redactLine("start dialog target=1.2.3.4:5000 account=jknpj keyTxt=/data/x/key.txt"),
                 QString("start dialog target=1.2.3.4:5000 account=<account> keyTxt=/data/x/key.txt"));
    }
    void identityFiles() {
        QCOMPARE(redactLine("loaded /data/user/0/io/files/.fugue/identity-jknpj ok"),
                 QString("loaded /data/user/0/io/files/.fugue/identity-<account> ok"));
        QCOMPARE(redactLine("usage: --identity-file path"), QString("usage: --identity-file path"));
    }
    void accountLoginLines() {
        QCOMPARE(redactLine("[session] account login: sending a 41-byte 0x1a record for jknpj (contents never logged)"),
                 QString("[session] account login: sending a 41-byte 0x1a record for <account> (contents never logged)"));
        QCOMPARE(redactLine("[app] account jknpj (signed in through the pager): identity from key.txt"),
                 QString("[app] account <account> (signed in through the pager): identity from key.txt"));
        QCOMPARE(redactLine("[app] account jknpj: identity from key.txt"),
                 QString("[app] account <account>: identity from key.txt"));
        // not an account name
        QCOMPARE(redactLine("account login: sign-in failed"), QString("account login: sign-in failed"));
    }
    void localOriginSecret() {
        const QString s = "0123456789abcdef0123456789ABCDEF";
        QCOMPARE(redactLine("local origin http://127.0.0.1:40123/" + s + "/browse.html"),
                 QString("local origin http://127.0.0.1:40123/<secret>/browse.html"));
        QCOMPARE(redactLine("page http://127.0.0.1:40123/" + s + "/"), QString("page http://127.0.0.1:40123/<secret>/"));
    }
    void keepsDiagnostics() {
        const QString keep[] = {
            "=== CRASH signal=11 fault=0x0 ===",
            "#03 pc 000000000012ab34  /data/app/lib/libfugue-android_arm64-v8a.so (BrowseHost::open+120)",
            "[android][tid=123][+4521ms] checkpoint: window fill (startup)",
            "[net] connect 203.0.113.9:5000 -> ok in 87 ms",
            "ffff0001 deadbeefdeadbeefdeadbeef is just a hash-like word",
        };
        for (const QString& k : keep) QCOMPARE(redactLine(k), k);
    }
    void dropsMemoryMapLines() {
        QCOMPARE(redactLine("7f1234560000-7f1234570000 r-xp 00000000 fd:01 1234 /system/lib64/libc.so"),
                 QString("<memory map line omitted>"));
    }
    void wholeLogHasNoteAndIsLineStable() {
        const QString in = "a account=x\nkeep\n=== CRASH ===";
        const QString out = redactLog(in);
        QVERIFY(out.startsWith(note() + "\n"));
        QCOMPARE(out.split('\n').size(), in.split('\n').size() + 1);
        QVERIFY(!out.contains("account=x"));
        QVERIFY(out.contains("=== CRASH ==="));
    }
};

int FUGUE_TEST_ENTRY(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    LogRedactTest t;
    return QTest::qExec(&t, argc, argv);
}
#include "logredact_test.moc"
