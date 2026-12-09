# The simulator's side of DOS: FreeDOS's files (freedos.cmake), a static
# library the simulator links. Included from sim/CMakeLists.txt's scope.
include(${CMAKE_CURRENT_LIST_DIR}/freedos.cmake)
dos_gen_freedos(${CMAKE_CURRENT_BINARY_DIR}/ds_freedos.c)
add_library(dos_freedos_sim STATIC ${CMAKE_CURRENT_BINARY_DIR}/ds_freedos.c)
list(APPEND AOS_SIM_APP_LIBS dos_freedos_sim)
