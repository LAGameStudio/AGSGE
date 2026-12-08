# Starter project for a GameStation Go game built with AGSGE.
# Copy this folder anywhere, then:
#   cmake -S . -B build -DAGSGE_DIR=/path/to/AGSGE
#   cmake --build build
#   /path/to/gsgsim build/mygame.so        (mygame.dll on Windows)
cmake_minimum_required(VERSION 3.16)
project(mygame C)

set(AGSGE_DIR "${CMAKE_CURRENT_LIST_DIR}/../.." CACHE PATH "AGSGE repository root")
include(${AGSGE_DIR}/cmake/AGSGECart.cmake)

set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
gsg_add_cart(mygame src/mygame.c)
