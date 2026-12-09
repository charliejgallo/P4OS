# The simulator's side of the Spectrum: its ROMs (roms.cmake), a static
# library the simulator links. Included from sim/CMakeLists.txt's scope.
include(${CMAKE_CURRENT_LIST_DIR}/roms.cmake)
zx_gen_roms(${CMAKE_CURRENT_BINARY_DIR}/zx_roms.c)
add_library(spectrum_roms_sim STATIC ${CMAKE_CURRENT_BINARY_DIR}/zx_roms.c)
list(APPEND AOS_SIM_APP_LIBS spectrum_roms_sim)
