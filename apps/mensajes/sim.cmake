# The simulator's side of Mensajes (included by sim/CMakeLists.txt when the
# app is in P4OS_SIM_APPS): its glob takes main/*.c only, so libopus's
# decoder in main/opus (and libwebp's, below) becomes a library of its own, with its defines, and
# its public header is seen by the app's mj_ogg.c.
file(GLOB _mj_opus_src CONFIGURE_DEPENDS
     ${CMAKE_CURRENT_LIST_DIR}/main/opus/src/*.c
     ${CMAKE_CURRENT_LIST_DIR}/main/opus/celt/*.c
     ${CMAKE_CURRENT_LIST_DIR}/main/opus/silk/*.c)
add_library(aos_mensajes_opus STATIC ${_mj_opus_src})
target_compile_definitions(aos_mensajes_opus PRIVATE OPUS_BUILD FIXED_POINT DISABLE_FLOAT_API VAR_ARRAYS)
target_include_directories(aos_mensajes_opus PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/main/opus/celt ${CMAKE_CURRENT_LIST_DIR}/main/opus/silk
    ${CMAKE_CURRENT_LIST_DIR}/main/opus/silk/fixed ${CMAKE_CURRENT_LIST_DIR}/main/opus/src)
target_include_directories(aos_mensajes_opus PUBLIC ${CMAKE_CURRENT_LIST_DIR}/main/opus/include)
target_compile_options(aos_mensajes_opus PRIVATE -w)
include_directories(${CMAKE_CURRENT_LIST_DIR}/main/opus/include)
list(APPEND AOS_SIM_APP_LIBS aos_mensajes_opus)

# libwebp's decoder the same way, with HAVE_CONFIG_H and its own config.h:
# without it cpu.h would take NEON on the Mac's arm64, whose files are not
# vendored; with it, the plain C, as on the board.
file(GLOB _mj_webp_src CONFIGURE_DEPENDS
     ${CMAKE_CURRENT_LIST_DIR}/main/webp/src/dec/*.c
     ${CMAKE_CURRENT_LIST_DIR}/main/webp/src/dsp/*.c
     ${CMAKE_CURRENT_LIST_DIR}/main/webp/src/utils/*.c)
add_library(aos_mensajes_webp STATIC ${_mj_webp_src})
target_compile_definitions(aos_mensajes_webp PRIVATE HAVE_CONFIG_H)
target_include_directories(aos_mensajes_webp PUBLIC ${CMAKE_CURRENT_LIST_DIR}/main/webp)
target_compile_options(aos_mensajes_webp PRIVATE -w)
include_directories(${CMAKE_CURRENT_LIST_DIR}/main/webp)
list(APPEND AOS_SIM_APP_LIBS aos_mensajes_webp)
