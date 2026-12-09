# The app's own files only (C and LVGL). ScummVM, C++, is in modules of its
# own (../CMakeLists.txt, ../board.cmake): the .so's compile step globs
# every .c under main/, so nothing of theirs lives here.
idf_component_register(
    SRCS "scummvm.c" "svm_files.c" "svm_mod.c" "svm_lib.c" "svm_set.c" "svm_game.c" "svm_kb.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
