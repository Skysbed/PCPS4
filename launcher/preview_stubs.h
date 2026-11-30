/* Host preview: draws launcher screens to PPM files without a console. */
#include <time.h>
#include "pcps4_launcher.c"
uint64_t sceKernelGetProcessTime(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }
int32_t sceVideoOutOpen(int32_t u, int32_t b, int32_t i, const void *p) { return -1; }
int32_t sceVideoOutClose(int32_t h) { return 0; }
int32_t sceVideoOutRegisterBuffers(int32_t h, int32_t s, void *const *a, int32_t c, const void *t) { return 0; }
int32_t sceVideoOutSubmitFlip(int32_t h, int32_t i, uint32_t m, int64_t a) { return 0; }
void sceVideoOutSetBufferAttribute(void *a, uint32_t f, uint32_t t, uint32_t s, uint32_t w, uint32_t h, uint32_t p) {}
int32_t sceVideoOutSetFlipRate(int32_t h, int32_t r) { return 0; }
int32_t sceVideoOutAddFlipEvent(void *e, int32_t h, void *u) { return 0; }
int32_t sceKernelCreateEqueue(void **e, const char *n) { return 0; }
int32_t sceKernelDeleteEqueue(void *e) { return 0; }
int32_t sceKernelWaitEqueue(void *e, void *v, int32_t n, int32_t *o, uint32_t *t) { return 0; }
int32_t sceKernelAllocateDirectMemory(int64_t s, int64_t e, size_t l, size_t a, int32_t t, int64_t *o) { return -1; }
int32_t sceKernelMapDirectMemory(void **a, size_t l, int32_t p, int32_t f, int64_t o, size_t al) { return -1; }
int32_t sceKernelReleaseDirectMemory(int64_t o, size_t l) { return 0; }
int32_t sceKernelMunmap(void *a, size_t l) { return 0; }
size_t sceKernelGetDirectMemorySize(void) { return 0; }
int32_t sceKernelUsleep(uint32_t u) { return 0; }
int32_t sceUserServiceInitialize(void *p) { return 0; }
int32_t sceUserServiceGetInitialUser(int32_t *u) { return -1; }
int32_t sceUserServiceGetUserName(int32_t u, char *n, size_t s) { return -1; }
int32_t scePadInit(void) { return 0; }
int32_t scePadOpen(int32_t u, int32_t t, int32_t i, void *p) { return -1; }
int32_t scePadClose(int32_t h) { return 0; }
int32_t scePadReadState(int32_t h, PadData *d) { return -1; }
static int32_t fake_clock(RtcTime *t) { time_t n = time(NULL); struct tm m; localtime_r(&n, &m); memset(t, 0, sizeof(*t)); t->hour = (uint16_t)m.tm_hour; t->minute = (uint16_t)m.tm_min; return 0; }
int32_t sceKernelLoadStartModule(const char *p, size_t a, const void *v, uint32_t f, const void *o, int *r) { return 1; }
#ifndef OWN_DLSYM
int32_t sceKernelDlsym(int32_t h, const char *n, void **a) { *a = (void *)fake_clock; return 0; }
#endif


