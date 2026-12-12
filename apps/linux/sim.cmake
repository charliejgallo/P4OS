# The simulator's side of Linux: the machine (core/), a static library the
# simulator links, built -O2 (main/*.c is globbed by sim/CMakeLists.txt).
# Included from sim/CMakeLists.txt's scope.
file(GLOB _lnx_core CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/core/rv32_*.c)
add_library(linux_core_sim STATIC ${_lnx_core})
target_compile_options(linux_core_sim PRIVATE -O2)
list(APPEND AOS_SIM_APP_LIBS linux_core_sim)
