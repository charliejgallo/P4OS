cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(spectrum)

include(${CMAKE_CURRENT_LIST_DIR}/../common.cmake)

# The ROMs: generated into the build directory and compiled into the .so
# beside main/*.c (project_so takes extra C files from ELF_LIBS).
include(${CMAKE_CURRENT_LIST_DIR}/roms.cmake)
zx_gen_roms(${CMAKE_BINARY_DIR}/zx_roms.c)
set(ELF_LIBS ${CMAKE_BINARY_DIR}/zx_roms.c)

include(elf_loader)
project_so(spectrum)
