# obs-ripsaw: OBS Studio source plugin (macOS arm64 .plugin bundle).
# Build:  cmake -S plugins/obs-ripsaw -B ~/Code/ripsaw-build/obs-plugin -DOBS_SRC=~/Code/ripsaw-build/obs-studio
#         cmake --build ~/Code/ripsaw-build/obs-plugin
# Headers: libobs from obs-studio tag 33.0.1 (sparse clone, decision 009); obs-frontend-api.h from the same
#          tag (frontend/api/, downloaded 2026-11-20 with the user's approval) in ${OBS_SRC}/frontend-api.
# Links:   the installed OBS.app's libobs.framework; libripsaw and libusb statically.
cmake_minimum_required(VERSION 3.20)
project(obs-ripsaw C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_OSX_ARCHITECTURES arm64)
set(CMAKE_OSX_DEPLOYMENT_TARGET 26.0) # matches the Homebrew libusb static library
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

set(OBS_SRC "$ENV{HOME}/Code/ripsaw-build/obs-studio" CACHE PATH "obs-studio source tree (libobs headers)")
set(OBS_APP "/Applications/OBS.app" CACHE PATH "installed OBS.app")
set(RS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")

# minimal generated config header for libobs
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/gen/obsconfig.h"
     "#pragma once\n#define OBS_INSTALL_PREFIX \"\"\n#define OBS_DATA_PATH \"\"\n#define OBS_RELEASE_CANDIDATE 0\n#define OBS_BETA 0\n")

set(RS_CORE_SRC
  ${RS_ROOT}/src/core/platform.c ${RS_ROOT}/src/core/allowlist.c ${RS_ROOT}/src/core/cmd.c ${RS_ROOT}/src/core/transcript.c
  ${RS_ROOT}/src/core/transport_replay.c ${RS_ROOT}/src/core/ripsaw.c ${RS_ROOT}/src/core/batch.c
  ${RS_ROOT}/src/core/batch_p.c ${RS_ROOT}/src/core/batch_g.c ${RS_ROOT}/src/core/led.c ${RS_ROOT}/src/core/screens.c ${RS_ROOT}/src/core/batch_t.c
  ${RS_ROOT}/src/core/tx.c ${RS_ROOT}/src/core/mode.c ${RS_ROOT}/src/core/protect.c ${RS_ROOT}/src/core/bringup.c ${RS_ROOT}/src/core/parser.c
  ${RS_ROOT}/src/core/capture.c ${RS_ROOT}/src/core/aclock.c ${RS_ROOT}/src/core/edid.c ${RS_ROOT}/src/core/transport_libusb.c ${RS_ROOT}/src/core/session.c)

find_package(PkgConfig REQUIRED)
pkg_get_variable(LIBUSB_PREFIX libusb-1.0 prefix)
pkg_check_modules(LIBUSB REQUIRED libusb-1.0)

add_library(obs-ripsaw MODULE src/plugin-main.c src/screen-render.c ${RS_CORE_SRC})
set_target_properties(obs-ripsaw PROPERTIES
  BUNDLE TRUE
  BUNDLE_EXTENSION plugin
  OUTPUT_NAME obs-ripsaw
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Info.plist.in"
  C_VISIBILITY_PRESET hidden)
target_include_directories(obs-ripsaw PRIVATE
  ${RS_ROOT}/src/core ${OBS_SRC}/libobs ${OBS_SRC}/frontend-api $ENV{HOME}/Code/ripsaw-build/simde "${CMAKE_CURRENT_BINARY_DIR}/gen" ${LIBUSB_INCLUDE_DIRS})
target_compile_options(obs-ripsaw PRIVATE -Wall -Wextra -Werror -Wno-unused-parameter)
target_link_libraries(obs-ripsaw PRIVATE
  "${LIBUSB_PREFIX}/lib/libusb-1.0.a"
  "-F${OBS_APP}/Contents/Frameworks" "-framework libobs"
  "${OBS_APP}/Contents/Frameworks/obs-frontend-api.dylib"
  "-framework IOKit" "-framework CoreFoundation" "-framework Security"
  "-framework CoreGraphics" "-framework CoreText")

# data (locale) into Contents/Resources
file(GLOB_RECURSE RS_LOCALE "${CMAKE_CURRENT_SOURCE_DIR}/data/locale/*.ini")
foreach(f ${RS_LOCALE})
  target_sources(obs-ripsaw PRIVATE ${f})
  set_source_files_properties(${f} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/locale)
endforeach()

# status screen renderer check: renders PNGs and times a frame (no OBS needed)
add_executable(render-screens tools/render-screens.c src/screen-render.c)
target_include_directories(render-screens PRIVATE ${RS_ROOT}/src/core src)
target_compile_options(render-screens PRIVATE -Wall -Wextra -Werror -Wno-unused-parameter)
target_link_libraries(render-screens PRIVATE "-framework CoreFoundation" "-framework CoreGraphics" "-framework CoreText" "-framework ImageIO")
