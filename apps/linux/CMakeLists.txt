cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(linux)

include(${CMAKE_CURRENT_LIST_DIR}/../common.cmake)

# The machine (core/rv32_*.c) is compiled into the .so beside main/*.c; its
# interpreter asks for -O2 and its own GCC options itself (rv32_cpu.c).
include(elf_loader)
project_so(linux)
