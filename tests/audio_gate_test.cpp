#include <QtTest>
#include "tests/testmain.h"
#include "audio/gate.h"

// The app-state / audio-focus decisions behind the Android sink's pause and resume (the AAudio stream itself is
// device-only). PlayGate, FocusMachine and nextStep are pure, so they run on the host.
using namespace fugue::audio;
using Action = FocusMachine::Action;
using State = FocusMachine::State;

namespace {
// What the sink does on every write: perform the focus side effects the machine asks for. `grant` is what the system
// answers a request with; `log` records "R"/"A" (request/abandon) in order.
QString service(FocusMachine& f, bool grant, int64_t now = 0) {
    QString log;
    for (int i = 0; i < 4; i++) {
        const Action a = f.nextAction(now);
        if (a == Action::None) break;
        if (a == Action::Abandon) {
            log += 'A';
            f.onAbandoned();
        } else {
            log += 'R';
            f.onRequest(grant, now);
        }
    }
    return log;
}
}  // namespace

class AudioGateTest : public QObject {
    Q_OBJECT
private slots:
    void defaultsToPlaying() {
        PlayGate g;
        QVERIFY(g.appActive());
        QVERIFY(g.shouldPlay());
        QCOMPARE(QString(g.reason()), QString());
        QVERIFY(g.focusHook() == nullptr);
        QVERIFY(g.focus().state() == State::None);
    }
    void onlyActivePlays() {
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
    void stepsFollowTheGate() {
        QVERIFY(nextStep(true, true) == OutputStep::Keep);
        QVERIFY(nextStep(false, false) == OutputStep::Keep);
        QVERIFY(nextStep(true, false) == OutputStep::Pause);
        QVERIFY(nextStep(false, true) == OutputStep::Resume);
    }
    void focusHookRoundTrip() {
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

    // First write while Active asks for focus; granted = playing.
    void firstWriteRequestsAndPlays() {
        FocusMachine f;
        QCOMPARE(service(f, true), QString("R"));
        QVERIFY(f.state() == State::Granted);
        QVERIFY(f.playing());
        QCOMPARE(service(f, true), QString());  // nothing more to do
    }
    // THE deadlock: a call (transient loss) and backgrounding in the same window, then back to the foreground.
    void transientLossThenBackgroundThenForegroundPlays() {
        FocusMachine f;
        service(f, true);
        f.onFocusChange(kFocusLossTransient);
        QVERIFY(f.state() == State::TransientLost);
        QVERIFY(!f.playing());
        f.setActive(false);  // backgrounded before any GAIN
        QCOMPARE(service(f, true), QString("A"));
        QVERIFY(f.state() == State::None);  // the loss died with the focus it belonged to
        QVERIFY(!f.playing());              // still backgrounded
        f.setActive(true);
        QCOMPARE(service(f, true), QString("R"));  // re-requested without waiting for a callback
        QVERIFY(f.playing());
        QVERIFY(f.state() == State::Granted);
    }
    // The same bounce when no write ran in between (abandon still pending when the app returns).
    void quickBounceStillAbandonsThenRequests() {
        FocusMachine f;
        service(f, true);
        f.onFocusChange(kFocusLossTransient);
        f.setActive(false);
        f.setActive(true);
        QCOMPARE(service(f, true), QString("AR"));
        QVERIFY(f.playing());
    }
    void permanentLossKeepsPlayingAndDoesNotReask() {
        FocusMachine f;
        service(f, true);
        f.onFocusChange(kFocusLoss);
        QVERIFY(f.state() == State::PermanentLost);
        QVERIFY(f.playing());
        QCOMPARE(service(f, true), QString());  // no GAIN will come; do not spin requesting
        f.onFocusChange(kFocusLossCanDuck);     // ducking is the system's job
        QVERIFY(f.playing());
        // A background trip abandons and the next foreground asks again.
        f.setActive(false);
        QCOMPARE(service(f, true), QString("A"));
        f.setActive(true);
        QCOMPARE(service(f, true), QString("R"));
        QVERIFY(f.state() == State::Granted);
    }
    void refusedRequestStaysPausedAndRetries() {
        FocusMachine f;
        QCOMPARE(service(f, false, 1000), QString("R"));  // mid-call: refused
        QVERIFY(f.state() == State::Refused);
        QVERIFY(!f.playing());
        QCOMPARE(service(f, false, 1500), QString());  // not before the retry interval
        QCOMPARE(service(f, true, 1000 + FocusMachine::kRetryMs), QString("R"));  // timed retry succeeds
        QVERIFY(f.playing());
        // Retry on return to Active.
        FocusMachine g;
        service(g, false, 0);
        g.setActive(false);
        QCOMPARE(service(g, false, 10), QString());  // nothing was held: nothing to abandon
        g.setActive(true);
        QCOMPARE(service(g, true, 20), QString("R"));
        QVERIFY(g.playing());
        // Retry on GAIN.
        FocusMachine h;
        service(h, false, 0);
        h.onFocusChange(kFocusGain);
        QCOMPARE(service(h, true, 5), QString("R"));
        QVERIFY(h.playing());
    }
    void transientLossThenGainResumes() {
        FocusMachine f;
        service(f, true);
        f.onFocusChange(kFocusLossTransient);
        QVERIFY(!f.playing());
        QCOMPARE(service(f, true), QString());  // keeps waiting for the gain, holds focus
        f.onFocusChange(kFocusGain);
        QVERIFY(f.playing());
        QVERIFY(f.state() == State::Granted);
    }
    void backgroundWhileGrantedAbandons() {
        FocusMachine f;
        service(f, true);
        f.setActive(false);
        QVERIFY(!f.playing());
        QCOMPARE(service(f, true), QString("A"));
        QVERIFY(f.state() == State::None);
        QCOMPARE(service(f, true), QString());  // backgrounded: no request
        // A stale callback after the abandon changes nothing.
        f.onFocusChange(kFocusLossTransient);
        f.onFocusChange(kFocusLoss);
        QVERIFY(f.state() == State::None);
        f.setActive(true);
        QVERIFY(f.playing());
    }
    void sinkCloseReleasesOnlyWhatIsHeld() {
        FocusMachine f;
        QVERIFY(!f.release());  // nothing held
        service(f, true);
        QVERIFY(f.release());
        QVERIFY(f.state() == State::None);
        QVERIFY(!f.release());
        // A refused request holds nothing.
        service(f, false);
        QVERIFY(!f.release());
    }
    void gateReasonsAndAppStateDrivesFocus() {
        PlayGate g;
        service(g.focus(), true);
        g.focus().onFocusChange(kFocusLossTransient);
        QCOMPARE(QString(g.reason()), QString("audio focus lost"));
        g.setAppState(kAppHidden);  // backgrounded wins the reason, and resets the loss
        QCOMPARE(QString(g.reason()), QString("app not active"));
        QVERIFY(g.focus().state() == State::None);
        g.setAppState(kAppActive);
        QVERIFY(g.shouldPlay());
    }
};

FUGUE_TEST_GUILESS_MAIN(AudioGateTest)
#include "audio_gate_test.moc"
