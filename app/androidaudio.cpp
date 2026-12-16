#include "app/androidaudio.h"
#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QGuiApplication>
#include <QtCore/qcoreapplication_platform.h>
#include <QtCore/qjnienvironment.h>
#include <QtCore/qjniobject.h>
#include <jni.h>
#include "audio/gate.h"
#include "audio/midi.h"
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
    // The APPLICATION context, never the Activity: focus is keyed to the AudioManager instance, and an Activity that is
    // recreated would otherwise leak its request (abandon would go through a different manager and miss).
    QJniObject act = QNativeInterface::QAndroidApplication::context();
    if (!act.isValid()) return false;
    QJniObject ctx = act.callObjectMethod("getApplicationContext", "()Landroid/content/Context;");
    if (!ctx.isValid()) ctx = act;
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

// AudioManager.AUDIOFOCUS_* codes go to the focus state machine (audio/gate.h), which decides what each means.
void JNICALL jniFocusChanged(JNIEnv*, jclass, jint change) {
    audio::PlayGate& g = audio::PlayGate::instance();
    g.focus().onFocusChange(int(change));
    audio::note("android focus: change " + std::to_string(int(change)) + " -> state " +
                std::to_string(int(g.focus().state())) + (g.shouldPlay() ? " (playing)" : " (paused)"));
}
// The General MIDI soundfont ships as an APK asset (packaging/android/assets/midi). TinySoundFont reads a file, so the
// first MIDI clip copies it to app storage and returns that path. The copy is trusted only while its SHA-256 equals the one
// the build computed from the asset (FUGUE_MIDI_SF_SHA256): same size with other content (a half-written copy, an older
// font after an update) is replaced, and a copy that does not verify is refused instead of handed to the synth.
// Runs on the MIDI worker thread, never at startup.
bool sha256Matches(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    QCryptographicHash h(QCryptographicHash::Sha256);
    if (!h.addData(&f)) return false;
    return QString::fromLatin1(h.result().toHex()).compare(QStringLiteral(FUGUE_MIDI_SF_SHA256), Qt::CaseInsensitive) == 0;
}

std::string midiSoundfontPath(std::string* why) {
    const QString asset = QStringLiteral("assets:/midi/fugue-gm.sf3");
    QFile src(asset);
    if (!src.exists()) {
        if (why) *why = "asset missing: " + asset.toStdString();
        return {};
    }
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/midi");
    QDir().mkpath(dir);
    const QString dst = dir + QStringLiteral("/fugue-gm.sf3");
    if (!sha256Matches(dst)) {
        QFile::remove(dst);
        const QString tmp = dst + QStringLiteral(".part");
        QFile::remove(tmp);
        if (!src.copy(tmp)) {
            QFile::remove(tmp);
            if (why) *why = "cannot copy the soundfont to " + dst.toStdString() + ": " + src.errorString().toStdString();
            return {};
        }
        if (!sha256Matches(tmp)) {
            QFile::remove(tmp);
            if (why) *why = "the copied soundfont does not match its checksum (disk full or asset damaged)";
            return {};
        }
        if (!QFile::rename(tmp, dst)) {
            QFile::remove(tmp);
            if (why) *why = "cannot move the soundfont into place: " + dst.toStdString();
            return {};
        }
    }
    return dst.toStdString();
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
    audio::setMidiSoundfontProvider(&midiSoundfontPath);
    QObject::connect(qApp, &QGuiApplication::applicationStateChanged, qApp, [](Qt::ApplicationState s) {
        audio::PlayGate::instance().setAppState(int(s));
        audio::note(std::string("android app state -> ") + stateName(int(s)));
    });
}

}  // namespace fugue::app
#endif
