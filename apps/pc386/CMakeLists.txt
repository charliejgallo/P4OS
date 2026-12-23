cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(pc386)

include(${CMAKE_CURRENT_LIST_DIR}/../common.cmake)

# The PC: port/p3c_*.c, which include Tiny386's files (core/) and ask for
# their own GCC options, compiled into the .so beside main/*.c (project_so
# takes extra C files from ELF_LIBS).
file(GLOB P3C_SRC ${CMAKE_CURRENT_LIST_DIR}/port/p3c_*.c)
# The BIOS, generated into the build directory.
include(${CMAKE_CURRENT_LIST_DIR}/bios.cmake)
p3_gen_bios(${CMAKE_BINARY_DIR}/p3_bios.c)
set(ELF_LIBS ${P3C_SRC} ${CMAKE_BINARY_DIR}/p3_bios.c)
include(elf_loader)
project_so(pc386)
