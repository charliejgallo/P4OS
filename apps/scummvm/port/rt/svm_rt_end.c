/*
 * P4OS - ScummVM: the end of a module's constructor table (board only).
 *
 * svm_rt.cpp runs the module's .init_array itself, between its start
 * marker (in .init_array.00000, which the linker sorts first) and this
 * one, in plain .init_array from the last object of the link (the build
 * puts it there), so after every other constructor. As Vision's
 * engine/ve_ctors_end.c.
 */
typedef void (*svm_ctor_t)(void);

__attribute__((used, section(".init_array"))) const svm_ctor_t svm_ctor_end[1] = {0};
