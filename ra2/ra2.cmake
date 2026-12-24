# SPDX-License-Identifier: GPL-3.0-or-later
# The Red Alert 2 game built from the vendored rebuild tree (vendor/ra2-rebuild), included by the top-level
# CMakeLists.txt after it has defined ra2_port (port/), ra2_host_objs (the SDL host, platform/sdl) and SDL3.
# From redalert2-decomp's branch ports-on-rebuild (native/rb/CMakeLists.txt, lanes P1 to P11), which linked a
# src-based build's port library and host objects; here they are targets of this project.
#
# Steps: generate the units (ra2/tools/ra2_units.py), compile them with the YR build's flags (ra2_probe.py
# --print-flags), bind the data they read but do not define (ra2_data.py: .bss storage; ra2_original_data.py:
# initialised globals loaded from the user's game.exe at run time), bind undefined functions to the rebuild's
# definition at the same original address (ra2_aliases.py), close the link over the rest with traps
# (tools/link_closure.py), and before the link give repeated header constants select-any semantics
# (weaken_duplicates.py) and move the units' static initialisers out of dyld's list
# (yr/tools/defer_initializers.py, __DATA,__rb_init_func) so that glue/rb_host_glue.cpp runs them after the
# game.exe load. Names and addresses come from vendor/ra2-rebuild/symbols.tsv; no game file is read to build.
set(RB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ra2")
set(RB_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
option(RB_NON_MATCHING "Compile the rebuild's parked drafts too (-DRA2_NON_MATCHING; WinMain is one of them)" ON)
set(RB_PYTHON3 "${Python3_EXECUTABLE}")
set(RB_PYTHON "${Python3_EXECUTABLE}")
set(rb_port_archive "$<TARGET_FILE:ra2_port>")
set(rb_host_objs "$<TARGET_OBJECTS:ra2_host_objs>")
# The iOS form (CMAKE_SYSTEM_NAME=iOS; build.sh ios): the app is RA2.app (bundle id io.github.ra2native.RA2Single),
# SDL3 built statically from RA2_SDL_SOURCE, and the user's game read at run time as on the Mac.
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  set(RB_IOS ON)
  set(RB_SDL3 "$<TARGET_FILE:SDL3-static>")
  set(rb_frameworks Foundation UIKit UniformTypeIdentifiers AVFAudio CoreGraphics)
  # SDL3's own (its static library's interface).
  set(rb_sdl_frameworks AVFoundation AudioToolbox CoreAudio CoreBluetooth CoreHaptics CoreMedia CoreMotion CoreVideo GameController
      IOKit Metal OpenGLES QuartzCore UIKit CoreFoundation)
  set(rb_closure_sys "--sdk=${CMAKE_OSX_SYSROOT}" --frameworks ${rb_frameworks} --system-libs "${RB_SDL3}")
elseif(WIN32)
  # The x86_64 Windows build (lane P13; cmake/windows.cmake): COFF objects read in the Mach-O spelling by the link
  # tools (RB_TARGET=windows for the rebuild's own), the toolchain's system libraries, SDL3 built from source.
  set(RB_IOS OFF)
  set(RB_SDL3 SDL3::SDL3)
  set(rb_closure_sys --target windows "--nm=${CMAKE_NM}" "--sysroot=${RA2_LLVM_MINGW}/x86_64-w64-mingw32"
      --system-libs "$<TARGET_FILE:SDL3-static>")
  if(CMAKE_HOST_APPLE)
    execute_process(COMMAND xcrun --sdk macosx --show-sdk-path OUTPUT_VARIABLE rb_mac_sdk OUTPUT_STRIP_TRAILING_WHITESPACE)
    set(rb_probe_target --target windows --host-headers "${rb_mac_sdk}/usr/include")
  else()
    # A Windows host (lane P42): no macOS SDK, so the tracked list of the headers it would have left out.
    set(rb_probe_target --target windows --host-headers "${RB_ROOT}/yr/data/host_c_headers.txt")
  endif()
  set(rb_layouts_target --target windows "--cxx=${CMAKE_CXX_COMPILER}")
elseif(RA2_LINUX)
  # The x86_64 Linux build (lane L1; cmake/linux.cmake): ELF objects, named as COFF's (no leading underscore) and read
  # in the Mach-O spelling by the link tools as on Windows (RB_TARGET=linux for the rebuild's own); the units with the
  # Mac's LP64 flags; the libraries the compiler's driver links, zlib and SDL3 as system exports (link_closure.py).
  set(RB_IOS OFF)
  set(RB_SDL3 SDL3::SDL3)
  set(rb_closure_sys --target linux "--nm=${CMAKE_NM}" "--cxx=${CMAKE_CXX_COMPILER}" ${RA2_LINUX_CLOSURE_ARGS}
      --system-libs ${RA2_LINUX_SYSTEM_LIBS})
  if(RA2_ANDROID)
    set(rb_probe_target --target android)   # lane A1: the Linux build's flags with -fsigned-char
  else()
    set(rb_probe_target --target linux)
  endif()
  set(rb_layouts_target --target linux "--cxx=${CMAKE_CXX_COMPILER}")
else()
  set(RB_IOS OFF)
  set(RB_SDL3 SDL3::SDL3)
  if(TARGET SDL3-shared)
    # SDL built from RA2_SDL_SOURCE (build.sh mac / mac-one, lane P98): the closure takes SDL's exports from that dylib,
    # the one the app links and bundles, not from Homebrew's (issue #12: without Homebrew's sdl3 every SDL call was a trap).
    set(rb_closure_sys --sdk= --frameworks Foundation AppKit --system-libs "$<TARGET_FILE:SDL3-shared>")
    set(rb_closure_deps SDL3-shared)
  else()
    set(rb_closure_sys --sdk= --frameworks Foundation AppKit --system-libs)
  endif()
endif()
if(WIN32)
  set(rb_tool_target windows)
elseif(RA2_LINUX)
  set(rb_tool_target linux)
else()
  set(rb_tool_target apple)
endif()
set(rb_env "${CMAKE_COMMAND}" -E env "RB_TARGET=${rb_tool_target}")

# The generated tree (at configure time; re-run when the pin, the fixups or a glue append change).
set(RB_GEN "${CMAKE_CURRENT_BINARY_DIR}/gen")
execute_process(COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tools/ra2_units.py" --out "${RB_GEN}" RESULT_VARIABLE rb_rc)
if(rb_rc)
  message(FATAL_ERROR "ra2_units.py failed")
endif()
execute_process(COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tools/ra2_probe.py" --gen "${RB_GEN}" --print-flags ${rb_probe_target}
                OUTPUT_VARIABLE rb_unit_flags RESULT_VARIABLE rb_rc)
if(rb_rc)
  message(FATAL_ERROR "ra2_probe.py --print-flags failed")
endif()
# Two-word options kept together (CMake folds repeated options: the second -include went missing).
set(rb_unit_options "")
set(rb_pending "")
foreach(rb_flag IN LISTS rb_unit_flags)
  if(rb_pending)
    # The second word quoted (lane P48): SHELL: splits as a Unix shell would, so a path with a space stays one word
    # (ra2_probe.py --print-flags gives every path in forward slashes: a backslash there would be an escape).
    list(APPEND rb_unit_options "SHELL:${rb_pending} \"${rb_flag}\"")
    set(rb_pending "")
  elseif(rb_flag MATCHES "^-(include|idirafter|isystem|Xclang|arch)$")
    set(rb_pending "${rb_flag}")
  else()
    list(APPEND rb_unit_options "${rb_flag}")
  endif()
endforeach()
file(GLOB rb_appends "${RB_DIR}/glue/*.inc")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${rb_appends} "${RB_DIR}/PIN" "${RB_DIR}/fixups.json"
  "${RB_DIR}/tools/ra2_units.py" "${RB_DIR}/tools/ra2_probe.py")
include("${RB_GEN}/units.cmake")
if(WIN32 OR RA2_LINUX)
  # COFF spellings of the units' assembler labels (yr/tools/yr_coff.py): RB_NATIVE_UNITS names the copies. ELF's
  # spelling is the same (lane L1).
  execute_process(COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/yr/tools/yr_coff.py" --gen "${RB_GEN}" --out "${RB_GEN}/coff_units.cmake"
                  --var RB_NATIVE_UNITS RESULT_VARIABLE rb_rc)
  if(rb_rc)
    message(FATAL_ERROR "yr_coff.py failed")
  endif()
  include("${RB_GEN}/coff_units.cmake")
endif()

# The units.
# Lane P8: native additions compiled as units (the units' flags and headers; no port rewrites, no VC6 for-scope rewrite):
# glue/unit/*.cpp (HD vehicles).
file(GLOB rb_unit_glue CONFIGURE_DEPENDS "${RB_DIR}/glue/unit/*.cpp")
if(WIN32)
  ra2_windows_coff_sources(rb_unit_glue ${rb_unit_glue})
elseif(RA2_LINUX)
  ra2_linux_elf_sources(rb_unit_glue ${rb_unit_glue})
endif()
add_library(rb_units_objs OBJECT ${RB_NATIVE_UNITS} ${rb_unit_glue})
set_target_properties(rb_units_objs PROPERTIES CXX_STANDARD 17)
target_compile_options(rb_units_objs PRIVATE ${rb_unit_options})
if(RB_NON_MATCHING)
  target_compile_definitions(rb_units_objs PRIVATE RA2_NON_MATCHING)
endif()

# The host's hooks and the native bodies outside any unit; the VC6 C runtime spellings (the YR port's).
file(GLOB rb_glue_sources CONFIGURE_DEPENDS "${RB_DIR}/glue/*.cpp")
list(APPEND rb_glue_sources "${RB_ROOT}/yr/glue/yr_crt.cpp")
if(WIN32)
  ra2_windows_coff_sources(rb_glue_sources ${rb_glue_sources})
elseif(RA2_LINUX)
  ra2_linux_elf_sources(rb_glue_sources ${rb_glue_sources})
endif()
add_library(rb_glue_objs OBJECT ${rb_glue_sources})
set_target_properties(rb_glue_objs PROPERTIES CXX_STANDARD 17)
target_compile_options(rb_glue_objs PRIVATE -O2)

# Data: the undefined names of units + port, bound by the rebuild catalog.
file(GENERATE OUTPUT "${RB_GEN}/link_inputs0.txt"
     CONTENT "$<JOIN:$<TARGET_OBJECTS:rb_units_objs>;${rb_port_archive},\n>\n")
add_custom_command(
  OUTPUT "${RB_GEN}/rb_bss_globals.cpp" "${RB_GEN}/rb_original_data.cpp" "${RB_GEN}/rb_bss_aliases.tsv"
  COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/tools/link_closure.py" --inputs "${RB_GEN}/link_inputs0.txt"
          --host ${rb_host_objs} --out "${RB_GEN}/link_closure0.c" ${rb_closure_sys} --list-undefined "${RB_GEN}/undefined.txt"
  COMMAND ${rb_env} "${RB_PYTHON}" -B "${RB_DIR}/tools/ra2_data.py" --gen "${RB_GEN}" --undefined "${RB_GEN}/undefined.txt"
  COMMAND "${RB_PYTHON}" -B "${RB_DIR}/tools/ra2_original_data.py" --gen "${RB_GEN}"
  DEPENDS rb_units_objs ra2_port ra2_host_objs ${rb_closure_deps} $<TARGET_OBJECTS:rb_units_objs> "${rb_port_archive}" "${RB_DIR}/tools/ra2_data.py"
          "${RB_DIR}/tools/ra2_original_data.py" "${RB_ROOT}/tools/link_closure.py"
  WORKING_DIRECTORY "${RB_GEN}" COMMAND_EXPAND_LISTS VERBATIM)
# The original's save format (lane P4): field maps from the units' i686 and arm64 record layouts.
add_custom_command(
  OUTPUT "${RB_GEN}/rb_original_layouts.cpp"
  COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tools/ra2_original_layouts.py" --gen "${RB_GEN}" --out "${RB_GEN}/rb_original_layouts.cpp"
          --report "${RB_GEN}/rb_original_layouts.json" --members "${RB_GEN}/rb_original_layouts_members.json" -j 8 ${rb_layouts_target}
  DEPENDS ${RB_NATIVE_UNITS} "${RB_DIR}/tools/ra2_original_layouts.py" "${RB_DIR}/data/original_save_types.txt"
          "${RB_ROOT}/tools/original_layouts.py"
  WORKING_DIRECTORY "${RB_GEN}" VERBATIM)
set(rb_data_sources "${RB_GEN}/rb_bss_globals.cpp" "${RB_GEN}/rb_original_data.cpp" "${RB_GEN}/rb_original_layouts.cpp")
if(WIN32)
  ra2_windows_coff_sources(rb_data_sources ${rb_data_sources})   # their __asm__ names in the COFF spelling
elseif(RA2_LINUX)
  ra2_linux_elf_sources(rb_data_sources ${rb_data_sources})      # ELF's is the same
endif()
add_library(rb_data_objs OBJECT ${rb_data_sources})
set_target_properties(rb_data_objs PROPERTIES CXX_STANDARD 17)
target_compile_options(rb_data_objs PRIVATE -O2 -fno-zero-initialized-in-bss)

# Functions: aliases by address, then traps for the rest.
file(GENERATE OUTPUT "${RB_GEN}/link_inputs.txt"
     CONTENT "$<JOIN:$<TARGET_OBJECTS:rb_units_objs>;$<TARGET_OBJECTS:rb_data_objs>;$<TARGET_OBJECTS:rb_glue_objs>;${rb_port_archive},\n>\n")
file(GENERATE OUTPUT "${RB_GEN}/link_order.txt" CONTENT "$<JOIN:$<TARGET_OBJECTS:rb_units_objs>,\n>\n")
add_custom_command(
  OUTPUT "${RB_GEN}/link_closure.c" "${RB_GEN}/alias_list.txt" "${RB_GEN}/link_closure.json"
  COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/tools/link_closure.py" --inputs "${RB_GEN}/link_inputs.txt"
          --host ${rb_host_objs} --out "${RB_GEN}/link_closure1.c" ${rb_closure_sys} --list-undefined "${RB_GEN}/undefined1.txt"
  COMMAND ${rb_env} "${RB_PYTHON}" -B "${RB_DIR}/tools/ra2_aliases.py" --gen "${RB_GEN}" --undefined "${RB_GEN}/undefined1.txt"
          --inputs "${RB_GEN}/link_inputs.txt" --extra "${RB_GEN}/rb_bss_aliases.tsv" "${RB_DIR}/data/aliases.tsv" --out "${RB_GEN}/rb_aliases.tsv"
  COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/tools/link_closure.py" --inputs "${RB_GEN}/link_inputs.txt"
          --host ${rb_host_objs} --out "${RB_GEN}/link_closure.c" ${rb_closure_sys}
          --aliases "${RB_GEN}/rb_aliases.tsv" --alias-list "${RB_GEN}/alias_list.txt"
  DEPENDS rb_units_objs rb_data_objs rb_glue_objs ra2_port ra2_host_objs ${rb_closure_deps} $<TARGET_OBJECTS:rb_units_objs> $<TARGET_OBJECTS:rb_data_objs>
          $<TARGET_OBJECTS:rb_glue_objs> "${rb_port_archive}" "${RB_GEN}/rb_bss_aliases.tsv"
          "${RB_DIR}/tools/ra2_aliases.py" "${RB_DIR}/data/aliases.tsv" "${RB_ROOT}/tools/link_closure.py"
  WORKING_DIRECTORY "${RB_GEN}" COMMAND_EXPAND_LISTS VERBATIM)

set(rb_game_objects ${rb_host_objs} $<TARGET_OBJECTS:rb_units_objs> $<TARGET_OBJECTS:rb_data_objs>
    $<TARGET_OBJECTS:rb_glue_objs> "${RB_GEN}/link_closure.c")
if(RA2_ANDROID)
  # Android (lane A1): SDL's Java activity loads the game as libmain.so (SDL linked into it, static) and calls its main
  # (android/app: RA2Activity.getMainFunction).
  add_library(ra2-native SHARED ${rb_game_objects})
  # (The two-game app's libmain.so is its thin host, yr/combined.cmake: this one is then only the engine's step.)
  if(RA2_NATIVE_COMBINED)
    set_target_properties(ra2-native PROPERTIES OUTPUT_NAME ra2-native)
  else()
    set_target_properties(ra2-native PROPERTIES OUTPUT_NAME main)
  endif()
else()
  add_executable(ra2-native ${rb_game_objects})
endif()
set_source_files_properties("${RB_GEN}/link_closure.c" PROPERTIES COMPILE_OPTIONS "-O1")
if(WIN32)
  # ra2-native.exe (console: the test runs read its output) and RA2Native.exe (GUI subsystem, the players' build) from
  # the same objects; select-any for repeated definitions, the initialisers in link order, the units' own moved to
  # .rbini$m (run by glue/rb_host_glue.cpp after the game.exe load), the address aliases as -alternatename
  # directives in link_closure.c.
  target_link_libraries(ra2-native PRIVATE SDL3::SDL3 ra2_port)
  ra2_windows_game_link(ra2-native)
  add_custom_command(TARGET ra2-native PRE_LINK
    COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/yr/tools/defer_initializers.py" --inputs "${RB_GEN}/link_order.txt"
            --section __rb_init_func --coff-section .rbini$m --only /rb_units_objs.dir/
    VERBATIM)
  ra2_windows_gui_exe("${rb_host_objs};$<TARGET_OBJECTS:rb_units_objs>;$<TARGET_OBJECTS:rb_data_objs>;$<TARGET_OBJECTS:rb_glue_objs>;${RB_GEN}/link_closure.c"
                      "SDL3::SDL3;ra2_port")
  if(TARGET RA2Native)
    add_dependencies(RA2Native ra2-native)   # after ra2-native's PRE_LINK has moved the initialisers
  endif()
  # The played routes on ra2-native.exe under Wine (label ra2-wine; tools/ra2_wine.sh stands in for the binary, a fresh
  # prefix per test under the build folder); skipped (77) without Wine (RA2_NATIVE_WINE) or the installed game.
  set(RB_DATA_DIR "$ENV{RA2_DATA_DIR}" CACHE PATH "The user's installed game (read only, at run time; the played checks skip without it)")
  set(RB_GAME_EXE "" CACHE FILEPATH "The game.exe whose stored data the game loads (default: the one in RB_DATA_DIR)")
  if(NOT RB_GAME_EXE AND RB_DATA_DIR)
    set(RB_GAME_EXE "${RB_DATA_DIR}/game.exe")
  endif()
  foreach(rb_route skirmish exit save combat production forcewin)
    add_test(NAME ra2-windows-${rb_route}-wine COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_routes.py" --route ${rb_route}
             --binary "${RB_DIR}/tools/ra2_wine.sh" --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
             --work "${CMAKE_CURRENT_BINARY_DIR}/tests/${rb_route}")
    set_tests_properties(ra2-windows-${rb_route}-wine PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 900 LABELS ra2-wine
      ENVIRONMENT "RB_WINDOWS_EXE=$<TARGET_FILE:ra2-native>;RB_WINE_PREFIX=${CMAKE_CURRENT_BINARY_DIR}/wine/rb-${rb_route};RA2_NATIVE_WINE=${RA2_NATIVE_WINE}")
  endforeach()
  return()   # the other played checks run the Mac build
elseif(RB_IOS)
  set(rb_link_frameworks "")
  foreach(f IN LISTS rb_frameworks rb_sdl_frameworks)
    list(APPEND rb_link_frameworks "-framework ${f}")
  endforeach()
  list(REMOVE_DUPLICATES rb_link_frameworks)
  target_link_libraries(ra2-native PRIVATE SDL3-static ra2_port z ${rb_link_frameworks})
  target_link_options(ra2-native PRIVATE "LINKER:-alias_list,${RB_GEN}/alias_list.txt")
  # The bundle: main's Info.plist template (packaging/ios/Info.plist.in, read only) with the RA2 app's own name and id.
  if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
    set(RA2_IOS_PLATFORM iPhoneSimulator)
    set(RA2_IOS_PLATFORM_NAME iphonesimulator)
  else()
    set(RA2_IOS_PLATFORM iPhoneOS)
    set(RA2_IOS_PLATFORM_NAME iphoneos)
  endif()
  execute_process(COMMAND xcrun --sdk ${RA2_IOS_PLATFORM_NAME} --show-sdk-version
                  OUTPUT_VARIABLE rb_ios_sdk_version OUTPUT_STRIP_TRAILING_WHITESPACE)
  set(RA2_IOS_SDK_NAME "${RA2_IOS_PLATFORM_NAME}${rb_ios_sdk_version}")
  # The home-screen name (the user, 2026-11-24): "RA2", as the Mac app is RA2.app. The bundle id stays
  # io.github.ra2native.RA2Single, distinct from the combined app's (io.github.ra2native.RA2, RA2YR.app).
  set(RA2_IOS_APP_NAME "RA2")
  configure_file("${RB_ROOT}/packaging/ios/Info.plist.in" "${CMAKE_CURRENT_BINARY_DIR}/ios/Info.plist.in" @ONLY)
  set_target_properties(ra2-native PROPERTIES
    MACOSX_BUNDLE TRUE
    OUTPUT_NAME RA2
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/ios/Info.plist.in"
    MACOSX_BUNDLE_EXECUTABLE_NAME RA2
    MACOSX_BUNDLE_GUI_IDENTIFIER io.github.ra2native.RA2Single
    MACOSX_BUNDLE_BUNDLE_VERSION 1
    MACOSX_BUNDLE_SHORT_VERSION_STRING 0.1)
  # SDL3's licence and the home-screen icons, as main's ra2_ios_app (native/CMakeLists.txt): the audit
  # (packaging/audit_ios_bundle.py) requires them; never game data.
  if(NOT EXISTS "${RA2_SDL_SOURCE}/LICENSE.txt")
    message(FATAL_ERROR "RA2_SDL_SOURCE (${RA2_SDL_SOURCE}) has no LICENSE.txt")
  endif()
  # As licenses/SDL3-LICENSE.txt (lane P98: the release's notices share that folder).
  set(rb_sdl_licence "${CMAKE_CURRENT_BINARY_DIR}/ios/SDL3-LICENSE.txt")
  configure_file("${RA2_SDL_SOURCE}/LICENSE.txt" "${rb_sdl_licence}" COPYONLY)
  target_sources(ra2-native PRIVATE "${rb_sdl_licence}")
  set_source_files_properties("${rb_sdl_licence}" PROPERTIES MACOSX_PACKAGE_LOCATION "licenses")
  # libarchive's (vendor/libarchive, in the host's sources on Apple platforms): its BSD-2-Clause notice.
  set(rb_libarchive_licence "${CMAKE_CURRENT_BINARY_DIR}/ios/libarchive-COPYING.txt")
  configure_file("${RB_ROOT}/vendor/libarchive/COPYING" "${rb_libarchive_licence}" COPYONLY)
  target_sources(ra2-native PRIVATE "${rb_libarchive_licence}")
  set_source_files_properties("${rb_libarchive_licence}" PROPERTIES MACOSX_PACKAGE_LOCATION "licenses")
  set(rb_icon_dir "${CMAKE_CURRENT_BINARY_DIR}/ios/icons")
  set(rb_icon_commands)
  set(rb_icon_files)
  foreach(icon AppIcon60x60@2x.png:120 AppIcon60x60@3x.png:180 AppIcon76x76@2x~ipad.png:152 AppIcon83.5x83.5@2x~ipad.png:167)
    string(REPLACE ":" ";" icon "${icon}")
    list(GET icon 0 icon_name)
    list(GET icon 1 icon_size)
    list(APPEND rb_icon_commands COMMAND sips -z ${icon_size} ${icon_size} "${rb_icon_dir}/icon.png" --out "${rb_icon_dir}/${icon_name}")
    list(APPEND rb_icon_files "${rb_icon_dir}/${icon_name}")
  endforeach()
  add_custom_command(OUTPUT ${rb_icon_files}
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${rb_icon_dir}"
    COMMAND "${RB_PYTHON3}" -I "${RB_ROOT}/packaging/make_icon.py" --full-bleed "${rb_icon_dir}/icon.png"
    ${rb_icon_commands}
    DEPENDS "${RB_ROOT}/packaging/make_icon.py" COMMENT "iOS app icon (RA2)" VERBATIM)
  add_custom_target(ra2-ios-icons DEPENDS ${rb_icon_files})
  add_dependencies(ra2-native ra2-ios-icons)
  add_custom_command(TARGET ra2-native POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy ${rb_icon_files} "$<TARGET_BUNDLE_DIR:ra2-native>" VERBATIM)
elseif(RA2_LINUX)
  # Lane L1: lld with the address aliases as --defsym lines (alias_list.txt) and repeated definitions kept first in link
  # order, as on Windows (cmake/linux.cmake), so no weaken_duplicates.py; defer_initializers.py moves the units'
  # initialisers out of .init_array into rb_init_func (its ELF name for __rb_init_func), run by glue/rb_host_glue.cpp
  # after the game.exe load.
  target_link_libraries(ra2-native PRIVATE SDL3::SDL3 ra2_port)
  ra2_linux_game_link(ra2-native "${RB_GEN}/alias_list.txt")
else()
  target_link_libraries(ra2-native PRIVATE SDL3::SDL3 ra2_port z "-framework Foundation" "-framework AppKit")
  target_link_options(ra2-native PRIVATE "LINKER:-alias_list,${RB_GEN}/alias_list.txt" "LINKER:-rpath,/opt/homebrew/lib")
endif()
set_property(TARGET ra2-native APPEND PROPERTY LINK_DEPENDS "${RB_GEN}/alias_list.txt")
if(NOT RA2_LINUX)   # Linux: lld --allow-multiple-definition instead (lane L1)
  add_custom_command(TARGET ra2-native PRE_LINK
    COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/tools/weaken_duplicates.py" --inputs "${RB_GEN}/link_order.txt"
            --report "${RB_GEN}/duplicates.json"
    VERBATIM)
endif()
add_custom_command(TARGET ra2-native PRE_LINK
  COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/yr/tools/defer_initializers.py" --inputs "${RB_GEN}/link_order.txt"
          --section __rb_init_func --only /rb_units_objs.dir/
  VERBATIM)

# Checks (lane P3): the scripted runs through the real menus, each in a fresh write folder under the
# build (tests/ra2_routes.py). Skipped (77) without the installed game or the pinned target game.exe:
#   ctest --test-dir build/mac [-L ra2-quick]      (ra2-native-soak alone takes about 8 minutes)
set(RB_DATA_DIR "$ENV{RA2_DATA_DIR}" CACHE PATH "The user's installed game (read only, at run time; the played checks skip without it)")
set(RB_GAME_EXE "" CACHE FILEPATH "The game.exe whose stored data the game loads (default: the one in RB_DATA_DIR; a supported build, port/include/ra2port/game_builds.hpp)")
if(NOT RB_GAME_EXE AND RB_DATA_DIR)
  set(RB_GAME_EXE "${RB_DATA_DIR}/game.exe")
endif()
if(RA2_LINUX AND RB_DATA_DIR)
  # Lane L9: the played checks' clicks are game pixels at 1024x768, the resolution in the RA2.INI of the install they
  # were written against; the Steam copy's says 640x480, and on it every route stopped at the main menu (its first click
  # off the screen). The checks read a folder beside the build instead (ra2/tools/ra2_test_data.py: links to the install,
  # RA2.INI and RA2MD.INI at RB_TEST_SCREEN); a normal variable over the cache entry, so every check below takes it and
  # RB_GAME_EXE stays the install's. The install itself is never written.
  set(RB_TEST_SCREEN "1024x768" CACHE STRING "Linux: the [Video] resolution of the played checks' RA2.INI (their clicks assume 1024x768)")
  execute_process(COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tools/ra2_test_data.py" --data-dir "${RB_DATA_DIR}"
                          --out "${CMAKE_BINARY_DIR}/test-data" --screen "${RB_TEST_SCREEN}" RESULT_VARIABLE rb_test_data_result)
  if(NOT rb_test_data_result EQUAL 0)
    message(FATAL_ERROR "ra2_test_data.py could not make ${CMAKE_BINARY_DIR}/test-data from ${RB_DATA_DIR}")
  endif()
  set(RB_DATA_DIR "${CMAKE_BINARY_DIR}/test-data")
endif()
enable_testing()
# Lane P4: every type in data/original_save_types.txt has an i686 and an arm64 layout in the rebuild units
# and their members pair completely (main's native-original-layouts over the rebuild).
# The dump must use the same target and compiler as the build's own layout pass (${rb_layouts_target}):
# without it the tool falls back to its arm64 defaults, clang refuses -arch for ELF, and every one of
# the save-format types comes back "no record layout" on x86_64. Empty on the Mac, whose defaults are
# the Mac's.
add_test(NAME ra2-native-original-layouts COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tools/ra2_original_layouts.py" --gen "${RB_GEN}"
         --out "${CMAKE_CURRENT_BINARY_DIR}/rb_original_layouts_check.cpp" --check ${rb_layouts_target})
set_tests_properties(ra2-native-original-layouts PROPERTIES LABELS ra2-quick TIMEOUT 600)
foreach(rb_route skirmish randmap soak exit audio save resave reload original combat combatsave production tankdamage)
  set(rb_test ra2-native-${rb_route})
  if(rb_route STREQUAL "exit")
    set(rb_test ra2-native-exit-route)
  endif()
  add_test(NAME ${rb_test} COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_routes.py" --route ${rb_route}
           --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
           --work "${CMAKE_CURRENT_BINARY_DIR}/tests/${rb_route}")
  set_tests_properties(${rb_test} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600)
  if(NOT rb_route STREQUAL "soak")
    set_tests_properties(${rb_test} PROPERTIES LABELS ra2-quick)
  endif()
endforeach()
# Lane P99 (user report 2026-12-03): Set Game Resolution in the shell's Options, the Mac's widescreen modes and Windows'
# fixed ones, small to large and back; each picture after the change against a fresh start at that mode (leftovers).
add_test(NAME ra2-native-resolution COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/tests/resolution_change.py"
         --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
         --work "${CMAKE_CURRENT_BINARY_DIR}/tests/resolution")
set_tests_properties(ra2-native-resolution PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600 LABELS ra2-quick)
# Lane P103 (GitHub issue #5): the shell's Options page with Trackpad and wheel zoom on (render scale 2) against the same
# page with it off: 16:9, a 4:3 mode in a wide window, the Mac's widescreen, Menu fill's Scale to fit.
add_test(NAME ra2-native-menu-zoom COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/tests/menu_zoom.py"
         --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
         --work "${CMAKE_CURRENT_BINARY_DIR}/tests/menu-zoom")
set_tests_properties(ra2-native-menu-zoom PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600 LABELS ra2-quick)
# Lane P100 (user report 2026-12-03): the in-game menu at 1366x768 and 1920x1080 (its dialogs in a 1024x768 box, centred)
# and the loading screen with Menu fill's Scale to fit (scaled as the menus are); 1024x768 keeps the original's layout.
add_test(NAME ra2-native-pause-screen COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/tests/pause_screen.py" --game ra2
         --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
         --work "${CMAKE_CURRENT_BINARY_DIR}/tests/pause-screen")
set_tests_properties(ra2-native-pause-screen PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600 LABELS ra2-quick)
# ctest ra2-native-native-bar-taps (the user's Mi 9): each of Native touch's bar cells routes its taps to its own
# button of the game's bar (tests/native_bar_taps.py, host.cpp native_bar_check).
add_test(NAME ra2-native-native-bar-taps COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/tests/native_bar_taps.py" --game ra2
         --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
         --work "${CMAKE_CURRENT_BINARY_DIR}/tests/native-bar-taps")
set_tests_properties(ra2-native-native-bar-taps PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 500 LABELS ra2-quick)
# The Enhancements page's three presets (Original, Balanced, Enhanced) and a phone or tablet's first start on Balanced.
add_test(NAME ra2-native-enhancement-presets COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/tests/enhancement_presets.py" --game ra2
         --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
         --work "${CMAKE_CURRENT_BINARY_DIR}/tests/enhancement-presets")
set_tests_properties(ra2-native-enhancement-presets PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600 LABELS ra2-quick)
# Lane P6: the campaign route over the user's two later Allied saves (ALL02S, ALL03U), each played on to its scripted
# triggers (label ra2-campaign, about 2 to 3 minutes each).
foreach(rb_save ALL02S.sav ALL03U.sav)
  add_test(NAME ra2-native-campaign-${rb_save} COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_routes.py" --route campaign --save ${rb_save}
           --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
           --work "${CMAKE_CURRENT_BINARY_DIR}/tests/campaign-${rb_save}")
  set_tests_properties(ra2-native-campaign-${rb_save} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600 LABELS ra2-campaign)
endforeach()
# Lane P16 (the user's Duo report 2026-11-24, Allied 1 lost "in the middle" with Tanya alive): the user's ALL01T.sav with Tanya
# walked north. allied1: she sinks the four Dreadnoughts (Objective 1 Complete) and the mission is not lost; allied1idle: left
# idle, the Dreadnoughts escape two minutes after the Statue movie and the map's own failure chain loses it, as in the
# src-based port (label ra2-campaign, about 2.5 minutes each).
foreach(rb_route allied1 allied1idle)
  add_test(NAME ra2-native-${rb_route} COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_routes.py" --route ${rb_route}
           --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
           --work "${CMAKE_CURRENT_BINARY_DIR}/tests/${rb_route}")
  set_tests_properties(ra2-native-${rb_route} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600 LABELS ra2-campaign)
endforeach()
# Lane P21: campaign missions won by a recorded play (the step server, ra2/glue/stepserver_native.inc; ra2/tools/ra2_step.py),
# replayed from ra2/tests/campaign/<name>.replay (inputs and ticks only); pass: the mission's own triggers win it at the
# recorded tick and its score screen shows (ra2/tests/ra2_campaign.py; label ra2-campaign-won, about a minute each).
# Entries: <name>|<side>|<mission>.
set(rb_won_all "all01|allied|1" "all02|allied|2" "all03|allied|3" "all04|allied|4" "all05|allied|5" "sov01|soviet|1" "sov03|soviet|3" "sov04|soviet|4" "all08|allied|8" "sov06|soviet|6" "all10|allied|10" "sov09|soviet|9" "sov11|soviet|11" "sov12|soviet|12" "sov02|soviet|2" "sov05|soviet|5" "sov07|soviet|7" "all07|allied|7" "sov10|soviet|10" "sov08|soviet|8" "all09|allied|9" "all06|allied|6" "all12|allied|12" "all11|allied|11")
foreach(rb_won IN LISTS rb_won_all)
  string(REPLACE "|" ";" rb_won_parts "${rb_won}")
  list(GET rb_won_parts 0 rb_won_name)
  list(GET rb_won_parts 1 rb_won_side)
  list(GET rb_won_parts 2 rb_won_mission)
  add_test(NAME ra2-native-campaign-won-${rb_won_name} COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_campaign.py"
           --replay "${RB_DIR}/tests/campaign/${rb_won_name}.replay" --side ${rb_won_side} --mission ${rb_won_mission}
           --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
           --work "${CMAKE_CURRENT_BINARY_DIR}/tests/campaign-won-${rb_won_name}")
  set_tests_properties(ra2-native-campaign-won-${rb_won_name} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 1200
                       LABELS ra2-campaign-won)
endforeach()
# Lane P35: with RA2_NATIVE_ASAN=ON (an AddressSanitizer build, CMakeLists.txt), two of those replays under ASan: the
# win at the recorded tick as above, and no AddressSanitizer report (ra2_campaign.py --asan). Label ra2-asan, not in the
# quick or campaign-won runs; about two minutes each.
if(RA2_NATIVE_ASAN AND NOT WIN32)
  foreach(rb_won "all01|allied|1" "sov06|soviet|6")
    string(REPLACE "|" ";" rb_won_parts "${rb_won}")
    list(GET rb_won_parts 0 rb_won_name)
    list(GET rb_won_parts 1 rb_won_side)
    list(GET rb_won_parts 2 rb_won_mission)
    add_test(NAME ra2-native-asan-${rb_won_name} COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_campaign.py"
             --replay "${RB_DIR}/tests/campaign/${rb_won_name}.replay" --side ${rb_won_side} --mission ${rb_won_mission}
             --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}" --asan --seconds 1500
             --work "${CMAKE_CURRENT_BINARY_DIR}/tests/asan-${rb_won_name}")
    set_tests_properties(ra2-native-asan-${rb_won_name} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 1800
                         LABELS ra2-asan)
  endforeach()
endif()
# Lane P54: with RA2_NATIVE_UBSAN_FLOAT=ON (UBSan's float-cast-overflow check, CMakeLists.txt), every won replay above
# under it: the win at the recorded tick, and no out-of-range floating-to-integer conversion reported
# (ra2_campaign.py --ubsan). Label ra2-ubsan, not in the quick or campaign-won runs; about a minute each.
if(RA2_NATIVE_UBSAN_FLOAT AND NOT WIN32)
  foreach(rb_won IN LISTS rb_won_all)
    string(REPLACE "|" ";" rb_won_parts "${rb_won}")
    list(GET rb_won_parts 0 rb_won_name)
    list(GET rb_won_parts 1 rb_won_side)
    list(GET rb_won_parts 2 rb_won_mission)
    add_test(NAME ra2-native-ubsan-${rb_won_name} COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_campaign.py"
             --replay "${RB_DIR}/tests/campaign/${rb_won_name}.replay" --side ${rb_won_side} --mission ${rb_won_mission}
             --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}" --ubsan
             --work "${CMAKE_CURRENT_BINARY_DIR}/tests/ubsan-${rb_won_name}")
    set_tests_properties(ra2-native-ubsan-${rb_won_name} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 1200
                         LABELS ra2-ubsan)
  endforeach()
endif()
# Lane P30: walls bought and placed by clicks (Soviet 7, ra2/tests/regress/walls-sov07.replay as the live step server's
# preload); pass: the two walls and the line filled between them hold the NAWALL overlay (ra2/tests/ra2_walls.py).
if(NOT WIN32)
  add_test(NAME ra2-native-walls COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_walls.py"
           --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
           --work "${CMAKE_CURRENT_BINARY_DIR}/tests/walls")
  set_tests_properties(ra2-native-walls PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600 LABELS ra2-campaign-won)
  # Lane P65 (as Yuri's Revenge's yr-native-planning-click, lane P56): the step server clicks map points only inside the
  # tactical view (Tactical::Coord_To_Pixel answers true up to 180 px below it and 360 beside it: the command bar's
  # Planning Mode button, the sidebar); planning mode holds a move and releases it when it ends; the unit answers orders
  # (Allied 1 by the step server; ra2/tests/ra2_planning_click.py).
  add_test(NAME ra2-native-planning-click COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_planning_click.py"
           --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
           --work "${CMAKE_CURRENT_BINARY_DIR}/tests/planning-click")
  set_tests_properties(ra2-native-planning-click PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 900 LABELS ra2-step)
  # Lane P102 (a player's report after 0.1.2): the campaign menu's sides light up and give their hint under the mouse
  # (the port's window layer now sends WM_NCHITTEST, port/src/user32.cpp; tests/campaign_hover.py).
  add_test(NAME ra2-native-campaign-hover COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/tests/campaign_hover.py"
           --game ra2 --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
           --work "${CMAKE_CURRENT_BINARY_DIR}/tests/campaign-hover")
  set_tests_properties(ra2-native-campaign-hover PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 300 LABELS ra2-quick)
  # Lane P33: the step server's frame clock (16 ms of the game's clock a loop frame, whatever the machine's speed):
  # Allied 1 twice, once slowed 5 ms a frame; the clock advances 600 over 600 ticks in both (ra2/tests/ra2_frame_clock.py).
  add_test(NAME ra2-native-frame-clock COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_frame_clock.py"
           --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
           --work "${CMAKE_CURRENT_BINARY_DIR}/tests/frame-clock")
  set_tests_properties(ra2-native-frame-clock PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 900 LABELS ra2-step)
  # Lane P48 (codex1's Windows recheck: the map black after maximise/restore and minimise/restore, and in a save made
  # then): Allied 1 through the step server, the window's size changed through SDL with the game's cursor left on an
  # edge as the pointer leaves; the view stays and the map area stays lit, and the save made after loads with its map
  # (tests/window_resize.py).
  add_test(NAME ra2-native-window-resize COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/tests/window_resize.py"
           --game ra2 --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
           --work "${CMAKE_CURRENT_BINARY_DIR}/tests/window-resize")
  set_tests_properties(ra2-native-window-resize PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600 LABELS ra2-step)
endif()
# Lane P5: the resave route over the user's other four saves in the install folder (ra2-native-resave is ALL01T);
# label ra2-resaves, not ra2-quick (about 2.5 minutes each).
foreach(rb_save ALL02S.sav ALL03U.sav SAVE397A.SAV SAVE4FBD.SAV)
  add_test(NAME ra2-native-resave-${rb_save} COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_routes.py" --route resave --save ${rb_save}
           --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
           --work "${CMAKE_CURRENT_BINARY_DIR}/tests/resave-${rb_save}")
  set_tests_properties(ra2-native-resave-${rb_save} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600 LABELS ra2-resaves)
endforeach()
# Lane P7: the forced end (RA2_NATIVE_FORCE_END, glue/mainloop_native.inc): a skirmish won or lost at loop frame 300, its
# score screen and Continue back to the main menu (ra2-quick); main's campaign chain over the rebuild, each side's twelve
# missions won in turn through their score screens to the ending and the main menu (label ra2-chain, about 7 minutes each).
foreach(rb_route forcewin forcelose)
  add_test(NAME ra2-native-${rb_route} COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_routes.py" --route ${rb_route}
           --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
           --work "${CMAKE_CURRENT_BINARY_DIR}/tests/${rb_route}")
  set_tests_properties(ra2-native-${rb_route} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600 LABELS ra2-quick)
endforeach()
foreach(rb_side allied soviet)
  add_test(NAME ra2-native-chain-${rb_side} COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_routes.py" --route chain --side ${rb_side}
           --binary $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
           --work "${CMAKE_CURRENT_BINARY_DIR}/tests/chain-${rb_side}")
  set_tests_properties(ra2-native-chain-${rb_side} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 1500 LABELS ra2-chain)
endforeach()
# Lane P8: main's own feature tests (native/tests, read only) run unchanged against this port, label ra2-main. Their skirmish
# starts through tools/ra2_skirmish_wrap.py, which stands in for the binary: it keeps their arguments and puts the menus'
# Single Player, Skirmish, Start Game clicks in front of their input script (main's --skirmish harness is not carried;
# glue/harness_input_native.inc answers their @ points and harness-state lines). The cases: Options (Main_Options_Dialog_Proc),
# Map zoom and Zoom gestures (steps, the in-play dialogs at the window's size with and without the render scale, the score
# screen and Abort at render scale 2, a pinch), the command bar's thumbs and the locked intro (N31), Queue five and the
# Modern/Classic controls, touch input (two fingers, A-Move, Modern, the team-button hold, the second-tank taps, Allied 2's
# taps across houses), HD vehicles 2x and 3x and the air base (lane P9: the wrapper's Patriot below the yard), Mac widescreen.
# Not added: enhancements_newgame.py (the page takes the dropdown's row under the click: this port's rows are the original's,
# LineHeight + 6 from Combo_Proc's OD_SUBCLASSED, main's port keeps user32's 16, so main's click picks 1.25x, not 1.5x).
set(rb_main_dir "${RB_ROOT}/tests")
set(rb_wrap "${RB_DIR}/tools/ra2_skirmish_wrap.py")
set(rb_main_cases
  "shell-options|shell_paths.py|--case,options,--work,@W@"
  "zoom-steps|zoom_input.py|--case,steps,--log,@W@.log"
  "zoom-menu|zoom_input.py|--case,menu,--log,@W@.log"
  "zoom-menu-ui|zoom_input.py|--case,menu-ui,--log,@W@.log"
  "zoom-score|zoom_input.py|--case,score,--log,@W@.log"
  "zoom-abort|zoom_input.py|--case,abort,--log,@W@.log"
  "zoom-pinch|zoom_input.py|--case,pinch,--log,@W@.log"
  "command-bar-thumb|command_bar_input.py|--case,thumb,--work,@W@"
  "locked-input|command_bar_input.py|--case,lock,--work,@W@"
  "controls-queue-five|controls_input.py|--case,queue-five,--log,@W@.log"
  "controls-queue-five-off|controls_input.py|--case,queue-five-off,--log,@W@.log"
  "controls-modern|controls_input.py|--case,modern,--log,@W@.log"
  "controls-classic|controls_input.py|--case,classic,--log,@W@.log"
  "touch-two-finger|touch_input.py|--case,two-finger,--log,@W@.log"
  "touch-attack-move|touch_input.py|--case,attack-move,--log,@W@.log"
  "touch-attack-move-oneshot|touch_input.py|--case,attack-move-oneshot,--log,@W@.log"
  "touch-modern|touch_input.py|--case,modern,--log,@W@.log"
  "touch-team-hold|touch_input.py|--case,team-hold,--log,@W@.log"
  "touch-bar-snap|touch_input.py|--case,bar-snap,--log,@W@.log"
  "touch-bar-snap-zoom|touch_input.py|--case,bar-snap-zoom,--log,@W@.log"
  "touch-second-classic|touch_input.py|--case,second-classic,--log,@W@.log"
  "touch-second-modern|touch_input.py|--case,second-modern,--log,@W@.log"
  "touch-cross-classic|touch_input.py|--case,cross-classic,--log,@W@.log"
  "touch-cross-modern|touch_input.py|--case,cross-modern,--log,@W@.log"
  "touch-cross-mouse|touch_input.py|--case,cross-mouse,--log,@W@.log"
  "touch-column|touch_input.py|--case,column,--log,@W@.log"
  "touch-auto|touch_input.py|--case,auto,--log,@W@.log"
  "touch-auto-off|touch_input.py|--case,auto-off,--log,@W@.log"
  "hd-vehicles|hd_vehicles.py|--log,@W@.log"
  "hd-vehicles-3x|hd_vehicles.py|--case,units,--scale,3,--budget-ms,0,--log,@W@.log"
  "hd-air-base|hd_vehicles.py|--case,air-base,--log,@W@.log"
  "widescreen|widescreen.py|--work,@W@"
  # Lane P14: the user's Movies-menu report (C11, S1209: a movie cut at the sidebar, the menu's buttons gone after a focus
  # change); on this port it found the empty Movies list (the movie tables were zero storage, ra2/tools/ra2_original_data.py).
  "menu-movie|menu_movie.py|--work,@W@")
foreach(rb_case IN LISTS rb_main_cases)
  string(REPLACE "|" ";" rb_parts "${rb_case}")
  list(GET rb_parts 0 rb_name)
  list(GET rb_parts 1 rb_script)
  list(GET rb_parts 2 rb_args)
  string(REPLACE "," ";" rb_args "${rb_args}")
  string(REPLACE "@W@" "${CMAKE_CURRENT_BINARY_DIR}/tests/main-${rb_name}" rb_args "${rb_args}")
  add_test(NAME ra2-main-${rb_name} COMMAND "${RB_PYTHON3}" -B "${rb_main_dir}/${rb_script}" ${rb_args}
           --binary "${rb_wrap}" --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}")
  set_tests_properties(ra2-main-${rb_name} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600 LABELS ra2-main
                       ENVIRONMENT "RB_BINARY=$<TARGET_FILE:ra2-native>")
endforeach()
# Lane P9: main's LAN pair (tests/lan_pair.py, C17w/C22): two instances of the port play a Network game over UDP through the real
# menus for 18,000 frames beside a one-player skirmish; equal per-frame CRCs, the Sound dialog twice, the edge-scroll rate.
add_test(NAME ra2-main-lan-pair COMMAND "${RB_PYTHON3}" -B "${rb_main_dir}/lan_pair.py" --binary "${rb_wrap}" --data-dir "${RB_DATA_DIR}"
         --game-exe "${RB_GAME_EXE}" --work "${CMAKE_CURRENT_BINARY_DIR}/tests/main-lan-pair")
set_tests_properties(ra2-main-lan-pair PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 3600 LABELS ra2-main
                     ENVIRONMENT "RB_BINARY=$<TARGET_FILE:ra2-native>")
# Lane P14: the differential gate against the src-based port (label ra2-gate, ra2/tests/ra2_gate.py): every campaign mission
# of each side for 6,000 frames (digests every 50 frames and every trigger line), the six skirmish set-ups, the order
# scripts (ra2/tests/gate) and the save crossings. Long (about 40 minutes for the missions); added with RB_IDENTITY_SRC.
# Left out on purpose: Allied 7, 8, 11, 12 and Soviet 2, 9, where the src port's non-exact Evaluate_Object draft (and in
# Soviet 2 its path search) part from the original and this port follows it (docs/differences.md). '%' stands for ';'
# in --orders (a CMake list separator). Clicks timed by loop frame (--input) are not repeatable in a skirmish in either
# port (a port's second run can differ from its first), so the skirmish order row uses harness orders only. The
# src-made skirmish save is not a row: reloaded, the src port declares the player defeated at frame 9,664 and this
# port does not (open; docs/differences.md, Saves).
if(RB_IDENTITY_SRC)
  set(rb_gate_rows
    "missions-allied|missions,--side,allied,--missions,1-6@9@10,--frames,6000"
    "missions-soviet|missions,--side,soviet,--missions,1@3-8@10-12,--frames,6000"
    "skirmish-m3|skirmish,--map,3,--sides,British@5:8:1@4:5:2,--frames,6000"
    "skirmish-m7|skirmish,--map,7,--sides,French@6:6:1@6:7:2@5:8:3,--frames,6000"
    "skirmish-m10|skirmish,--map,10,--sides,Arabs@6:0:1@6:1:2,--frames,6000"
    "skirmish-m20|skirmish,--map,20,--sides,Germans@6:8:1,--frames,6000"
    "orders-allied1|missions,--side,allied,--missions,1,--frames,4000,--input,${RB_DIR}/tests/gate/allied1_orders.input,--orders,+1800/600 hunt"
    "orders-skirmish|skirmish,--map,3,--sides,British@6:8:1,--frames,5000,--orders,+30 deploy *% +600 train E1% +700 train E1% +1800/600 hunt% +3000 super 0 home 8 8% +3600 super 0 home -6 4"
    "load-user-saves|load,--save,ALL01T.sav@ALL02S.sav@ALL03U.sav@SAVE397A.SAV@SAVE4FBD.SAV,--frames,3000,--seconds,200"
    "cross-ra2-skirmish|cross,--maker,rb,--route,skirmish,--save-at,900,--frames,3000,--seconds,150")
  foreach(rb_row IN LISTS rb_gate_rows)
    string(REPLACE "|" ";" rb_parts "${rb_row}")
    list(GET rb_parts 0 rb_name)
    list(GET rb_parts 1 rb_args)
    string(REPLACE "," ";" rb_args "${rb_args}")
    string(REPLACE "@" "," rb_args "${rb_args}")
    add_test(NAME ra2-gate-${rb_name} COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_gate.py" ${rb_args}
             --src "${RB_IDENTITY_SRC}" --rb $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}"
             --game-exe "${RB_GAME_EXE}" --work "${CMAKE_CURRENT_BINARY_DIR}/tests/gate-${rb_name}")
    set_tests_properties(ra2-gate-${rb_name} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 3600 LABELS ra2-gate)
  endforeach()
endif()

# Frame identity against redalert2-decomp's src-based port (label ra2-identity): added only when RB_IDENTITY_SRC names
# a built src-based ra2-native (from that repository; not part of this one).
set(RB_IDENTITY_SRC "" CACHE FILEPATH "A src-based ra2-native from redalert2-decomp for the frame identity checks; empty: not added")
if(RB_IDENTITY_SRC)
# Lane P9: frame identity with the src-based port (label ra2-identity; tests/ra2_identity.py): Allied 1 and Soviet 1 from New
# Campaign, the same seed and orders in both binaries, main's soak digest (every techno's type, house, coordinate, strength and
# mission, every house's money and the random generator) compared every 50 frames through frame 5,000. Both were the same at
# every digest at lane P9's head. The skirmish route is not a row: its start through the menus is not repeatable from run to run
# yet, and the AI's defence placement (parked drafts here, exact in main) differs at frame 3,960.
foreach(rb_side allied soviet)
  add_test(NAME ra2-identity-${rb_side} COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_identity.py"
           --src "${RB_IDENTITY_SRC}" --rb $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}"
           --game-exe "${RB_GAME_EXE}" --work "${CMAKE_CURRENT_BINARY_DIR}/tests/identity-${rb_side}" --side ${rb_side}
           "--orders=+30 deploy *; +600/600 hunt" --frames 5000 --seconds 900)
  set_tests_properties(ra2-identity-${rb_side} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 2400 LABELS ra2-identity)
endforeach()
# Lane P10: the skirmish route (Single Player, Skirmish, Start Game) with the sides and colours fixed in each run's RA2.INI
# (ra2_identity.py: the human Americans, the computer Russians); without them Start Game drew the Random sides from a generator
# still seeded by GetTickCount, so the start was not repeatable. Identical through frame 5,000 at lane P10's head (one full run).
add_test(NAME ra2-identity-skirmish COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_identity.py"
         --src "${RB_IDENTITY_SRC}" --rb $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}"
         --game-exe "${RB_GAME_EXE}" --work "${CMAKE_CURRENT_BINARY_DIR}/tests/identity-skirmish" --route skirmish
         --frames 5000 --seconds 900)
set_tests_properties(ra2-identity-skirmish PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 2400 LABELS ra2-identity)
# Lane P11: the other side pairs P10 started (the human's house, the computer's house index: Arabs against Arabs, Russians
# against Americans, Africans against Confederation), each identical through frame 5,000 at lane P11's head.
foreach(rb_pair Arabs,6 Russians,0 Africans,7)
  string(REGEX REPLACE ",.*" "" rb_pair_name "${rb_pair}")
  add_test(NAME ra2-identity-skirmish-${rb_pair_name} COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_identity.py"
           --src "${RB_IDENTITY_SRC}" --rb $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}"
           --game-exe "${RB_GAME_EXE}" --work "${CMAKE_CURRENT_BINARY_DIR}/tests/identity-skirmish-${rb_pair_name}"
           --route skirmish --sides ${rb_pair} --frames 5000 --seconds 900)
  set_tests_properties(ra2-identity-skirmish-${rb_pair_name} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 2400
                       LABELS ra2-identity)
endforeach()
# Lane P12: the shell screens of the two ports picture by picture (label ra2-shell-frames; tests/ra2_shell_frames.py): the
# main menu, Options, Enhancements, Keyboard, Network, Single Player, Load and the skirmish setup, at the Mac's default
# window and at iPhone 17 Pro landscape points with the touch controls; the allowed differences are listed in the test.
foreach(rb_size mac iphone)
  add_test(NAME ra2-shell-frames-${rb_size} COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_shell_frames.py"
           --src "${RB_IDENTITY_SRC}" --rb $<TARGET_FILE:ra2-native> --data-dir "${RB_DATA_DIR}"
           --game-exe "${RB_GAME_EXE}" --work "${CMAKE_CURRENT_BINARY_DIR}/tests/shell-frames-${rb_size}" --size ${rb_size})
  set_tests_properties(ra2-shell-frames-${rb_size} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600
                       LABELS ra2-shell-frames)
endforeach()
endif()
# Lane P7: the iOS Simulator checks (label ra2-ios, opt in: RB_IOS_UDID names a Simulator device). The routes of
# tests/ra2_routes.py run in RA2.app (ra2/tools/ra2_ios.sh build simulator) through tools/ra2_ios_sim.sh, which
# stands in for the Mac binary; a fixture boots the device if needed and installs the app first, and shuts the device
# down again after if it booted it. Skipped (77) without the app or the device.
set(RB_IOS_UDID "" CACHE STRING "A Simulator device (udid) for the ra2-ios checks; empty: they are not added")
get_filename_component(RB_IOS_APP "${RB_ROOT}/build/ios-simulator/RA2.app" ABSOLUTE)
set(RB_IOS_APP "${RB_IOS_APP}" CACHE PATH "The Simulator RA2.app the ra2-ios checks install")
if(NOT RB_IOS AND RB_IOS_UDID)
  add_test(NAME ra2-ios-sim-setup COMMAND "${RB_DIR}/tools/ra2_ios_sim.sh" --setup "${RB_IOS_UDID}" "${RB_IOS_APP}")
  set_tests_properties(ra2-ios-sim-setup PROPERTIES FIXTURES_SETUP rb_ios_sim SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 300 LABELS ra2-ios)
  add_test(NAME ra2-ios-sim-cleanup COMMAND "${RB_DIR}/tools/ra2_ios_sim.sh" --cleanup "${RB_IOS_UDID}")
  set_tests_properties(ra2-ios-sim-cleanup PROPERTIES FIXTURES_CLEANUP rb_ios_sim RUN_SERIAL TRUE TIMEOUT 120 LABELS ra2-ios)
  foreach(rb_ios_case skirmish production forcewin campaign:ALL02S.sav)
    string(REPLACE ":" ";" rb_ios_parts "${rb_ios_case}")
    list(GET rb_ios_parts 0 rb_route)
    set(rb_ios_args --route ${rb_route})
    set(rb_ios_name ra2-ios-sim-${rb_route})
    list(LENGTH rb_ios_parts rb_ios_n)
    if(rb_ios_n GREATER 1)
      list(GET rb_ios_parts 1 rb_save)
      list(APPEND rb_ios_args --save ${rb_save})
      set(rb_ios_name ra2-ios-sim-${rb_route}-${rb_save})
    endif()
    add_test(NAME ${rb_ios_name} COMMAND "${RB_PYTHON3}" -B "${RB_DIR}/tests/ra2_routes.py" ${rb_ios_args}
             --binary "${RB_DIR}/tools/ra2_ios_sim.sh" --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
             --work "${CMAKE_CURRENT_BINARY_DIR}/tests/ios-${rb_route}")
    set_tests_properties(${rb_ios_name} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600 LABELS ra2-ios
                         FIXTURES_REQUIRED rb_ios_sim ENVIRONMENT "RB_IOS_UDID=${RB_IOS_UDID}")
  endforeach()
  # Lane P8: touch input in the Simulator app: main's touch tests (tests/touch_input.py) and the pinch zoom
  # (zoom_input.py pinch), through tools/ra2_skirmish_wrap.py with RA2.app as its binary (RB_BINARY=tools/ra2_ios_sim.sh): the
  # scripted fingers go through the host's SDL touch path inside the iOS app.
  foreach(rb_touch_case IN ITEMS "touch-two-finger|touch_input.py|--case,two-finger" "touch-attack-move|touch_input.py|--case,attack-move"
                                 "touch-team-hold|touch_input.py|--case,team-hold" "touch-cross-classic|touch_input.py|--case,cross-classic"
                                 "zoom-pinch|zoom_input.py|--case,pinch")
    string(REPLACE "|" ";" rb_parts "${rb_touch_case}")
    list(GET rb_parts 0 rb_name)
    list(GET rb_parts 1 rb_script)
    list(GET rb_parts 2 rb_args)
    string(REPLACE "," ";" rb_args "${rb_args}")
    add_test(NAME ra2-ios-sim-${rb_name} COMMAND "${RB_PYTHON3}" -B "${RB_ROOT}/tests/${rb_script}" ${rb_args}
             --binary "${RB_DIR}/tools/ra2_skirmish_wrap.py" --data-dir "${RB_DATA_DIR}" --game-exe "${RB_GAME_EXE}"
             --log "${CMAKE_CURRENT_BINARY_DIR}/tests/ios-${rb_name}.log")
    set_tests_properties(ra2-ios-sim-${rb_name} PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE TIMEOUT 600 LABELS ra2-ios
                         FIXTURES_REQUIRED ra2_ios_sim
                         ENVIRONMENT "RB_IOS_UDID=${RB_IOS_UDID};RB_BINARY=${RB_DIR}/tools/ra2_ios_sim.sh")
  endforeach()
endif()
