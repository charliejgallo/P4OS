cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(atarist)

include(${CMAKE_CURRENT_LIST_DIR}/../common.cmake)

# The machine (core/: esp32ste and Musashi, MIT) is a static library of its
# own, compiled -O2 and position independent, linked into atarist.so beside
# main/*.c (which project_so() compiles -Os): the 68000 and the chips are
# the whole frame. Only its st_* functions are left global; its hot
# functions come first in its text (core/hot.ld), and its symbols are
# hidden (core/st_core_port.h): no GOT between the core and its state, as
# the Amiga's.
include(${CMAKE_CURRENT_LIST_DIR}/core/sources.cmake)
add_library(atarist_core STATIC ${ST_CORE_SRCS})
idf_build_get_property(_st_idf_path IDF_PATH)
get_filename_component(_st_repo ${CMAKE_CURRENT_LIST_DIR}/../.. ABSOLUTE)
target_include_directories(atarist_core PRIVATE ${ST_CORE_INCLUDES})
# No ESP_PLATFORM: the core's board paths are esp32emu's runtime's
# (FreeRTOS's spinlocks, the flash partitions); a card app's are ST_P4OS
target_compile_definitions(atarist_core PRIVATE ${ST_CORE_DEFINES})
target_compile_options(atarist_core PRIVATE ${ST_CORE_OPTIONS}
    -fPIC -ffunction-sections -fdata-sections
    -ffile-prefix-map=${_st_repo}/=
    -ffile-prefix-map=${_st_idf_path}/=esp-idf/
    # the switches in the chips' register writes get their tables back
    -fjump-tables -ftree-switch-conversion)
set_target_properties(atarist_core PROPERTIES ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/core)

set(_st_one ${CMAKE_BINARY_DIR}/core/atarist_core_one.o)
set(_st_objcopy ${CMAKE_OBJCOPY})
if(NOT _st_objcopy)
    string(REGEX REPLACE "gcc$" "objcopy" _st_objcopy ${CMAKE_C_COMPILER})
endif()
add_custom_command(TARGET atarist_core POST_BUILD
    COMMAND ${CMAKE_C_COMPILER} -nostdlib -r -Wl,-T,${CMAKE_CURRENT_LIST_DIR}/core/hot.ld -o ${_st_one}.all "$<TARGET_OBJECTS:atarist_core>"
    COMMAND ${_st_objcopy} --wildcard --keep-global-symbol=st_* ${_st_one}.all ${_st_one}
    COMMAND ${CMAKE_COMMAND} -E remove $<TARGET_FILE:atarist_core>
    COMMAND ${CMAKE_AR} qc $<TARGET_FILE:atarist_core> ${_st_one}
    COMMAND ${CMAKE_RANLIB} $<TARGET_FILE:atarist_core>
    COMMAND_EXPAND_LISTS
    VERBATIM
    COMMENT "Leaving the Atari ST core's st_* functions its only globals")

set(ELF_LIBS ${CMAKE_BINARY_DIR}/core/libatarist_core.a)

include(elf_loader)
project_so(atarist)
add_dependencies(so atarist_core)
