# The simulator's side of the Amiga: the core (core/sources.cmake) built by
# the Mac's compiler and linked with -r into one object whose only globals
# are its amiga_* functions (Musashi is also in the Emulador's Mega Drive,
# and the simulator links every app into one program). Included from
# sim/CMakeLists.txt's scope.

include(${CMAKE_CURRENT_LIST_DIR}/core/sources.cmake)
add_library(amiga_core_sim_objs OBJECT ${AM_CORE_SRCS})
target_include_directories(amiga_core_sim_objs PRIVATE ${AM_CORE_INCLUDES})
target_compile_definitions(amiga_core_sim_objs PRIVATE AOS_SIM ${AM_CORE_DEFINES})
# -fno-common: a tentative definition would stay a common symbol, which the
# -r link below cannot make local.
target_compile_options(amiga_core_sim_objs PRIVATE ${AM_CORE_OPTIONS} -fno-common)

set(_am_one ${CMAKE_CURRENT_BINARY_DIR}/amiga_core_sim.o)
if(APPLE)
    # ld64 turns every global not exported into a local symbol with -r.
    add_custom_command(OUTPUT ${_am_one}
        COMMAND ${CMAKE_C_COMPILER} -r -nostdlib -Wl,-exported_symbol,_amiga_*
                -o ${_am_one} $<TARGET_OBJECTS:amiga_core_sim_objs>
        DEPENDS amiga_core_sim_objs $<TARGET_OBJECTS:amiga_core_sim_objs>
        COMMAND_EXPAND_LISTS
        COMMENT "Linking the Amiga core into one object")
else()
    add_custom_command(OUTPUT ${_am_one}
        COMMAND ${CMAKE_LINKER} -r -o ${_am_one}.all $<TARGET_OBJECTS:amiga_core_sim_objs>
        COMMAND ${CMAKE_OBJCOPY} --wildcard --keep-global-symbol=amiga_* ${_am_one}.all ${_am_one}
        DEPENDS amiga_core_sim_objs $<TARGET_OBJECTS:amiga_core_sim_objs>
        COMMAND_EXPAND_LISTS
        COMMENT "Linking the Amiga core into one object")
endif()
set_source_files_properties(${_am_one} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
add_library(amiga_core_sim STATIC ${_am_one})
set_target_properties(amiga_core_sim PROPERTIES LINKER_LANGUAGE C)

list(APPEND AOS_SIM_APP_LIBS amiga_core_sim)
