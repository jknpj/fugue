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
    void spacedAndQuotedKeys() {
        QCOMPARE(redactLine("decideAccount: accountGiven=1 account=John Doe playerLaunch=0"),
                 QString("decideAccount: accountGiven=1 account=<account> playerLaunch=0"));
        QCOMPARE(redactLine("account=\"John Doe\" keyTxt=<set>"), QString("account=<account> keyTxt=<set>"));
        QCOMPARE(redactLine("decideAccount result kind=2 account=John Doe reason=ok"),
                 QString("decideAccount result kind=2 account=<account> reason=ok"));
        QCOMPARE(redactLine("start account=John Doe"), QString("start account=<account>"));
        QCOMPARE(redactLine("(account=jknpj, target=x)"), QString("(account=<account>, target=x)"));
    }
    void failureReasons() {
        QCOMPARE(redactLine("[app] decideAccount failed: no cached identity for John Doe (no record); run the pager's -login once"),
                 QString("[app] decideAccount failed: no cached identity for <account> (no record); run the pager's -login once"));
        QCOMPARE(redactLine("reason=no cached identity for jknpj (x)"), QString("reason=no cached identity for <account> (x)"));
        QCOMPARE(redactLine("signed-in account John Doe has no usable identity (bad): a guest"),
                 QString("signed-in account <account> has no usable identity (bad): a guest"));
        QCOMPARE(redactLine("signed-in account jknpj has no usable identity (bad): a guest"),
                 QString("signed-in account <account> has no usable identity (bad): a guest"));
    }
    void secretTerminators() {
        const QString s = "0123456789abcdef0123456789abcdef";
        for (const QString& end : {QString("?x=1"), QString("#top"), QString("\""), QString("'"), QString(")"), QString("")})
            QCOMPARE(redactLine("u http://127.0.0.1:1/" + s + end), QString("u http://127.0.0.1:1/<secret>" + end));
        // 33 hex is not the secret
        QCOMPARE(redactLine("/0123456789abcdef0123456789abcdef0"), QString("/0123456789abcdef0123456789abcdef0"));
    }
    void knownAccountLiterals() {
        const QStringList known{"John Doe", "jknpj"};
        const auto k = knownPatterns(known);
        QCOMPARE(redactLine("hello JOHN DOE and john_doe and johndoe and JkNpJ", k),
                 QString("hello <account> and <account> and <account> and <account>"));
        QCOMPARE(redactLine("path /data/john doe/x", k), QString("path /data/<account>/x"));
        // short names are ignored, crash frames survive
        QCOMPARE(redactLine("ab ab", knownPatterns({"ab"})), QString("ab ab"));
        const QString frame = "#03 pc 000000000012ab34  /data/app/lib/libfugue-android_arm64-v8a.so (BrowseHost::open+120)";
        QCOMPARE(redactLine(frame, k), frame);
        const QString out = redactLog("zzz John Doe zzz\n=== CRASH ===", known);
        QVERIFY(!out.contains("John Doe"));
        QVERIFY(out.contains("=== CRASH ==="));
    }    void guestLinesKeepTheirFields() {
        QCOMPARE(redactLine("decideAccount result kind=0 account= reason=no --account foo (x): a guest"),
                 QString("decideAccount result kind=0 account= reason=no --account foo (x): a guest"));
        QCOMPARE(redactLine("decideAccount: accountGiven=0 account= playerLaunch=0"),
                 QString("decideAccount: accountGiven=0 account= playerLaunch=0"));
        QCOMPARE(redactLine("start dialog target=1.2.3.4:5000 account= keyTxt=<none>"),
                 QString("start dialog target=1.2.3.4:5000 account= keyTxt=<none>"));
        QCOMPARE(redactLine("last field account="), QString("last field account="));
    }
    void shortKnownNamesRespectWordBoundaries() {
        const auto k = knownPatterns({"dead", "Tom"});
        const QString frame = "#05 pc=0xdeadbeef  /lib/libtomcat.so (Tomography::run+8) deadbeef";
        QCOMPARE(redactLine(frame, k), frame);
        QCOMPARE(redactLine("player Tom and dead.", k), QString("player <account> and <account>."));
    }
    void proseAfterTheWordAccountSurvives() {
        const QString prose = "the account was locked because of a long reason (see below) and more";
        QCOMPARE(redactLine(prose), prose);
        QCOMPARE(redactLine("sign out of your account (settings)"), QString("sign out of your account (settings)"));
    }    void worldLinkTokensAreHidden() {
        // the lines of toomykins/fugue#38 (a tiny redirect page on NSV13)
        const QString hex = "0f1e2d3c4b5a69788796a5b4c3d2e1f0";
        QCOMPARE(redactLine("[browser-android] pane=3 byond intercept byond://Game.nsv.beestation13.com:1337?token=" + hex),
                 QString("[browser-android] pane=3 byond intercept byond://Game.nsv.beestation13.com:1337?<params>"));
        QCOMPARE(redactLine("[browse] page link to another world: byond://game.nsv.beestation13.com:1337?token=" + hex),
                 QString("[browse] page link to another world: byond://game.nsv.beestation13.com:1337?<params>"));
        QCOMPARE(redactLine("[app] world link byond://game.nsv.beestation13.com:1337?token=" + hex + ": joining"),
                 QString("[app] world link byond://game.nsv.beestation13.com:1337?<params>: joining"));
        QCOMPARE(redactLine("[link] world byond://h:6003/?a=1&b=2: joining h:6003 in this window"),
                 QString("[link] world byond://h:6003/?<params>: joining h:6003 in this window"));
        // cut mid-token by a length limit
        QCOMPARE(redactLine("intercept byond://h:6003?token=0f1e2d"), QString("intercept byond://h:6003?<params>"));
        // the address and the other byond:// calls stay readable
        QCOMPARE(redactLine("[app] world redirect -> game.nsv.beestation13.com:1337 (params redacted)"),
                 QString("[app] world redirect -> game.nsv.beestation13.com:1337 (params redacted)"));
        QCOMPARE(redactLine("[browser-android] pane=3 byond intercept byond://winset?command=.quit"),
                 QString("[browser-android] pane=3 byond intercept byond://winset?command=.quit"));
    }
    void namedSecretParamsAreHidden() {
        QCOMPARE(redactLine("[app] TOPIC ?src=[0x1]&token=abc&action=x"), QString("[app] TOPIC ?src=[0x1]&token=<redacted>&action=x"));
        QCOMPARE(redactLine("open https://h/p?user=a&Password=hunter2&z=1"), QString("open https://h/p?user=a&Password=<redacted>&z=1"));
        QCOMPARE(redactLine("u https://h/cb?access_token=zz#f"), QString("u https://h/cb?access_token=<redacted>#f"));
        // not a query: kept
        QCOMPARE(redactLine("session=3 token count 4"), QString("session=3 token count 4"));
        const QString out = redactLog("a\nbyond://h:1337?token=SECRETSECRET\nb", {});
        QVERIFY(!out.contains("SECRETSECRET"));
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
