cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(c64)

include(${CMAKE_CURRENT_LIST_DIR}/../common.cmake)

include(elf_loader)
project_so(c64)
