#include "app/androidaudio.h"
#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QGuiApplication>
#include <QtCore/qcoreapplication_platform.h>
#include <QtCore/qjnienvironment.h>
#include <QtCore/qjniobject.h>
#include <jni.h>
#include "audio/gate.h"
#include "audio/note.h"

namespace fugue::app {
namespace {
constexpr const char* kJavaClass = "io/github/toomykins/fugue/FugueAudioFocus";

const char* stateName(int s) {
    switch (s) {
        case audio::kAppSuspended: return "suspended";
        case audio::kAppHidden: return "hidden";
        case audio::kAppInactive: return "inactive";
        case audio::kAppActive: return "active";
        default: return "?";
    }
}

// Runs on the AAudio output thread (or the thread closing the sink). QJniObject attaches the calling thread.
bool focusHook(bool acquire) {
    QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid()) return false;
    if (acquire) {
        const jboolean granted = QJniObject::callStaticMethod<jboolean>(
            kJavaClass, "request", "(Landroid/content/Context;)Z", ctx.object());
        audio::note(std::string("android focus: request -> ") + (granted ? "granted" : "refused"));
        return granted;
    }
    QJniObject::callStaticMethod<void>(kJavaClass, "abandon", "(Landroid/content/Context;)V", ctx.object());
    audio::note("android focus: abandoned");
    return true;
}

// AudioManager.AUDIOFOCUS_*: 1 gain, -1 loss, -2 transient loss, -3 transient loss (duck allowed). Only the transient
// loss pauses output; a permanent loss or a duck request is left to the system (it ducks a game stream itself).
void JNICALL jniFocusChanged(JNIEnv*, jclass, jint change) {
    audio::PlayGate& g = audio::PlayGate::instance();
    if (change == 1) {
        g.setFocusLost(false);
        audio::note("android focus: gained");
    } else if (change == -2) {
        g.setFocusLost(true);
        audio::note("android focus: lost (transient) - pausing output");
    } else {
        audio::note("android focus: change " + std::to_string(int(change)) + " (not pausing)");
    }
}

const JNINativeMethod kNativeMethods[] = {
    {const_cast<char*>("nativeFocusChanged"), const_cast<char*>("(I)V"), reinterpret_cast<void*>(jniFocusChanged)},
};
}  // namespace

void androidInstallAudio() {
    static bool done = false;
    if (done || !qApp) return;
    done = true;
    QJniEnvironment env;
    if (!env.registerNativeMethods(kJavaClass, kNativeMethods, int(sizeof(kNativeMethods) / sizeof(kNativeMethods[0]))))
        audio::note("android focus: native callback registration failed (focus losses will not pause output)");
    audio::PlayGate& g = audio::PlayGate::instance();
    g.setAppState(int(QGuiApplication::applicationState()));
    g.setFocusHook(&focusHook);
    QObject::connect(qApp, &QGuiApplication::applicationStateChanged, qApp, [](Qt::ApplicationState s) {
        audio::PlayGate::instance().setAppState(int(s));
        audio::note(std::string("android app state -> ") + stateName(int(s)));
    });
}

}  // namespace fugue::app
#endif
