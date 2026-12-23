# The simulator's side of PC 386: the PC (port/, with core/ inside it), a
# static library the simulator links, built -O2 (main/*.c is globbed by
# sim/CMakeLists.txt). Included from sim/CMakeLists.txt's scope.
file(GLOB _p3c_src CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/port/p3c_*.c)
include(${CMAKE_CURRENT_LIST_DIR}/bios.cmake)
p3_gen_bios(${CMAKE_CURRENT_BINARY_DIR}/p3_bios.c)
add_library(pc386_core_sim STATIC ${_p3c_src} ${CMAKE_CURRENT_BINARY_DIR}/p3_bios.c)
target_compile_options(pc386_core_sim PRIVATE -O2 -w)
list(APPEND AOS_SIM_APP_LIBS pc386_core_sim)
