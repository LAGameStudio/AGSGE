cmake_minimum_required(VERSION 3.16)
project(agsge VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 99)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(GSG_BUILD_SIM      "Build gsgsim desktop simulator"                 ON)
option(GSG_BUILD_RUNNER   "Build gsgrun on-device runner (Linux only)"     ${UNIX})
option(GSG_BUILD_EXAMPLES "Build example carts"                            ON)
if(WIN32)
  set(_fetch_default ON)
else()
  set(_fetch_default OFF)
endif()
option(GSG_FETCH_SDL "Download and build SDL2 instead of using an installed copy" ${_fetch_default})

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# ---- SDL2 -----------------------------------------------------------------
if(GSG_BUILD_SIM OR GSG_BUILD_RUNNER)
  if(NOT GSG_FETCH_SDL)
    find_package(SDL2 CONFIG QUIET)
    if(NOT SDL2_FOUND)
      find_package(PkgConfig QUIET)
      if(PkgConfig_FOUND)
        pkg_check_modules(SDL2PC IMPORTED_TARGET sdl2)
        if(SDL2PC_FOUND)
          add_library(SDL2::SDL2 ALIAS PkgConfig::SDL2PC)
          set(SDL2_FOUND TRUE)
        endif()
      endif()
    endif()
    if(NOT SDL2_FOUND)
      message(STATUS "SDL2 not found; falling back to download (GSG_FETCH_SDL)")
      set(GSG_FETCH_SDL ON)
    endif()
  endif()
  if(GSG_FETCH_SDL)
    include(FetchContent)
    set(SDL_SHARED ON CACHE BOOL "" FORCE)
    set(SDL_STATIC OFF CACHE BOOL "" FORCE)
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(SDL2
      URL https://github.com/libsdl-org/SDL/releases/download/release-2.30.9/SDL2-2.30.9.tar.gz
      URL_HASH SHA256=24b574f71c87a763f50704bbb630cbe38298d544a1f890f099a4696b1d6beba4)
    FetchContent_MakeAvailable(SDL2)
  endif()
  if(NOT TARGET SDL2::SDL2 AND TARGET SDL2)
    add_library(SDL2::SDL2 ALIAS SDL2)
  endif()
endif()

# ---- SDK (header-only) and gsg_add_cart() ------------------------------
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/AGSGECart.cmake)

set(GSG_COMMON_SRC src/common/platform.cpp)

# ---- gsgsim ---------------------------------------------------------------
if(GSG_BUILD_SIM)
  add_executable(gsgsim
    src/sim/main.cpp src/sim/cart_machine.cpp src/sim/retro_machine.cpp
    src/sim/draw.cpp src/sim/skin.cpp src/sim/leds.cpp src/sim/menu.cpp src/sim/desktop.cpp src/sim/go_export.cpp
    src/sim/throttle.cpp
    ${GSG_COMMON_SRC})
  target_include_directories(gsgsim PRIVATE include third_party/libretro)
  find_package(Threads REQUIRED)
  target_link_libraries(gsgsim PRIVATE SDL2::SDL2 ${CMAKE_DL_LIBS} Threads::Threads)
  if(WIN32)
    target_link_libraries(gsgsim PRIVATE comdlg32 shell32 ole32 uuid)
    # Folder picker (IFileOpenDialog) needs Windows 7 API; older MinGW headers default lower.
    target_compile_definitions(gsgsim PRIVATE _WIN32_WINNT=0x0601 WINVER=0x0601)
    # windows.h min/max macros break std::min/std::max (throttle.cpp) under MSVC.
    target_compile_definitions(gsgsim PRIVATE NOMINMAX)
  endif()
  target_compile_definitions(gsgsim PRIVATE SDL_MAIN_HANDLED _CRT_SECURE_NO_WARNINGS)
  if(NOT MSVC)
    target_compile_options(gsgsim PRIVATE -Wall -Wextra -Wno-unused-parameter)
  endif()
  if(WIN32 AND GSG_FETCH_SDL)
    add_custom_command(TARGET gsgsim POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:gsgsim>)
  endif()
  install(TARGETS gsgsim RUNTIME DESTINATION bin)
endif()

# ---- gsgrun (device) ------------------------------------------------------
if(GSG_BUILD_RUNNER AND UNIX AND NOT APPLE)
  add_executable(gsgrun src/device/gsgrun.c)
  target_include_directories(gsgrun PRIVATE include)
  target_link_libraries(gsgrun PRIVATE SDL2::SDL2 ${CMAKE_DL_LIBS})
  target_compile_definitions(gsgrun PRIVATE SDL_MAIN_HANDLED _GNU_SOURCE)
  target_compile_options(gsgrun PRIVATE -Wall -Wextra)
  install(TARGETS gsgrun RUNTIME DESTINATION bin)
endif()

# ---- examples -------------------------------------------------------------
if(GSG_BUILD_EXAMPLES)
  gsg_add_cart(hello examples/hello/hello.c)
  gsg_add_cart(lumen examples/lumen/lumen.c)
  gsg_add_cart(inputlab examples/inputlab/inputlab.c)
  install(TARGETS hello lumen inputlab LIBRARY DESTINATION carts)
endif()

# ---- tests ----------------------------------------------------------------
option(GSG_BUILD_TESTS "Build libretro test core and ctest checks" ON)
if(GSG_BUILD_TESTS AND GSG_BUILD_SIM AND GSG_BUILD_EXAMPLES)
  enable_testing()
  add_library(gsg_test_libretro MODULE tests/retro_test_core.c)
  target_include_directories(gsg_test_libretro PRIVATE third_party/libretro)
  set_target_properties(gsg_test_libretro PROPERTIES PREFIX "")
  set(_t ${CMAKE_BINARY_DIR}/test-out)
  add_test(NAME cart_hello COMMAND gsgsim --headless 120 --data ${_t}/data --input 10:a+right
           --screenshot ${_t}/hello.bmp $<TARGET_FILE:hello>)
  add_test(NAME libretro_core COMMAND gsgsim --headless 120 --data ${_t}/data --opt testcore_color=red
           --input 20:b+left --input 30:paddle=12000 --input 40:ball=30,20 --input 50:key=7
           --screenshot ${_t}/retro.bmp --core $<TARGET_FILE:gsg_test_libretro> ${CMAKE_SOURCE_DIR}/CMakeLists.txt)
  add_test(NAME replay_determinism COMMAND ${CMAKE_COMMAND}
           -DSIM=$<TARGET_FILE:gsgsim> -DCART=$<TARGET_FILE:lumen> -DOUT=${_t}
           -P ${CMAKE_SOURCE_DIR}/tests/replay_check.cmake)
  add_test(NAME inputlab_diag COMMAND ${CMAKE_COMMAND}
           -DSIM=$<TARGET_FILE:gsgsim> -DCART=$<TARGET_FILE:inputlab> -DOUT=${_t}
           -P ${CMAKE_SOURCE_DIR}/tests/inputlab_diag.cmake)
  # Export for Go: the cart's sidecar must lead back to its source (no cross compiler needed).
  add_test(NAME export_plan COMMAND gsgsim --data ${_t}/data --export-plan $<TARGET_FILE:lumen>)
  # Pass only on a resolved plan: an error message also names the source path.
  set_tests_properties(export_plan PROPERTIES
    PASS_REGULAR_EXPRESSION "\n  [^\n]*examples[/\\\\]lumen[/\\\\]lumen\\.c\n.*\noutput "
    FAIL_REGULAR_EXPRESSION "gsgsim:|does not exist|No source")
  # Real mode 12 capture: every decoded spinner step must be one detent.
  add_executable(spinner_abs_decode tests/spinner_abs_decode.c)
  target_include_directories(spinner_abs_decode PRIVATE include)
  add_test(NAME spinner_abs_decode COMMAND spinner_abs_decode ${CMAKE_SOURCE_DIR}/tests/data/mode12-spinner-abs-z.txt)
  foreach(_mode 12 18 21 25)
    add_test(NAME spinner_endless_mode${_mode} COMMAND ${CMAKE_COMMAND}
             -DSIM=$<TARGET_FILE:gsgsim> -DCART=$<TARGET_FILE:inputlab> -DOUT=${_t} -DMODE=${_mode}
             -P ${CMAKE_SOURCE_DIR}/tests/spinner_endless.cmake)
  endforeach()
  add_test(NAME lumen_aim COMMAND ${CMAKE_COMMAND}
           -DSIM=$<TARGET_FILE:gsgsim> -DCART=$<TARGET_FILE:lumen> -DOUT=${_t}
           -P ${CMAKE_SOURCE_DIR}/tests/lumen_aim.cmake)
  add_test(NAME lights_go COMMAND ${CMAKE_COMMAND}
           -DSIM=$<TARGET_FILE:gsgsim> -DCART=$<TARGET_FILE:lumen> -DOUT=${_t}
           -P ${CMAKE_SOURCE_DIR}/tests/lights_go.cmake)
  add_test(NAME go_speed COMMAND ${CMAKE_COMMAND}
           -DSIM=$<TARGET_FILE:gsgsim> -DCART=$<TARGET_FILE:lumen> -DSRC=${CMAKE_SOURCE_DIR} -DOUT=${_t}
           -P ${CMAKE_SOURCE_DIR}/tests/go_speed.cmake)
  # set_view: smaller picture scaled up by host, saved as device shows it.
  gsg_add_cart(view_cart tests/view_cart.c)
  add_test(NAME cart_view COMMAND ${CMAKE_COMMAND}
           -DSIM=$<TARGET_FILE:gsgsim> -DCART=$<TARGET_FILE:view_cart> -DOUT=${_t}
           -P ${CMAKE_SOURCE_DIR}/tests/view_check.cmake)
  # request_quit / set_home_quit: cart ends the session itself.
  gsg_add_cart(quit_cart tests/quit_cart.c)
  add_test(NAME cart_quit COMMAND ${CMAKE_COMMAND}
           -DSIM=$<TARGET_FILE:gsgsim> -DCART=$<TARGET_FILE:quit_cart> -DOUT=${_t}
           -P ${CMAKE_SOURCE_DIR}/tests/quit_check.cmake)
endif()
