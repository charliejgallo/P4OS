cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(mensajes)

include(${CMAKE_CURRENT_LIST_DIR}/../common.cmake)

# Monocypher's SHA-512 and HMAC (PBKDF2 for the two-step password) come from
# the firmware (tools/gen_symbols.py lends them); only the header is needed.
foreach(dir "${AOS_ROOT}/components/monocypher/include")
    idf_build_set_property(COMPILE_INCLUDE_DIRECTORIES "${dir}" APPEND)
    idf_build_set_property(INCLUDE_DIRECTORIES "${dir}" APPEND)
endforeach()

# libopus's decoder (main/opus, VENDOR.md) goes into the .so with the rest:
# project_so() compiles every .c under main/, so the decoder's defines and
# include folders are the whole .so's. None of them means anything to the
# app's own files.
foreach(dir "include" "celt" "silk" "silk/fixed" "src")
    idf_build_set_property(COMPILE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_LIST_DIR}/main/opus/${dir}" APPEND)
endforeach()
foreach(def OPUS_BUILD FIXED_POINT DISABLE_FLOAT_API VAR_ARRAYS)
    idf_build_set_property(COMPILE_DEFINITIONS "${def}" APPEND)
endforeach()

# libwebp's decoder (main/webp, VENDOR.md), the same way: its sources include
# each other as "src/...", from main/webp. On the board's RV32 it takes no
# SIMD by itself, so it needs no config.h (the simulator's does, sim.cmake).
idf_build_set_property(COMPILE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_LIST_DIR}/main/webp" APPEND)
# libwebp's assert()s off, as in a release build: __assert_func is not in the
# firmware's table (the app's own code has none)
idf_build_set_property(COMPILE_DEFINITIONS "NDEBUG" APPEND)

# Builds mensajes.so instead of a whole firmware.
include(elf_loader)
project_so(mensajes)
