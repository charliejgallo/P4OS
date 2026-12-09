# P4OS - ScummVM for the board (included by CMakeLists.txt): the static
# libraries the modules are linked from.
#
#   svm_base         ScummVM's common code, the backend (port/) and the C++
#                    runtime the firmware does not lend (port/rt/)
#   svm_eng_<engine> an engine and its detection
#   svm_det          every engine's detection, for detect.so
#   svm_plug_<m>     base/plugins.cpp for one module's engines
#   svm_rt_end       the end of the constructor table, linked last
#
# Position-independent (they end up inside shared objects), sections per
# function (the modules' --gc-sections drop what nothing calls), hidden (a
# module exports svm_module_api only), no exceptions. ScummVM uses
# dynamic_cast, so RTTI stays, with GCC's own runtime for it built here
# (port/rt/supc). ScummVM is third-party: quiet. -O2: the engines and the
# mixer are the whole frame.

include(${CMAKE_CURRENT_LIST_DIR}/sources.cmake)

get_filename_component(_svm_repo "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
idf_build_get_property(_svm_idf IDF_PATH)
set(_svm_out ${CMAKE_BINARY_DIR}/svm)

set(SVM_BOARD_RT
    ${SVM_PORT}/rt/svm_rt.cpp
    ${SVM_PORT}/rt/svm_libc.c
    ${SVM_PORT}/rt/supc/tinfo.cc
    ${SVM_PORT}/rt/supc/tinfo2.cc
    ${SVM_PORT}/rt/supc/class_type_info.cc
    ${SVM_PORT}/rt/supc/si_class_type_info.cc
    ${SVM_PORT}/rt/supc/vmi_class_type_info.cc
    ${SVM_PORT}/rt/supc/dyncast.cc)

# the backend includes aos_hal.h, which wants ESP-IDF's headers
idf_build_get_property(_svm_idf_incs COMPILE_INCLUDE_DIRECTORIES)

function(svm_lib name type)
    add_library(${name} ${type} ${ARGN})
    target_include_directories(${name} PRIVATE ${SVM_INCLUDES} ${_svm_idf_incs})
    target_compile_definitions(${name} PRIVATE P4OS_RISCV ${SVM_DEFINES})
    target_compile_options(${name} PRIVATE
        -O2
        -fPIC
        -ffunction-sections
        -fdata-sections
        -fvisibility=hidden
        -ffile-prefix-map=${_svm_repo}/=
        -ffile-prefix-map=${_svm_idf}/=esp-idf/
        -w
        # Tremor passes int where libogg says ogg_int32_t, which is long
        # here: the same 32 bits, an error only to GCC 14's C
        $<$<COMPILE_LANGUAGE:C>:-Wno-error=incompatible-pointer-types>
        $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++14>
        $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>
        $<$<COMPILE_LANGUAGE:CXX>:-fno-threadsafe-statics>
        $<$<COMPILE_LANGUAGE:CXX>:-frtti>)
    if(type STREQUAL "STATIC")
        set_target_properties(${name} PROPERTIES ARCHIVE_OUTPUT_DIRECTORY ${_svm_out})
    endif()
endfunction()

svm_lib(svm_base STATIC ${SVM_SRCS_BASE} ${SVM_SRCS_PORT} ${SVM_SRCS_THIRD} ${SVM_BOARD_RT})
set(_det_all "")
foreach(_e ${SVM_ENGINE_LIST})
    string(TOUPPER ${_e} _E)
    svm_lib(svm_eng_${_e} STATIC ${SVM_SRCS_${_E}} ${SVM_SRCS_DET_${_E}})
    svm_lib(svm_plug_${_e} OBJECT ${SVM_SRC_PLUGINS})
    target_compile_definitions(svm_plug_${_e} PRIVATE SVM_MOD_${_E} SVM_ENGINES="${_e}")
    list(APPEND _det_all ${SVM_SRCS_DET_${_E}})
endforeach()
svm_lib(svm_det STATIC ${_det_all})
svm_lib(svm_plug_detect OBJECT ${SVM_SRC_PLUGINS})
target_compile_definitions(svm_plug_detect PRIVATE SVM_MOD_DETECT)
svm_lib(svm_rt_end OBJECT ${SVM_PORT}/rt/svm_rt_end.c)
