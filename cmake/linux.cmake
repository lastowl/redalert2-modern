# SPDX-License-Identifier: GPL-3.0-or-later
# The native x86_64 Linux build (lane L1), included by CMakeLists.txt when the target is Linux: Red Alert 2, Yuri's
# Revenge (yr/yr.cmake) and the combined app (yr/combined.cmake). The games' units, the port and the SDL3 host are
# the macOS build's sources: Linux is LP64 like the Mac, so the units take the Mac's flags without -arch arm64
# (ra2_probe.py --target linux). ELF names carry no leading underscore, as Windows COFF, so the sources that name
# symbols in assembler labels are compiled from the Windows build's copies (tools/coff_asm_labels.py,
# yr/tools/yr_coff.py) and the link tools read them as on Windows; C++ names keep the Itanium (Mac) mangling.
# platform/linux/host_linux.cpp and port/src/os_linux.cpp are the host's and the port's operating-system services.
# SDL3 is the installed package (find_package), the C++ runtime the distribution's libc++ (CMakeLists.txt).
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
  # The units' VC6 dialect (-fms-extensions, -fwritable-strings, -fdelayed-template-parsing ...) is clang's.
  message(FATAL_ERROR "the Linux build needs clang and clang++ (got ${CMAKE_C_COMPILER_ID} / ${CMAKE_CXX_COMPILER_ID}): "
                      "configure a fresh build folder with -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++")
endif()

# llvm-mingw's Win32/DirectX headers, which the units read (rewritten into the build folder by yr/tools/yr_sdk.py,
# never copied into the repository): -DRA2_LLVM_MINGW=<folder>, else $RA2_LLVM_MINGW, else an extracted release under
# toolchains/ (ra2/tools/ra2_probe.py's own search). The configure-time tools read it from the environment, as on the
# Mac (build.sh sets it there).
set(RA2_LLVM_MINGW "$ENV{RA2_LLVM_MINGW}" CACHE PATH "Extracted llvm-mingw release folder (its Win32 headers are read at build time)")
if(RA2_LLVM_MINGW)
  set(ENV{RA2_LLVM_MINGW} "${RA2_LLVM_MINGW}")
endif()

# Native sources name symbols in the Mach-O spelling (a leading underscore) in their assembler labels: each is
# compiled from a copy with that underscore dropped (tools/coff_asm_labels.py, the Windows build's
# ra2_windows_coff_sources in cmake/windows.cmake), under the build folder's coff/. The generated units' copies are
# made by ra2/ra2.cmake (yr/tools/yr_coff.py).
# <out_var> gets the compiled list of the tracked sources given.
function(ra2_linux_elf_sources out_var)
  set(compiled "")
  foreach(source IN LISTS ARGN)
    if(NOT source MATCHES "\\.cpp$")
      list(APPEND compiled "${source}")
      continue()
    endif()
    file(RELATIVE_PATH relative "${CMAKE_CURRENT_SOURCE_DIR}" "${source}")
    set(copy "${CMAKE_CURRENT_BINARY_DIR}/coff/${relative}")
    add_custom_command(OUTPUT "${copy}"
      COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/coff_asm_labels.py" "${source}" "${copy}"
      DEPENDS "${source}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/coff_asm_labels.py"
      VERBATIM)
    list(APPEND compiled "${copy}")
  endforeach()
  set(${out_var} "${compiled}" PARENT_SCOPE)
endfunction()
# Yuri's Revenge's cmake (yr/yr.cmake, lane L8) asks for the Windows build's name.
function(ra2_windows_coff_sources out_var)
  ra2_linux_elf_sources(compiled ${ARGN})
  set(${out_var} "${compiled}" PARENT_SCOPE)
endfunction()

# The port's UTF-16 strings (storage.cpp) on libc++, which no longer has generic character traits: the Windows build's
# specialisation (platform/win/port_compat.h), force-included.
target_compile_options(ra2_port PRIVATE "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/port/include/ra2port/linux_char_traits.hpp")

# The library whose exports link_closure.py counts as system besides those the compiler's driver links (glibc,
# libc++, libgcc_s) and zlib, which it finds itself: SDL3 (SDL3::SDL3 is an alias of the installed libSDL3.so, or of
# the static library a source build, RA2_SDL_SOURCE, makes, as the iOS build links it).
set(RA2_LINUX_SYSTEM_LIBS "$<TARGET_FILE:SDL3::SDL3>")
# Android (lane A1): tools/link_closure.py reads bionic's and the NDK's libraries for the API level built, through the
# NDK's clang with the build's own target and sysroot.
set(RA2_LINUX_CLOSURE_ARGS "")
if(RA2_ANDROID)
  set(RA2_LINUX_CLOSURE_ARGS --android "--driver-arg=--target=${CMAKE_CXX_COMPILER_TARGET}" "--driver-arg=--sysroot=${CMAKE_SYSROOT}")
endif()
# zlib: the host's mod import (the Mac's -lz).
find_package(ZLIB REQUIRED)

# The game's link. lld (-fuse-ld=lld) reads the alias list as a response file (link_closure.py --target linux writes
# one --defsym=<alias>=<target> per line; ld64 takes -alias_list, COFF -alternatename), given as -Wl,@<file>: CMake's
# LINKER:@<file> is -Xlinker @<file>, which clang's driver expands as its own response file. The exact build's units may
# each carry a copy of one definition (VC6 COMDATs, repeated callees): weaken_duplicates.py marks them weak on macOS;
# here, as on Windows, lld keeps the first in link order (the original's unit order) with --allow-multiple-definition.
# The main thread's stack is the process's (ulimit -s, 8 MiB by default: the size the Mac and Windows builds set).
function(ra2_linux_game_link target alias_list)
  target_link_options(${target} PRIVATE -fuse-ld=lld "LINKER:--allow-multiple-definition" "-Wl,@${alias_list}")
  target_link_libraries(${target} PRIVATE ZLIB::ZLIB)
endfunction()
