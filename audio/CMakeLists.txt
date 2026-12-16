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
      # FUGUE_OPENMPT_LINK_LIBS: what a static libopenmpt needs besides itself (the Android build passes the C++ runtime's and
      # zlib's link names; a shared libopenmpt and the pkg-config path carry theirs).
      set(FUGUE_OPENMPT_LINK_LIBS "" CACHE STRING "libraries a static libopenmpt needs at link time")
      set_target_properties(fugue_openmpt PROPERTIES IMPORTED_LOCATION "${OPENMPT_LIBRARY}"
                            INTERFACE_INCLUDE_DIRECTORIES "${OPENMPT_INCLUDE_DIR}"
                            INTERFACE_LINK_LIBRARIES "${FUGUE_OPENMPT_LINK_LIBS}")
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

# MIDI (audio/midi.cpp): Standard MIDI Files rendered by the vendored TinySoundFont from the General MIDI soundfont Fugue
# ships (packaging/android/assets/midi/fugue-gm.sf3: an APK asset on Android, installed next to the executable on desktop;
# see app/CMakeLists.txt and audio/midi_desktop.cpp). ON on every platform; -DFUGUE_MIDI=OFF refuses MIDI as unsupported.
option(FUGUE_MIDI "MIDI playback through TinySoundFont" ON)
if(FUGUE_MIDI)
  target_compile_definitions(fugue_audio PRIVATE FUGUE_HAVE_MIDI=1)
endif()
# MP3 (audio/mp3.cpp): decoded with the vendored dr_mp3 (public domain / MIT-0). ON on every platform; OFF refuses MP3 as
# unsupported, as before.
option(FUGUE_MP3 "MP3 playback through dr_mp3" ON)
if(FUGUE_MP3)
  target_compile_definitions(fugue_audio PRIVATE FUGUE_HAVE_MP3=1)
endif()