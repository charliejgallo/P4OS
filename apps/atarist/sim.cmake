# The simulator's side of the Atari ST: the core (core/sources.cmake) built
# by the Mac's compiler and linked with -r into one object whose only
# globals are its st_* functions (Musashi is also in the Amiga and the
# Emulador's Mega Drive, and the simulator links every app into one
# program). Included from sim/CMakeLists.txt's scope.

include(${CMAKE_CURRENT_LIST_DIR}/core/sources.cmake)
add_library(atarist_core_sim_objs OBJECT ${ST_CORE_SRCS})
target_include_directories(atarist_core_sim_objs PRIVATE ${ST_CORE_INCLUDES})
target_compile_definitions(atarist_core_sim_objs PRIVATE AOS_SIM ${ST_CORE_DEFINES})
# -fno-common: a tentative definition would stay a common symbol, which the
# -r link below cannot make local.
target_compile_options(atarist_core_sim_objs PRIVATE ${ST_CORE_OPTIONS} -fno-common)

set(_st_one ${CMAKE_CURRENT_BINARY_DIR}/atarist_core_sim.o)
if(APPLE)
    # ld64 turns every global not exported into a local symbol with -r.
    add_custom_command(OUTPUT ${_st_one}
        COMMAND ${CMAKE_C_COMPILER} -r -nostdlib -Wl,-exported_symbol,_st_*
                -o ${_st_one} $<TARGET_OBJECTS:atarist_core_sim_objs>
        DEPENDS atarist_core_sim_objs $<TARGET_OBJECTS:atarist_core_sim_objs>
        COMMAND_EXPAND_LISTS
        COMMENT "Linking the Atari ST core into one object")
else()
    add_custom_command(OUTPUT ${_st_one}
        COMMAND ${CMAKE_LINKER} -r -o ${_st_one}.all $<TARGET_OBJECTS:atarist_core_sim_objs>
        COMMAND ${CMAKE_OBJCOPY} --wildcard --keep-global-symbol=st_* ${_st_one}.all ${_st_one}
        DEPENDS atarist_core_sim_objs $<TARGET_OBJECTS:atarist_core_sim_objs>
        COMMAND_EXPAND_LISTS
        COMMENT "Linking the Atari ST core into one object")
endif()
set_source_files_properties(${_st_one} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
add_library(atarist_core_sim STATIC ${_st_one})
set_target_properties(atarist_core_sim PROPERTIES LINKER_LANGUAGE C)

list(APPEND AOS_SIM_APP_LIBS atarist_core_sim)
