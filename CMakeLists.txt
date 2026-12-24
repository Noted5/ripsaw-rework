cmake_minimum_required(VERSION 3.20)
project(ripsaw C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_OSX_ARCHITECTURES arm64)
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUSB REQUIRED IMPORTED_TARGET libusb-1.0)

set(RS_WARN -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wstrict-prototypes -Werror)
# Platform differences live in src/core/platform.c (decision 023).
set(RS_SYS_LIBS Threads::Threads m)
if(APPLE)
  set(RS_SYS_LIBS "-framework IOKit" "-framework CoreFoundation")
elseif(WIN32)
  if(NOT MINGW)
    message(FATAL_ERROR "Windows builds use MinGW-w64 (cmake/mingw-w64.cmake), not MSVC: see docs/decisions/023")
  endif()
  # Windows 10 API level, C99 printf formats (%zu, %llu), and no MinGW runtime DLLs to ship
  add_compile_definitions(_WIN32_WINNT=0x0A00 __USE_MINGW_ANSI_STDIO=1 _POSIX_C_SOURCE=200809L _FILE_OFFSET_BITS=64)
  add_link_options(-static)
  list(APPEND RS_SYS_LIBS psapi)
else()
  add_compile_definitions(_DEFAULT_SOURCE _XOPEN_SOURCE=700)
endif()
# Debug builds: ASan + UBSan. -DRS_TSAN=ON: ThreadSanitizer instead (for the I/O and worker threads).
if(WIN32)
  set(RS_NOSAN ON) # MinGW has no sanitizers: they run in the macOS and Linux builds
endif()
option(RS_TSAN "Build with ThreadSanitizer instead of ASan/UBSan" OFF)
if(RS_NOSAN)
  set(RS_SAN)
  set(RS_SAN_LINK)
elseif(RS_TSAN)
  set(RS_SAN -fsanitize=thread -fno-omit-frame-pointer -g)
  set(RS_SAN_LINK -fsanitize=thread)
else()
  set(RS_SAN $<$<CONFIG:Debug>:-fsanitize=address,undefined -fno-omit-frame-pointer -g>)
  set(RS_SAN_LINK $<$<CONFIG:Debug>:-fsanitize=address,undefined>)
endif()

# Core: no UI dependencies. Transport-independent logic plus the replay transport.
add_library(ripsaw_core STATIC
  src/core/platform.c
  src/core/allowlist.c
  src/core/cmd.c
  src/core/transcript.c
  src/core/transport_replay.c
  src/core/ripsaw.c
  src/core/batch.c
  src/core/batch_p.c
  src/core/batch_g.c
  src/core/led.c
  src/core/screens.c
  src/core/batch_t.c
  src/core/tx.c
  src/core/bringup.c
  src/core/latency.c
  src/core/mode.c
  src/core/protect.c
  src/core/parser.c
  src/core/capture.c
  src/core/aclock.c
  src/core/edid.c)
target_include_directories(ripsaw_core PUBLIC src/core)
target_link_libraries(ripsaw_core PUBLIC ${RS_SYS_LIBS})
target_compile_options(ripsaw_core PRIVATE ${RS_WARN} ${RS_SAN})

# Real USB transport (libusb), kept separate so tests never need hardware.
add_library(ripsaw_usb STATIC src/core/transport_libusb.c src/core/session.c)
# -DRS_STATIC_LIBUSB=ON: libusb linked in statically, so the tools run on a Mac without Homebrew
# (scripts/make-installer.sh). The static library sets the minimum macOS (26.0, as for the plugin).
option(RS_STATIC_LIBUSB "Link libusb statically (portable tools for the installer)" OFF)
if(RS_STATIC_LIBUSB)
  pkg_get_variable(RS_LIBUSB_PREFIX libusb-1.0 prefix)
  target_include_directories(ripsaw_usb PUBLIC ${LIBUSB_INCLUDE_DIRS})
  target_link_libraries(ripsaw_usb PUBLIC ripsaw_core "${RS_LIBUSB_PREFIX}/lib/libusb-1.0.a"
    "-framework IOKit" "-framework CoreFoundation" "-framework Security")
else()
  target_link_libraries(ripsaw_usb PUBLIC ripsaw_core PkgConfig::LIBUSB)
endif()
target_compile_options(ripsaw_usb PRIVATE ${RS_WARN} ${RS_SAN})

add_executable(ripsawctl src/tools/ripsawctl.c)
target_link_libraries(ripsawctl PRIVATE ripsaw_usb)
target_compile_options(ripsawctl PRIVATE ${RS_WARN} ${RS_SAN})
target_link_options(ripsawctl PRIVATE ${RS_SAN_LINK})

# Per-user background helper: LED off when the card is plugged in while unused (scripts/install-led-agent.sh).
add_executable(ripsaw-led-agent src/tools/ripsaw-led-agent.c)
target_link_libraries(ripsaw-led-agent PRIVATE ripsaw_usb)
target_compile_options(ripsaw-led-agent PRIVATE ${RS_WARN} ${RS_SAN})
target_link_options(ripsaw-led-agent PRIVATE ${RS_SAN_LINK})
if(WIN32)
  set_target_properties(ripsaw-led-agent PROPERTIES WIN32_EXECUTABLE ON) # runs in the background: no console window
  target_link_libraries(ripsaw-led-agent PRIVATE cfgmgr32)
  # gives the card Windows' own WinUSB driver (decision 025)
  add_executable(ripsaw-driver WIN32 src/tools/ripsaw-driver.c)
  target_compile_options(ripsaw-driver PRIVATE ${RS_WARN})
  target_link_libraries(ripsaw-driver PRIVATE setupapi)
endif()

enable_testing()
add_executable(test_core tests/test_core.c)
target_link_libraries(test_core PRIVATE ripsaw_core)
target_compile_options(test_core PRIVATE ${RS_WARN} ${RS_SAN})
target_link_options(test_core PRIVATE ${RS_SAN_LINK})
add_test(NAME core COMMAND test_core)

add_executable(test_parser tests/test_parser.c)
target_link_libraries(test_parser PRIVATE ripsaw_core)
target_compile_options(test_parser PRIVATE ${RS_WARN} ${RS_SAN})
target_link_options(test_parser PRIVATE ${RS_SAN_LINK})
add_test(NAME parser COMMAND test_parser)

add_executable(ripsaw-parse src/tools/ripsaw-parse.c)
target_link_libraries(ripsaw-parse PRIVATE ripsaw_core)
target_compile_options(ripsaw-parse PRIVATE ${RS_WARN} ${RS_SAN})
target_link_options(ripsaw-parse PRIVATE ${RS_SAN_LINK})

add_executable(test_aclock tests/test_aclock.c)
target_link_libraries(test_aclock PRIVATE ripsaw_core)
target_compile_options(test_aclock PRIVATE ${RS_WARN} ${RS_SAN})
target_link_options(test_aclock PRIVATE ${RS_SAN_LINK})
add_test(NAME aclock COMMAND test_aclock)

add_executable(test_edid tests/test_edid.c)
target_link_libraries(test_edid PRIVATE ripsaw_core)
target_compile_options(test_edid PRIVATE ${RS_WARN} ${RS_SAN})
target_link_options(test_edid PRIVATE ${RS_SAN_LINK})
add_test(NAME edid COMMAND test_edid)

add_executable(test_capture tests/test_capture.c)
target_link_libraries(test_capture PRIVATE ripsaw_core)
target_compile_options(test_capture PRIVATE ${RS_WARN} ${RS_SAN})
target_link_options(test_capture PRIVATE ${RS_SAN_LINK})
add_test(NAME capture COMMAND test_capture)

# Session against a simulated card (needs the local verified EDID image; skips without it).
add_executable(test_session tests/test_session.c)
target_link_libraries(test_session PRIVATE ripsaw_usb)
target_compile_definitions(test_session PRIVATE RS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_compile_options(test_session PRIVATE ${RS_WARN} ${RS_SAN})
target_link_options(test_session PRIVATE ${RS_SAN_LINK})
add_test(NAME session COMMAND test_session)

# Fuzz target (libFuzzer entry point + standalone mutation driver, ASan/UBSan).
add_executable(fuzz_stream tests/fuzz_stream.c)
target_compile_definitions(fuzz_stream PRIVATE RS_STANDALONE_FUZZ)
target_link_libraries(fuzz_stream PRIVATE ripsaw_core)
target_compile_options(fuzz_stream PRIVATE ${RS_WARN} ${RS_SAN})
target_link_options(fuzz_stream PRIVATE ${RS_SAN_LINK})
