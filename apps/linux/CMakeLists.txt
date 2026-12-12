cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(linux)

include(${CMAKE_CURRENT_LIST_DIR}/../common.cmake)

# The machine (core/rv32_*.c) is compiled into the .so beside main/*.c
# (project_so takes extra C files from ELF_LIBS); its interpreter asks for
# -O2 and its own GCC options itself (rv32_cpu.c).
file(GLOB LNX_CORE ${CMAKE_CURRENT_LIST_DIR}/core/rv32_*.c)
set(ELF_LIBS ${LNX_CORE})
include(elf_loader)
project_so(linux)
