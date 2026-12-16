#include "audio/gate.h"

namespace fugue::audio {

PlayGate& PlayGate::instance() {
    static PlayGate g;
    return g;
}

}  // namespace fugue::audio
