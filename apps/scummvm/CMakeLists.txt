cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(scummvm)

include(${CMAKE_CURRENT_LIST_DIR}/../common.cmake)

# The app (scummvm.so: the list, the settings, the game screen) is small and
# C. ScummVM is in modules the app opens with aos_hal_module_open() only
# while it needs them (main/svm_api.h): build/modules/detect.so names the
# games, and each engine is a module of its own with ScummVM's common code
# linked in (a module resolves only against the firmware's table, so the
# engines cannot share one copy of it). tools/install_apps.sh puts them in
# the card's apps/scummvm/. board.cmake builds the libraries.
include(${CMAKE_CURRENT_LIST_DIR}/board.cmake)

include(elf_loader)
project_so(scummvm)

# Each module: base/plugins.cpp built for its engines, the engine's library
# (or every engine's detection), ScummVM's common code and the runtime, and
# the end of the constructor table last; linked and stripped as
# project_so() links an app (its so_* lists are in scope here).
set(_mod_dir ${CMAKE_BINARY_DIR}/modules)
file(MAKE_DIRECTORY ${_mod_dir})
set(_mod_targets "")
foreach(_m detect ${SVM_ENGINE_LIST})
    set(_so ${_mod_dir}/${_m}.so)
    if(_m STREQUAL "detect")
        set(_lib ${CMAKE_BINARY_DIR}/svm/libsvm_det.a)
        set(_dep svm_det)
    else()
        set(_lib ${CMAKE_BINARY_DIR}/svm/libsvm_eng_${_m}.a)
        set(_dep svm_eng_${_m})
    endif()
    add_custom_command(OUTPUT ${_so}
        COMMAND ${CMAKE_C_COMPILER} ${so_link_flags} -o ${_so}
                $<TARGET_OBJECTS:svm_plug_${_m}>
                -Wl,--start-group ${_lib} ${CMAKE_BINARY_DIR}/svm/libsvm_base.a -Wl,--end-group
                $<TARGET_OBJECTS:svm_rt_end>
                -Wl,--undefined=svm_module_api -Wl,--allow-shlib-undefined
                -Wl,-Map=${_mod_dir}/${_m}.map
        COMMAND ${CMAKE_STRIP_SO} ${so_strip_flags} ${_so}
        DEPENDS ${_dep} svm_base svm_plug_${_m} svm_rt_end
        COMMAND_EXPAND_LISTS
        COMMENT "Build the module ${_m}.so"
        VERBATIM)
    list(APPEND _mod_targets ${_so})
endforeach()
add_custom_target(svm_modules ALL DEPENDS ${_mod_targets})
add_dependencies(so svm_modules)
