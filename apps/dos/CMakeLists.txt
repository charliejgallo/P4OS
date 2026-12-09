cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(dos)

include(${CMAKE_CURRENT_LIST_DIR}/../common.cmake)

# FreeDOS's files: generated into the build directory and compiled into
# the .so beside main/*.c (project_so takes extra C files from ELF_LIBS).
include(${CMAKE_CURRENT_LIST_DIR}/freedos.cmake)
dos_gen_freedos(${CMAKE_BINARY_DIR}/ds_freedos.c)
set(ELF_LIBS ${CMAKE_BINARY_DIR}/ds_freedos.c)

include(elf_loader)
project_so(dos)
