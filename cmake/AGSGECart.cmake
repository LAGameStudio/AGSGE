# AGSGECart.cmake - build GameStation Go carts with CMake, inside or outside this repository.
#
#   set(AGSGE_DIR "path/to/AGSGE")            # repository root
#   include(${AGSGE_DIR}/cmake/AGSGECart.cmake)
#   gsg_add_cart(mygame src/mygame.c)          # produces mygame.so / mygame.dll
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
endfunction()
