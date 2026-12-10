cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(amiga)

include(${CMAKE_CURRENT_LIST_DIR}/../common.cmake)

# The machine (core/: esp32ami and Musashi, MIT) is a static library of its
# own, compiled -O2 and position independent, linked into amiga.so beside
# main/*.c (which project_so() compiles -Os): the 68000 and the chips are
# the whole frame. Only its amiga_* functions are left global; its hot
# functions come first in its text (core/hot.ld), and its symbols are
# hidden (core/am_core_port.h): no GOT between the core and its state.
include(${CMAKE_CURRENT_LIST_DIR}/core/sources.cmake)
add_library(amiga_core STATIC ${AM_CORE_SRCS})
idf_build_get_property(_am_idf_path IDF_PATH)
get_filename_component(_am_repo ${CMAKE_CURRENT_LIST_DIR}/../.. ABSOLUTE)
target_include_directories(amiga_core PRIVATE ${AM_CORE_INCLUDES})
# ESP_PLATFORM: the core's board paths (no desktop debugging aids); its
# sdkconfig.h from this build
target_compile_definitions(amiga_core PRIVATE ${AM_CORE_DEFINES} ESP_PLATFORM)
target_include_directories(amiga_core PRIVATE ${CMAKE_BINARY_DIR}/config)
target_compile_options(amiga_core PRIVATE ${AM_CORE_OPTIONS}
    -fPIC -ffunction-sections -fdata-sections
    -ffile-prefix-map=${_am_repo}/=
    -ffile-prefix-map=${_am_idf_path}/=esp-idf/
    # the opcode handlers' switch-free dispatch is a table already; the
    # switches in the chips' register writes get their tables back
    -fjump-tables -ftree-switch-conversion)
set_target_properties(amiga_core PROPERTIES ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/core)

set(_am_one ${CMAKE_BINARY_DIR}/core/amiga_core_one.o)
set(_am_objcopy ${CMAKE_OBJCOPY})
if(NOT _am_objcopy)
    string(REGEX REPLACE "gcc$" "objcopy" _am_objcopy ${CMAKE_C_COMPILER})
endif()
add_custom_command(TARGET amiga_core POST_BUILD
    COMMAND ${CMAKE_C_COMPILER} -nostdlib -r -Wl,-T,${CMAKE_CURRENT_LIST_DIR}/core/hot.ld -o ${_am_one}.all "$<TARGET_OBJECTS:amiga_core>"
    COMMAND ${_am_objcopy} --wildcard --keep-global-symbol=amiga_* ${_am_one}.all ${_am_one}
    COMMAND ${CMAKE_COMMAND} -E remove $<TARGET_FILE:amiga_core>
    COMMAND ${CMAKE_AR} qc $<TARGET_FILE:amiga_core> ${_am_one}
    COMMAND ${CMAKE_RANLIB} $<TARGET_FILE:amiga_core>
    COMMAND_EXPAND_LISTS
    VERBATIM
    COMMENT "Leaving the Amiga core's amiga_* functions its only globals")

set(ELF_LIBS ${CMAKE_BINARY_DIR}/core/libamiga_core.a)

include(elf_loader)
project_so(amiga)
add_dependencies(so amiga_core)
