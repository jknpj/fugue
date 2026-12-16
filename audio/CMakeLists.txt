fugue_module(fugue_audio)
if(APPLE)
  find_library(AUDIOTOOLBOX_FRAMEWORK AudioToolbox REQUIRED)
  target_link_libraries(fugue_audio PUBLIC ${AUDIOTOOLBOX_FRAMEWORK})
elseif(WIN32)
  target_link_libraries(fugue_audio PUBLIC winmm)
elseif(ANDROID)
  # AAudio output (androidsink.cpp); log is NDK's liblog, kept explicit.
  target_link_libraries(fugue_audio PUBLIC aaudio log)
endif()
# Tracker modules (MOD/S3M/XM/IT, audio/module.cpp) play through libopenmpt, found with pkg-config ("libopenmpt").
#   AUTO (default): used when found; otherwise modules are refused with a warning.
#   ON: required (the Flatpak build sets it), so modules cannot be missing silently.
#   OFF: never used.
set(FUGUE_OPENMPT AUTO CACHE STRING "tracker-module playback via libopenmpt: AUTO, ON or OFF")
set_property(CACHE FUGUE_OPENMPT PROPERTY STRINGS AUTO ON OFF)
string(TOUPPER "${FUGUE_OPENMPT}" _fugue_openmpt)
if(NOT _fugue_openmpt STREQUAL "OFF")
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(OPENMPT QUIET IMPORTED_TARGET libopenmpt)
  endif()
  if(NOT OPENMPT_FOUND)
    find_path(OPENMPT_INCLUDE_DIR libopenmpt/libopenmpt.h)
    find_library(OPENMPT_LIBRARY NAMES openmpt libopenmpt)
    if(OPENMPT_INCLUDE_DIR AND OPENMPT_LIBRARY)
      add_library(fugue_openmpt UNKNOWN IMPORTED)
      set_target_properties(fugue_openmpt PROPERTIES IMPORTED_LOCATION "${OPENMPT_LIBRARY}"
                            INTERFACE_INCLUDE_DIRECTORIES "${OPENMPT_INCLUDE_DIR}")
      set(OPENMPT_FOUND TRUE)
    endif()
  endif()
  if(OPENMPT_FOUND)
    message(STATUS "fugue-qt: libopenmpt ${OPENMPT_VERSION} - tracker modules play")
    if(TARGET PkgConfig::OPENMPT)
      target_link_libraries(fugue_audio PUBLIC PkgConfig::OPENMPT)
    else()
      target_link_libraries(fugue_audio PUBLIC fugue_openmpt)
    endif()
    target_compile_definitions(fugue_audio PRIVATE FUGUE_HAVE_OPENMPT=1)
  elseif(_fugue_openmpt STREQUAL "AUTO")
    message(WARNING "fugue-qt: libopenmpt not found (pkg-config libopenmpt) - tracker modules (MOD/S3M/XM/IT) will be "
                    "refused. Install libopenmpt-dev or point CMAKE_PREFIX_PATH at a libopenmpt prefix to play them.")
  else()
    message(FATAL_ERROR "fugue-qt: FUGUE_OPENMPT=${FUGUE_OPENMPT} but libopenmpt was not found (pkg-config libopenmpt)")
  endif()
endif()

# MIDI (audio/midi.cpp): Standard MIDI Files rendered by the vendored TinySoundFont from a General MIDI soundfont the
# platform supplies (Android ships one as an asset). ON on Android, OFF elsewhere so desktop behaviour is unchanged;
# desktop builds can opt in with -DFUGUE_MIDI=ON (they then need setMidiSoundfontProvider to point at an SF2/SF3).
if(ANDROID)
  option(FUGUE_MIDI "MIDI playback through TinySoundFont" ON)
else()
  option(FUGUE_MIDI "MIDI playback through TinySoundFont" OFF)
endif()
if(FUGUE_MIDI)
  target_compile_definitions(fugue_audio PRIVATE FUGUE_HAVE_MIDI=1)
endif()
