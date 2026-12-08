# AGSGECart.cmake - build GameStation Go carts with CMake, inside or outside this repository.
#
#   set(AGSGE_DIR "path/to/AGSGE")            # repository root
#   include(${AGSGE_DIR}/cmake/AGSGECart.cmake)
#   gsg_add_cart(mygame src/mygame.c)          # produces mygame.so / mygame.dll
#
# Next to each cart it also writes <name>.gsgsrc, a source map that gsgsim's
# "Export for Go" uses to rebuild the cart for the device. It lists the sources
# given here (C only on device), the target's include directories and compile
# definitions, and this SDK's root.
set(_GSG_SDK_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." CACHE INTERNAL "")
get_filename_component(_GSG_SDK_ROOT "${_GSG_SDK_ROOT}" ABSOLUTE)
if(NOT TARGET gsg_sdk)
  add_library(gsg_sdk INTERFACE)
  target_include_directories(gsg_sdk INTERFACE ${CMAKE_CURRENT_LIST_DIR}/../include)
endif()

function(gsg_add_cart name)
  add_library(${name} MODULE ${ARGN})
  target_link_libraries(${name} PRIVATE gsg_sdk)
  set_target_properties(${name} PROPERTIES PREFIX "" C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden)
  if(NOT MSVC)
    target_compile_options(${name} PRIVATE -Wall -Wextra)
    if(NOT WIN32)
      target_link_libraries(${name} PRIVATE m)
    endif()
  endif()

  set(_map "# AGSGE cart source map for ${name}, written by gsg_add_cart(). Read by gsgsim Export for Go.\n")
  string(APPEND _map "sdk ${_GSG_SDK_ROOT}\n")
  foreach(_src IN LISTS ARGN)
    get_filename_component(_abs "${_src}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    string(APPEND _map "source ${_abs}\n")
  endforeach()
  set(_inc "$<TARGET_PROPERTY:${name},INCLUDE_DIRECTORIES>")
  set(_def "$<TARGET_PROPERTY:${name},COMPILE_DEFINITIONS>")
  string(APPEND _map "$<$<BOOL:${_inc}>:include $<JOIN:${_inc},\ninclude >\n>")
  string(APPEND _map "$<$<BOOL:${_def}>:define $<JOIN:${_def},\ndefine >\n>")
  file(GENERATE OUTPUT "$<TARGET_FILE_DIR:${name}>/${name}.gsgsrc" CONTENT "${_map}")
endfunction()
