#include <QtTest>
#include "tests/testmain.h"
#include "audio/gate.h"

// The app-state / audio-focus decisions behind the Android sink's pause and resume (the AAudio stream itself is
// device-only). PlayGate and nextStep are pure, so they run on the host.
class AudioGateTest : public QObject {
    Q_OBJECT
private slots:
    void defaultsToPlaying() {
        fugue::audio::PlayGate g;
        QVERIFY(g.appActive());
        QVERIFY(!g.focusLost());
        QVERIFY(g.shouldPlay());
        QCOMPARE(QString(g.reason()), QString());
        QVERIFY(g.focusHook() == nullptr);
    }
    void onlyActivePlays() {
        using namespace fugue::audio;
        PlayGate g;
        for (int s : {kAppSuspended, kAppHidden, kAppInactive}) {
            g.setAppState(s);
            QVERIFY2(!g.shouldPlay(), "a non-active app state must pause output");
            QCOMPARE(QString(g.reason()), QString("app not active"));
        }
        g.setAppState(kAppActive);
        QVERIFY(g.shouldPlay());
        // The values are Qt::ApplicationState's, which the app glue forwards as ints.
        QCOMPARE(kAppSuspended, int(Qt::ApplicationSuspended));
        QCOMPARE(kAppHidden, int(Qt::ApplicationHidden));
        QCOMPARE(kAppInactive, int(Qt::ApplicationInactive));
        QCOMPARE(kAppActive, int(Qt::ApplicationActive));
    }
    void focusLossPausesWhileActive() {
        using namespace fugue::audio;
        PlayGate g;
        g.setFocusLost(true);
        QVERIFY(g.appActive());
        QVERIFY(!g.shouldPlay());
        QCOMPARE(QString(g.reason()), QString("audio focus lost"));
        g.setFocusLost(false);
        QVERIFY(g.shouldPlay());
        // Backgrounded wins the reason when both apply.
        g.setFocusLost(true);
        g.setAppState(kAppHidden);
        QCOMPARE(QString(g.reason()), QString("app not active"));
    }
    void stepsFollowTheGate() {
        using namespace fugue::audio;
        QVERIFY(nextStep(true, true) == OutputStep::Keep);
        QVERIFY(nextStep(false, false) == OutputStep::Keep);
        QVERIFY(nextStep(true, false) == OutputStep::Pause);
        QVERIFY(nextStep(false, true) == OutputStep::Resume);
    }
    void focusHookRoundTrip() {
        using namespace fugue::audio;
        PlayGate g;
        static int calls = 0;
        g.setFocusHook([](bool acquire) {
            calls += acquire ? 1 : 100;
            return acquire;
        });
        QVERIFY(g.focusHook()(true));
        g.focusHook()(false);
        QCOMPARE(calls, 101);
    }
};

FUGUE_TEST_GUILESS_MAIN(AudioGateTest)
#include "audio_gate_test.moc"
