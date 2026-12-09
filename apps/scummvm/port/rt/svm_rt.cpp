/*
 * P4OS - ScummVM: the pieces of the C++ runtime a module needs and the
 * firmware does not lend (board only; in the simulator the Mac's runtime
 * does all of it and these are empty).
 *
 * - The constructors of ScummVM's globals: the loader does not run a
 *   module's .init_array (Vision and CAS found it first), so
 *   svm_rt_init() runs it, between this file's marker, sorted first, and
 *   svm_rt_end.c's, the last object of the link.
 * - Their destructors, which C++ registers with __cxa_atexit as each
 *   constructor runs: kept here and run by svm_rt_fini() when the game
 *   is over, so what they hold goes back to the heap before the module's
 *   code and data go.
 * - operator new and delete, into PSRAM: the firmware's malloc keeps blocks
 *   under 1 KB in internal RAM (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL), and
 *   ScummVM makes thousands of small strings and objects that have no
 *   business there.
 * - The hooks the compiler calls when a program is broken (a pure virtual
 *   called): they log and stop.
 *
 * RTTI (ScummVM uses dynamic_cast) comes from GCC's own libsupc++ sources,
 * built position-independent in supc/: the toolchain's library is not.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern "C" void svm_rt_init(void);
extern "C" void svm_rt_fini(void);

#ifdef AOS_SIM

extern "C" void svm_rt_init(void) {}
extern "C" void svm_rt_fini(void) {}

#else

#include <new>

extern "C" void *heap_caps_malloc(size_t size, uint32_t caps);
extern "C" void *heap_caps_realloc(void *p, size_t size, uint32_t caps);
extern "C" void aos_hal_log(const char *tag, const char *fmt, ...);
#define RT_CAP_SPIRAM (1u << 10)   /* MALLOC_CAP_SPIRAM */
#define RT_CAP_8BIT   (1u << 2)    /* MALLOC_CAP_8BIT   */

[[noreturn]] static void rt_fatal(const char *why) {
	aos_hal_log("scummvm", "C++ runtime: %s", why);
	__builtin_trap();
}

static void *rt_alloc(size_t n) {
	if (n == 0)
		n = 1;
	void *p = heap_caps_malloc(n, RT_CAP_SPIRAM | RT_CAP_8BIT);
	if (!p)
		p = malloc(n);
	return p;
}

/* ScummVM checks what new returns (it is built without exceptions), so a
 * failed new returns NULL instead of stopping the board */
void *operator new(size_t n) { return rt_alloc(n); }
void *operator new[](size_t n) { return rt_alloc(n); }
void *operator new(size_t n, const std::nothrow_t &) noexcept { return rt_alloc(n); }
void *operator new[](size_t n, const std::nothrow_t &) noexcept { return rt_alloc(n); }
void operator delete(void *p) noexcept { free(p); }
void operator delete[](void *p) noexcept { free(p); }
void operator delete(void *p, size_t) noexcept { free(p); }
void operator delete[](void *p, size_t) noexcept { free(p); }

extern "C" void __cxa_pure_virtual(void) { rt_fatal("pure virtual called"); }
extern "C" void __cxa_deleted_virtual(void) { rt_fatal("deleted virtual called"); }

/* ---- static destructors ---- */

struct rt_dtor {
	void (*fn)(void *);
	void *arg;
};
static rt_dtor *s_dtors;
static int s_ndtors, s_capdtors;

extern "C" __attribute__((visibility("hidden"))) void *__dso_handle = &__dso_handle;

extern "C" int __cxa_atexit(void (*fn)(void *), void *arg, void *dso) {
	(void)dso;
	if (s_ndtors == s_capdtors) {
		int cap = s_capdtors ? s_capdtors * 2 : 256;
		rt_dtor *d = (rt_dtor *)heap_caps_realloc(s_dtors, sizeof *d * cap, RT_CAP_SPIRAM | RT_CAP_8BIT);
		if (!d)
			return -1;
		s_dtors = d;
		s_capdtors = cap;
	}
	s_dtors[s_ndtors].fn = fn;
	s_dtors[s_ndtors].arg = arg;
	s_ndtors++;
	return 0;
}

extern "C" int atexit(void (*fn)(void)) {
	return __cxa_atexit((void (*)(void *))fn, nullptr, nullptr);
}

/* ---- constructors ---- */

typedef void (*rt_ctor_t)(void);
__attribute__((used, section(".init_array.00000"))) static const rt_ctor_t s_ctor_begin[1] = {0};
extern "C" const rt_ctor_t svm_ctor_end[];
static bool s_inited;

extern "C" void svm_rt_init(void) {
	if (s_inited)
		return;
	s_inited = true;
	for (const rt_ctor_t *f = s_ctor_begin + 1; f < svm_ctor_end; f++)
		if (*f && *f != (rt_ctor_t)-1)
			(*f)();
}

extern "C" void svm_rt_fini(void) {
	if (!s_inited)
		return;
	while (s_ndtors > 0) {
		rt_dtor d = s_dtors[--s_ndtors];
		d.fn(d.arg);
	}
	free(s_dtors);
	s_dtors = nullptr;
	s_capdtors = 0;
	s_inited = false;
}

#endif /* AOS_SIM */
