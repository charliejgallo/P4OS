# P4OS - ScummVM in the simulator (included by sim/CMakeLists.txt when the
# app is in P4OS_SIM_APPS): ScummVM's common code, every engine with its
# detection and the backend, built by the Mac's compiler into one object
# whose only global is svm_module_api (ScummVM's names are generic, and the
# simulator links every app into one executable), as the Emulador's cores.
# The app's C (main/*.c) is built by sim/CMakeLists.txt with the other apps;
# under AOS_SIM it calls svm_module_api() directly instead of opening a
# module.

enable_language(CXX)

include(${CMAKE_CURRENT_LIST_DIR}/sources.cmake)

set(_svm_srcs ${SVM_SRCS_BASE} ${SVM_SRC_PLUGINS} ${SVM_SRCS_PORT} ${SVM_SRCS_THIRD} ${CMAKE_CURRENT_LIST_DIR}/port/rt/svm_rt.cpp)
foreach(_e ${SVM_ENGINE_LIST})
    string(TOUPPER ${_e} _E)
    list(APPEND _svm_srcs ${SVM_SRCS_${_E}} ${SVM_SRCS_DET_${_E}})
endforeach()

add_library(svm_sim_objs OBJECT ${_svm_srcs})
target_include_directories(svm_sim_objs PRIVATE ${SVM_INCLUDES}
    ${CMAKE_CURRENT_LIST_DIR}/../../components/aos_hal/include)
target_compile_definitions(svm_sim_objs PRIVATE AOS_SIM SVM_MOD_ALL ${SVM_DEFINES})
# -fno-common: a tentative definition would stay a common symbol, which the
# -r link below cannot make local. ScummVM is third-party: quiet.
target_compile_options(svm_sim_objs PRIVATE
    -O2
    -fno-common
    -w
    $<$<COMPILE_LANGUAGE:CXX>:-std=c++11>
    $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>)

set(_svm_one ${CMAKE_CURRENT_BINARY_DIR}/svm_sim_one.o)
if(APPLE)
    add_custom_command(OUTPUT ${_svm_one}
        COMMAND ${CMAKE_CXX_COMPILER} -r -nostdlib -Wl,-exported_symbol,_svm_module_api
                -o ${_svm_one} $<TARGET_OBJECTS:svm_sim_objs>
        DEPENDS svm_sim_objs $<TARGET_OBJECTS:svm_sim_objs>
        COMMAND_EXPAND_LISTS
        COMMENT "Linking ScummVM into one object")
else()
    add_custom_command(OUTPUT ${_svm_one}
        COMMAND ${CMAKE_LINKER} -r -o ${_svm_one}.all $<TARGET_OBJECTS:svm_sim_objs>
        COMMAND ${CMAKE_OBJCOPY} --keep-global-symbol=svm_module_api ${_svm_one}.all ${_svm_one}
        DEPENDS svm_sim_objs $<TARGET_OBJECTS:svm_sim_objs>
        COMMAND_EXPAND_LISTS
        COMMENT "Linking ScummVM into one object")
endif()
set_source_files_properties(${_svm_one} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
add_library(svm_sim STATIC ${_svm_one})
set_target_properties(svm_sim PROPERTIES LINKER_LANGUAGE C)
if(APPLE)
    target_link_libraries(svm_sim INTERFACE c++)
else()
    target_link_libraries(svm_sim INTERFACE stdc++)
endif()

list(APPEND AOS_SIM_APP_LIBS svm_sim)
