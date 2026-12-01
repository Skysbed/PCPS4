/*
 * PCPS4 launcher: a controller-driven dashboard shown before Wine starts.
 *
 * Built as its own module (launcher.prx) so it can be replaced from
 * /data/pcps4/sce_module without reinstalling the package.  The bootstrap
 * calls pcps4_launcher_run():
 *    0  a game was chosen; /data/pcps4_cmdline.txt and /data/pcps4_env.txt
 *       were written for it -> start Wine
 *    1  the player chose to quit
 *   -1  no display -> start Wine with the existing settings
 *
 * The library is one folder per game under /data/pcps4/games:
 *    (nothing)   a folder with just a game in it: its .exe is found and its logo read from that .exe
 *    pcps4.txt   optional key=value lines, which win over what was found:
 *                  name=  info=  exe=  arg= (repeatable)  env= (repeatable)  color=rrggbb  hidden=1
 *                  mode=Label starts a run mode; the arg=/env= lines after it belong to it
 *    cover.png   optional cover art (cover.rgb also works: "PCI1", u16 w, u16 h, RGB bytes)
 *    hero.rgb    optional background art     (same format, usually 960x540)
 * Settings shared by every game live in /data/pcps4/env_common.txt, and the
 * order games were last played in /data/pcps4/recent.txt.
 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <pthread.h>

#include "launcher_font.h"

#define LAUNCHER_VERSION "0.5.2"

#ifndef PCPS4_ROOT
#define PCPS4_ROOT "/data/pcps4"
#endif
#define LIB_DIR PCPS4_ROOT "/games"
#define CACHE_DIR PCPS4_ROOT "/cache"
#define CFG_FILE PCPS4_ROOT "/launcher.cfg"

static void llog(const char *fmt, long a, long b)
{
    FILE *f = fopen(PCPS4_ROOT "/launcher.log", "a");
    if (f) { fprintf(f, fmt, a, b); fputc('\n', f); fclose(f); }
}

#include "game_art.h"
#include "game_detect.h"

/* ---- console services ---------------------------------------------------- */
int32_t sceVideoOutOpen(int32_t user, int32_t bus, int32_t index, const void *param);
int32_t sceVideoOutClose(int32_t handle);
int32_t sceVideoOutRegisterBuffers(int32_t handle, int32_t start, void *const *addrs, int32_t count, const void *attr);
int32_t sceVideoOutSubmitFlip(int32_t handle, int32_t index, uint32_t mode, int64_t arg);
void    sceVideoOutSetBufferAttribute(void *attr, uint32_t fmt, uint32_t tiling, uint32_t aspect,
                                      uint32_t w, uint32_t h, uint32_t pitch);
int32_t sceVideoOutSetFlipRate(int32_t handle, int32_t rate);
int32_t sceVideoOutAddFlipEvent(void *eq, int32_t handle, void *udata);
int32_t sceKernelCreateEqueue(void **eq, const char *name);
int32_t sceKernelDeleteEqueue(void *eq);
int32_t sceKernelWaitEqueue(void *eq, void *ev, int32_t num, int32_t *out, uint32_t *timeout_us);
int32_t sceKernelAllocateDirectMemory(int64_t start, int64_t end, size_t len, size_t align, int32_t type, int64_t *off);
int32_t sceKernelMapDirectMemory(void **addr, size_t len, int32_t prot, int32_t flags, int64_t off, size_t align);
int32_t sceKernelReleaseDirectMemory(int64_t off, size_t len);
int32_t sceKernelMunmap(void *addr, size_t len);
size_t  sceKernelGetDirectMemorySize(void);
int32_t sceKernelUsleep(uint32_t us);
uint64_t sceKernelGetProcessTime(void);   /* microseconds */
int32_t sceUserServiceInitialize(void *param);
int32_t sceUserServiceGetInitialUser(int32_t *user);
int32_t sceUserServiceGetUserName(int32_t user, char *name, size_t size);
int32_t scePadInit(void);
int32_t scePadOpen(int32_t user, int32_t type, int32_t index, void *param);
int32_t scePadClose(int32_t handle);

typedef struct { uint16_t year, month, day, hour, minute, second; uint32_t microsecond; } RtcTime;
int32_t sceKernelLoadStartModule(const char *path, size_t argc, const void *argv, uint32_t flags, const void *opt, int *res);
int32_t sceKernelDlsym(int32_t handle, const char *name, void **addr);

/* The clock library is loaded on demand: a module that imports it directly
 * is refused when the process has not loaded it yet. */
static int32_t sceRtcGetCurrentClockLocalTime(RtcTime *t)
{
    static int32_t (*fn)(RtcTime *);
    static int tried;
    if (!tried)
    {
        int res = 0;
        int32_t h = sceKernelLoadStartModule("libSceRtc.sprx", 0, NULL, 0, NULL, &res);
        tried = 1;
        if (h >= 0) sceKernelDlsym(h, "sceRtcGetCurrentClockLocalTime", (void **)&fn);
    }
    return fn ? fn(t) : -1;
}

typedef struct
{
    uint32_t buttons;
    uint8_t  lx, ly, rx, ry, l2, r2;
    uint16_t padding;
    uint8_t  rest[120];
} PadData;
int32_t scePadReadState(int32_t handle, PadData *data);

enum { B_UP = 0x10, B_RIGHT = 0x20, B_DOWN = 0x40, B_LEFT = 0x80, B_OPTIONS = 0x08,
       B_CROSS = 0x4000, B_CIRCLE = 0x2000, B_TRIANGLE = 0x1000, B_SQUARE = 0x8000,
       B_L1 = 0x400, B_R1 = 0x800 };

/* ---- screen ---------------------------------------------------------------- */
#define SW 1920
#define SH 1080
#define FB_BYTES ((size_t)SW * SH * 4)
#define DMEM_BYTES (((FB_BYTES * 2) + 0x1FFFFF) & ~(size_t)0x1FFFFF)

static int32_t video = -1;
static void *flip_queue;
static void *dmem;
static int64_t dmem_off = -1;
static uint32_t *fb[2];
static int fb_cur;
static uint32_t *canvas;
static uint32_t *hero_buf;      /* full-screen art of the focused game */

static void video_close(void)
{
    if (video >= 0) sceVideoOutClose(video);
    video = -1;
    if (flip_queue) sceKernelDeleteEqueue(flip_queue);
    flip_queue = NULL;
    if (dmem) sceKernelMunmap(dmem, DMEM_BYTES);
    dmem = NULL;
    if (dmem_off >= 0) sceKernelReleaseDirectMemory(dmem_off, DMEM_BYTES);
    dmem_off = -1;
}

static int video_open(void)
{
    static uint8_t attr[64] __attribute__((aligned(16)));
    void *bufs[2];
    int32_t r;

    if ((video = sceVideoOutOpen(0xFF, 0, 0, NULL)) < 0) { llog("videoout open -> 0x%lx", (unsigned)video, 0); return -1; }
    if (sceKernelCreateEqueue(&flip_queue, "pcps4 launcher") < 0) { llog("equeue failed", 0, 0); goto fail; }
    sceVideoOutAddFlipEvent(flip_queue, video, NULL);
    if ((r = sceKernelAllocateDirectMemory(0, (int64_t)sceKernelGetDirectMemorySize(), DMEM_BYTES, 0x200000, 3, &dmem_off)) < 0)
    {
        llog("direct memory alloc -> 0x%lx (size %ld)", (unsigned)r, (long)DMEM_BYTES);
        dmem_off = -1;
        goto fail;
    }
    if ((r = sceKernelMapDirectMemory(&dmem, DMEM_BYTES, 0x33, 0, dmem_off, 0x200000)) < 0)
    {
        llog("direct memory map -> 0x%lx", (unsigned)r, 0);
        dmem = NULL;
        goto fail;
    }
    fb[0] = bufs[0] = dmem;
    fb[1] = bufs[1] = (uint8_t *)dmem + FB_BYTES;
    memset(dmem, 0, FB_BYTES * 2);
    /* 0x80000000: A8R8G8B8 sRGB; tiling 1: linear */
    sceVideoOutSetBufferAttribute(attr, 0x80000000u, 1, 0, SW, SH, SW);
    if ((r = sceVideoOutRegisterBuffers(video, 0, bufs, 2, attr)) < 0) { llog("register buffers -> 0x%lx", (unsigned)r, 0); goto fail; }
    sceVideoOutSetFlipRate(video, 0);
    return 0;
fail:
    video_close();
    return -1;
}



/* ---- drawing on several cores ------------------------------------------------ */
/* A picture is cut into bands of rows and each thread draws its own. If threads can't be had, one does it all. */
#define HELPERS 3
typedef void (*BandFn)(int from, int to);
static struct
{
    pthread_t th[HELPERS];
    pthread_mutex_t m;
    pthread_cond_t go, done;
    BandFn fn;
    int n, count, left, stop;
    unsigned turn;
} pool;

static void band_run(int k)
{
    int parts = pool.n + 1;
    pool.fn(pool.count * k / parts, pool.count * (k + 1) / parts);
}

static void *helper(void *arg)
{
    int k = (int)(intptr_t)arg;
    unsigned seen = 0;
    pthread_mutex_lock(&pool.m);
    for (;;)
    {
        while (!pool.stop && pool.turn == seen) pthread_cond_wait(&pool.go, &pool.m);
        if (pool.stop) break;
        seen = pool.turn;
        pthread_mutex_unlock(&pool.m);
        band_run(k);
        pthread_mutex_lock(&pool.m);
        if (!--pool.left) pthread_cond_signal(&pool.done);
    }
    pthread_mutex_unlock(&pool.m);
    return NULL;
}

static void pool_start(void)
{
    memset(&pool, 0, sizeof(pool));
    if (pthread_mutex_init(&pool.m, NULL)) return;
    if (pthread_cond_init(&pool.go, NULL)) { pthread_mutex_destroy(&pool.m); return; }
    if (pthread_cond_init(&pool.done, NULL)) { pthread_cond_destroy(&pool.go); pthread_mutex_destroy(&pool.m); return; }
    while (pool.n < HELPERS && !pthread_create(&pool.th[pool.n], NULL, helper, (void *)(intptr_t)(pool.n + 1))) pool.n++;
    llog("drawing with %ld threads", pool.n + 1, 0);
    if (!pool.n) { pthread_cond_destroy(&pool.done); pthread_cond_destroy(&pool.go); pthread_mutex_destroy(&pool.m); }
}

/* Every thread is gone before the launcher returns: the game that follows gets a clean process. */
static void pool_stop(void)
{
    if (!pool.n) return;
    pthread_mutex_lock(&pool.m);
    pool.stop = 1;
    pthread_cond_broadcast(&pool.go);
    pthread_mutex_unlock(&pool.m);
    for (int i = 0; i < pool.n; i++) pthread_join(pool.th[i], NULL);
    pthread_cond_destroy(&pool.done);
    pthread_cond_destroy(&pool.go);
    pthread_mutex_destroy(&pool.m);
    pool.n = 0;
}

static void bands(BandFn fn, int count)
{
    if (!pool.n) { fn(0, count); return; }
    pthread_mutex_lock(&pool.m);
    pool.fn = fn; pool.count = count; pool.left = pool.n; pool.turn++;
    pthread_cond_broadcast(&pool.go);
    pthread_mutex_unlock(&pool.m);
    band_run(0);
    pthread_mutex_lock(&pool.m);
    while (pool.left) pthread_cond_wait(&pool.done, &pool.m);
    pthread_mutex_unlock(&pool.m);
}

static void present_rows(int from, int to)
{
    memcpy(fb[fb_cur] + (size_t)from * SW, canvas + (size_t)from * SW, (size_t)(to - from) * SW * 4);
}

/* The package's background picture stays on top of everything until the app takes it down. Done once, after the first
 * picture of ours has been shown, so there is no black in between. Loaded on demand, like the clock. */
static int splash_hidden;
static void hide_splash(void)
{
    int32_t (*fn)(void) = NULL;
    int res = 0;
    int32_t h = sceKernelLoadStartModule("libSceSystemService.sprx", 0, NULL, 0, NULL, &res), r = -1;
    if (h >= 0) sceKernelDlsym(h, "sceSystemServiceHideSplashScreen", (void **)&fn);
    if (fn) r = fn();
    llog("splash hidden -> 0x%lx (module 0x%lx)", (unsigned)r, (unsigned)h);
}

static void present(void)
{
    uint8_t ev[64];
    int32_t n = 0;
    uint32_t timeout = 100000;

    if (video < 0) return;
    bands(present_rows, SH);
    sceVideoOutSubmitFlip(video, fb_cur, 1 /* vsync */, 0);
    sceKernelWaitEqueue(flip_queue, ev, 1, &n, &timeout);
    fb_cur ^= 1;
    if (!splash_hidden) { splash_hidden = 1; hide_splash(); }
}

/* ---- numbers --------------------------------------------------------------- */
static inline float fmin2(float a, float b) { return a < b ? a : b; }
static inline float fmax2(float a, float b) { return a > b ? a : b; }
static inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static inline float smooth(float t) { t = clamp01(t); return t * t * (3 - 2 * t); }
static inline float ease_out(float t) { t = 1 - clamp01(t); return 1 - t * t * t; }
static inline float fabs2(float v) { return v < 0 ? -v : v; }

/* sine of turns (1.0 = a full turn); close enough for motion, and needs no maths library */
static float wave(float turns)
{
    float t = turns - (float)(int)turns, y;
    if (t < 0) t += 1;
    t = t < 0.5f ? t * 2 : t * 2 - 2;                 /* -1..1 around the circle */
    if (t > 1) t -= 2;
    y = 4 * t * (1 - fabs2(t));
    return 0.225f * (y * fabs2(y) - y) + y;
}

static inline float root(float v)
{
#if defined(__x86_64__)
    __asm__("sqrtss %0, %0" : "+x"(v));
    return v;
#else
    return __builtin_sqrtf(v);
#endif
}

/* Moves *v towards `to` at a speed that does not depend on the frame rate. */
static void follow(float *v, float to, float rate, float dt)
{
    float k = rate * dt;
    k = k / (1 + k + 0.48f * k * k) * (1 + 0.48f * k);
    *v += (to - *v) * clamp01(k);
    if (fabs2(to - *v) < 0.0008f) *v = to;
}

/* A spring: quick, with the slightest overshoot, and the same at any frame rate. */
typedef struct { float v, speed; } Spring;
static void spring(Spring *s, float to, float stiff, float damp, float dt)
{
    int n = dt > 0.0085f ? (int)(dt / 0.0085f) + 1 : 1;
    dt /= (float)n;
    while (n--)
    {
        s->speed += ((to - s->v) * stiff - s->speed * damp) * dt;
        s->v += s->speed * dt;
    }
    if (fabs2(to - s->v) < 0.0015f && fabs2(s->speed) < 0.02f) { s->v = to; s->speed = 0; }
}

/* ---- colour ---------------------------------------------------------------- */
static inline uint32_t rgb(int r, int g, int b) { return 0xFF000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b; }
static inline int R(uint32_t c) { return (c >> 16) & 255; }
static inline int G(uint32_t c) { return (c >> 8) & 255; }
static inline int B(uint32_t c) { return c & 255; }

/* Two channels at once; a is 0..255. */
static inline uint32_t blend(uint32_t d, uint32_t c, int a)
{
    uint32_t k = (uint32_t)(a + (a >> 7)), ik = 256 - k;
    uint32_t rb = (((c & 0xFF00FF) * k + (d & 0xFF00FF) * ik) >> 8) & 0xFF00FF;
    uint32_t g = (((c & 0x00FF00) * k + (d & 0x00FF00) * ik) >> 8) & 0x00FF00;
    return 0xFF000000u | rb | g;
}

static inline uint32_t add_light(uint32_t d, uint32_t c, int a)
{
    int r = R(d) + R(c) * a / 255, g = G(d) + G(c) * a / 255, b = B(d) + B(c) * a / 255;
    return rgb(r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
}

static uint32_t scale_col(uint32_t c, int pct)
{
    int r = R(c) * pct / 100, g = G(c) * pct / 100, b = B(c) * pct / 100;
    return rgb(r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
}

/* The same hue, kept to one range of strength, so any game's colour sits well next to any other. */
static uint32_t calm(uint32_t c)
{
    int mx = R(c) > G(c) ? R(c) : G(c), l;
    if (B(c) > mx) mx = B(c);
    if (mx < 1) mx = 1;
    c = rgb(R(c) * 190 / mx, G(c) * 190 / mx, B(c) * 190 / mx);
    l = (R(c) * 3 + G(c) * 6 + B(c)) / 10;
    return blend(c, rgb(l, l, l), 58);
}

#define C_TEXT      rgb(244, 245, 248)
#define C_MUTED     rgb(176, 181, 194)
#define C_FAINT     rgb(128, 134, 150)
#define C_SURFACE   rgb(24, 26, 34)
#define C_SURFACE_2 rgb(44, 48, 60)
#define C_INK       rgb(14, 15, 20)
#define C_OK        rgb(96, 211, 148)
#define C_WARN      rgb(255, 196, 92)
#define C_HOUSE     rgb(92, 128, 176)
#define C_HOUSE_2   rgb(96, 86, 128)
#define C_SAND      rgb(236, 190, 128)

/* ---- images ---------------------------------------------------------------- */
typedef struct { int w, h; uint32_t *px; } Image;

static int image_load(Image *img, const char *path)
{
    uint8_t hdr[8];
    FILE *f = fopen(path, "rb");
    size_t n;

    img->px = NULL;
    if (!f) return -1;
    if (fread(hdr, 1, 8, f) != 8 || memcmp(hdr, "PCI1", 4)) goto fail;
    img->w = hdr[4] | (hdr[5] << 8);
    img->h = hdr[6] | (hdr[7] << 8);
    if (img->w <= 0 || img->h <= 0 || img->w > 4096 || img->h > 4096) goto fail;
    n = (size_t)img->w * img->h;
    if (!(img->px = malloc(n * 4)) || fread((uint8_t *)img->px + n, 1, n * 3, f) != n * 3) goto fail;
    for (size_t i = 0; i < n; i++)       /* the bytes sit at the end of the buffer and are widened in place */
    {
        const uint8_t *p = (uint8_t *)img->px + n + i * 3;
        img->px[i] = 0xFF000000u | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
    }
    fclose(f);
    return 0;
fail:
    free(img->px);
    img->px = NULL;
    fclose(f);
    return -1;
}

static inline uint32_t mix2(uint32_t a, uint32_t b, uint32_t k)     /* k of 256 towards b */
{
    uint32_t rb = (((a & 0xFF00FF) * (256 - k) + (b & 0xFF00FF) * k) >> 8) & 0xFF00FF;
    uint32_t g = (((a & 0x00FF00) * (256 - k) + (b & 0x00FF00) * k) >> 8) & 0x00FF00;
    return 0xFF000000u | rb | g;
}

static inline uint32_t image_sample(const Image *img, int fx, int fy)   /* 16.16 fixed point, bilinear */
{
    int x = fx >> 16, y = fy >> 16, x1 = x + 1 < img->w, y1 = y + 1 < img->h ? img->w : 0;
    const uint32_t *p = img->px + (size_t)y * img->w + x;
    uint32_t ax = ((uint32_t)fx >> 8) & 255, ay = ((uint32_t)fy >> 8) & 255;
    return mix2(mix2(p[0], p[x1], ax), mix2(p[y1], p[y1 + x1], ax), ay);
}

/* ---- shapes ---------------------------------------------------------------- */
/* Coverage (0..255) of a rounded rectangle at (x, y) relative to its corner. */
static inline int rr_cover(int x, int y, int w, int h, int rad)
{
    int cx = x < rad ? rad - x : (x >= w - rad ? x - (w - rad - 1) : 0);
    int cy = y < rad ? rad - y : (y >= h - rad ? y - (h - rad - 1) : 0);
    if (!cx || !cy) return 255;
    {
        float d = root(((float)cx - 0.5f) * ((float)cx - 0.5f) + ((float)cy - 0.5f) * ((float)cy - 0.5f));
        float a = (float)rad - d + 0.5f;
        return a >= 1 ? 255 : a <= 0 ? 0 : (int)(a * 255);
    }
}

static void fill_rr(int x0, int y0, int w, int h, int rad, uint32_t c, int alpha)
{
    if (rad > h / 2) rad = h / 2;
    if (rad > w / 2) rad = w / 2;
    for (int y = 0; y < h; y++)
    {
        int py = y0 + y, xa = x0 < 0 ? -x0 : 0, xb = x0 + w > SW ? SW - x0 : w;
        int edge = y < rad || y >= h - rad;
        uint32_t *row;
        if (py < 0 || py >= SH) continue;
        row = canvas + (size_t)py * SW + x0;
        if (edge)
        {
            for (int x = xa; x < xb && x < rad; x++) row[x] = blend(row[x], c, rr_cover(x, y, w, h, rad) * alpha / 255);
            for (int x = w - rad < xa ? xa : w - rad; x < xb; x++) row[x] = blend(row[x], c, rr_cover(x, y, w, h, rad) * alpha / 255);
            if (xa < rad) xa = rad;
            if (xb > w - rad) xb = w - rad;
        }
        if (alpha >= 255) for (int x = xa; x < xb; x++) row[x] = c;
        else for (int x = xa; x < xb; x++) row[x] = blend(row[x], c, alpha);
    }
}

/* Signed distance to a rounded rectangle's edge: below zero inside. */
static inline float rr_dist(float px, float py, float hw, float hh, float rad)
{
    float qx = fabs2(px) - hw + rad, qy = fabs2(py) - hh + rad, ox = fmax2(qx, 0), oy = fmax2(qy, 0);
    return (ox > 0 && oy > 0 ? root(ox * ox + oy * oy) : fmax2(ox, oy)) + fmin2(fmax2(qx, qy), 0) - rad;
}

/* An outline t pixels thick, just inside the edge. star < 0: even; otherwise a bright point travels round it (turns). */
static void outline(float x0, float y0, float w, float h, float rad, float t, uint32_t c, int alpha, float star)
{
    const float hw = w / 2, hh = h / 2, cx = x0 + hw, cy = y0 + hh;
    const int ya = (int)y0 - 1, yb = (int)(y0 + h) + 1, xa = (int)x0 - 1, xb = (int)(x0 + w) + 1, skip = (int)(rad > t ? rad : t) + 2;
    star -= (float)(int)star;
    for (int y = ya < 0 ? 0 : ya; y <= yb && y < SH; y++)
    {
        float py = (float)y + 0.5f - cy;
        int thin = y > ya + skip && y < yb - skip, flat = y > ya + (int)t + 4 && y < yb - (int)t - 4;
        for (int x = xa < 0 ? 0 : xa; x <= xb && x < SW; x++)
        {
            float px, a;
            if (thin && x > xa + (int)t + 3 && x < xb - (int)t - 3) x = xb - (int)t - 3;
            else if (flat && x > xa + skip && x < xb - skip) x = xb - skip;
            px = (float)x + 0.5f - cx;
            a = clamp01(t / 2 + 0.5f - fabs2(rr_dist(px, py, hw, hh, rad) + t / 2)) * (float)alpha;
            if (a < 1) continue;
            if (star < 0) canvas[y * SW + x] = blend(canvas[y * SW + x], c, (int)a);
            else
            {
                float dx = px / hw, dy = py / hh, ax = fabs2(dx), ay = fabs2(dy), pos, d;
                pos = ax > ay ? (dx > 0 ? 0.125f + dy * 0.125f : 0.625f - dy * 0.125f) : (dy > 0 ? 0.375f - dx * 0.125f : 0.875f + dx * 0.125f);
                d = pos - star; d -= (float)(int)d; if (d < 0) d += 1;
                d = fmin2(d, 1 - d);
                d = d < 0.24f ? smooth(1 - d / 0.24f) : 0;
                canvas[y * SW + x] = blend(canvas[y * SW + x], blend(c, C_TEXT, 90 + (int)(165 * d)), (int)(a * (0.55f + 0.45f * d)));
            }
        }
    }
}

static void ring_rr(int x0, int y0, int w, int h, int rad, int t, uint32_t c, int alpha)
{
    outline((float)x0, (float)y0, (float)w, (float)h, (float)rad, (float)t, c, alpha, -1);
}

/* Draws a picture at a fractional place and size, with exact edges: growing cards don't wobble. */
static void blit_f(const Image *img, float x0, float y0, float size, float rad, int alpha)
{
    const float half = size / 2, cx = x0 + half, cy = y0 + half, step = (float)img->w / size;
    const int ya = (int)y0, yb = (int)(y0 + size) + 1, xa = (int)x0, xb = (int)(x0 + size) + 1, in = (int)rad + 2;
    const int lim = ((img->w - 1) << 16) - 1, ds = (int)(step * 65536);
    for (int y = ya < 0 ? 0 : ya; y < yb && y < SH; y++)
    {
        int sy = (int)(((float)y + 0.5f - y0) * step * 65536) - 32768, solid = y > ya + in && y < yb - in, sx;
        sy = sy < 0 ? 0 : sy > lim ? lim : sy;
        sx = (int)(((float)xa + 0.5f - x0) * step * 65536) - 32768;
        for (int x = xa; x < xb && x < SW; x++, sx += ds)
        {
            int a = alpha, ux = sx < 0 ? 0 : sx > lim ? lim : sx;
            uint32_t c;
            if (x < 0) continue;
            if (!solid || x < xa + 2 || x > xb - 3)
            {
                a = (int)(clamp01(0.5f - rr_dist((float)x + 0.5f - cx, (float)y + 0.5f - cy, half, half, rad)) * (float)alpha);
                if (a <= 0) continue;
            }
            c = image_sample(img, ux, sy);
            canvas[y * SW + x] = a >= 255 ? c : blend(canvas[y * SW + x], c, a);
        }
    }
}

/* Soft light (or, with a black colour, shadow) around a rounded card. The card itself is drawn over it. */
static void glow_rr(int x0, int y0, int w, int h, int rad, int reach, uint32_t c, int alpha, int inside)
{
    int shadow = !(c & 0xFFFFFF);
    for (int y = -reach; y < h + reach; y++)
    {
        int py = y0 + y, dy = y < rad ? rad - y : y >= h - rad ? y - (h - rad) + 1 : 0;
        if (py < 0 || py >= SH) continue;
        for (int x = -reach; x < w + reach; x++)
        {
            int px = x0 + x, dx = x < rad ? rad - x : x >= w - rad ? x - (w - rad) + 1 : 0, a;
            float d;
            if (!inside && !dy && x == 0) { x = w - 1; continue; }
            if (px < 0 || px >= SW) continue;
            if (dx && dy) d = root((float)(dx * dx + dy * dy)) - (float)rad;
            else d = (float)((dx > dy ? dx : dy) - rad);
            if ((!inside && d < -2) || d >= (float)reach) continue;
            d = 1 - (d < 0 ? 0 : d) / (float)reach;
            a = (int)((float)alpha * d * d * d);
            if (a > 0) canvas[py * SW + px] = shadow ? blend(canvas[py * SW + px], c, a) : add_light(canvas[py * SW + px], c, a);
        }
    }
}

/* Draws img scaled to w x h with rounded corners. */
static void blit_rr(const Image *img, int x0, int y0, int w, int h, int rad, int alpha)
{
    int sx = (img->w << 16) / w, sy = (img->h << 16) / h;
    for (int y = 0; y < h; y++)
    {
        int py = y0 + y, edge = y < rad || y >= h - rad;
        if (py < 0 || py >= SH) continue;
        for (int x = 0; x < w; x++)
        {
            int px = x0 + x, a = alpha;
            if (px < 0 || px >= SW) continue;
            if (edge && (x < rad || x >= w - rad)) a = rr_cover(x, y, w, h, rad) * alpha / 255;
            if (a)
            {
                uint32_t c = image_sample(img, x * sx, y * sy);
                canvas[py * SW + px] = a >= 255 ? c : blend(canvas[py * SW + px], c, a);
            }
        }
    }
}

/* A tile already scaled to its drawn size: whole rows are copied, only the corners are blended. */
static void blit_tile(const uint32_t *t, int size, int x0, int y0, int rad)
{
    for (int y = 0; y < size; y++)
    {
        int py = y0 + y, edge = y < rad || y >= size - rad, xa = x0 < 0 ? -x0 : 0, xb = x0 + size > SW ? SW - x0 : size;
        uint32_t *row;
        if (py < 0 || py >= SH || xa >= xb) continue;
        row = canvas + (size_t)py * SW + x0;
        if (!edge) { memcpy(row + xa, t + (size_t)y * size + xa, (size_t)(xb - xa) * 4); continue; }
        for (int x = xa; x < xb; x++)
        {
            int a = x < rad || x >= size - rad ? rr_cover(x, y, size, size, rad) : 255;
            if (a) row[x] = blend(row[x], t[(size_t)y * size + x], a);
        }
    }
}

/* Glare: a band of light crossing a card once, when it gains focus. t is 0..1. */
static void glare(int x0, int y0, int size, int rad, float t)
{
    int band = size / 4, at = (int)(t * (float)(size * 2 + band * 2)) - band;
    for (int y = 0; y < size; y++)
    {
        int py = y0 + y, mid = at - y, xa = mid - band, xb = mid + band;
        if (py < 0 || py >= SH) continue;
        if (xa < 0) xa = 0;
        if (xb > size) xb = size;
        for (int x = xa; x < xb; x++)
        {
            int px = x0 + x, d = x - mid, k;
            if (px < 0 || px >= SW) continue;
            if (d < 0) d = -d;
            k = 70 * (band - d) / band;
            if ((y < rad || y >= size - rad) && (x < rad || x >= size - rad)) k = k * rr_cover(x, y, size, size, rad) / 255;
            if (k > 0) canvas[py * SW + px] = add_light(canvas[py * SW + px], 0xFFFFFFFFu, k);
        }
    }
}

#include "hourglass.h"

/* ---- aurora background ------------------------------------------------------ */
#define GX 61
#define GY 31
#define QW (SW / 4)
#define QH (SH / 4)

/* A few coloured lights drifting over near-black. Worked out on a coarse grid, smoothed up to a quarter of the
 * screen with dithering (so the dark gradients don't band), then widened: cheap enough for every frame. */
static float stage_light;      /* light behind the featured card, 0..1 */
static uint32_t stage_col;
#define STAGE_X 1060
#define STAGE_Y 196
#define STAGE_S 424

static int16_t grid[GY][GX][3];
static uint8_t noise[4096];
static uint32_t seed = 1;

static void aurora_rows(int from, int to)
{
    uint32_t line[SW];
    for (int qy = from; qy < to; qy++)
    {
        int gy = qy * (GY - 1) / QH, fy = qy * (GY - 1) * 256 / QH - gy * 256;
        uint32_t *o = line;
        const uint8_t *nz = noise + ((seed >> 8) + (uint32_t)qy * 577u) % (4096 - QW);
        for (int gx = 0; gx < GX - 1; gx++)
        {
            int c[3], s[3];
            for (int k = 0; k < 3; k++)
            {
                int a = grid[gy][gx][k] * (256 - fy) + grid[gy + 1][gx][k] * fy;
                int z = grid[gy][gx + 1][k] * (256 - fy) + grid[gy + 1][gx + 1][k] * fy;
                c[k] = a; s[k] = (z - a) / (QW / (GX - 1));
            }
            for (int i = 0; i < QW / (GX - 1); i++)
            {
                int d = *nz++ << 8;
                uint32_t p = rgb((c[0] + d) >> 12, (c[1] + d) >> 12, (c[2] + d) >> 12);
                o[0] = o[1] = o[2] = o[3] = p; o += 4;
                c[0] += s[0]; c[1] += s[1]; c[2] += s[2];
            }
        }
        for (int i = 0; i < 4; i++) memcpy(canvas + (size_t)(qy * 4 + i) * SW, line, SW * 4);
    }
}

static void aurora(uint32_t c1, uint32_t c2, float time, int strength)
{
    if (!noise[1]) for (int i = 0; i < 4096; i++) { seed = seed * 1664525u + 1013904223u; noise[i] = (uint8_t)(seed >> 28) | (i == 1); }
    seed = seed * 1664525u + 1013904223u;
    const float bx[3] = { 0.80f + 0.07f * wave(time * 0.031f), 0.28f + 0.10f * wave(time * 0.023f + 0.3f), 0.58f + 0.14f * wave(time * 0.017f + 0.6f) };
    const float by[3] = { 0.16f + 0.09f * wave(time * 0.027f + 0.2f), 0.05f + 0.07f * wave(time * 0.037f + 0.5f), 0.66f + 0.10f * wave(time * 0.021f + 0.1f) };
    const float br[3] = { 0.62f, 0.52f, 0.46f }, bs[3] = { 0.46f, 0.30f, 0.20f };
    const uint32_t bc[3] = { c1, c2, c1 };

    for (int y = 0; y < GY; y++)
        for (int x = 0; x < GX; x++)
        {
            float u = (float)x / (GX - 1), v = (float)y / (GY - 1), r = 11, g = 12, b = 17;
            float dark = 1 - 0.45f * smooth((v - 0.55f) / 0.45f);
            for (int i = 0; i < 3; i++)
            {
                float dx = (u - bx[i]) * 1.25f, dy = (v - by[i]) * 0.9f, k = 1 - (dx * dx + dy * dy) / (br[i] * br[i]);
                if (k <= 0) continue;
                k = k * k * bs[i] * dark * (float)strength / 100;
                r += (float)R(bc[i]) * k; g += (float)G(bc[i]) * k; b += (float)B(bc[i]) * k;
            }
            for (int i = 0; i < 2; i++)      /* two ribbons of light bending across the screen */
            {
                float mid = i ? 0.20f + 0.16f * wave(u * 0.42f + time * 0.020f) + 0.05f * wave(u * 1.1f - time * 0.031f)
                              : 0.52f + 0.22f * wave(u * 0.36f + 0.4f - time * 0.016f) - 0.20f * u;
                float d = fabs2(v - mid) / (i ? 0.085f : 0.13f), k = d < 1 ? (1 - d * d) * (1 - d * d) : 0;
                const uint32_t rc = i ? c2 : c1;
                k *= (i ? 0.20f : 0.17f) * (0.35f + 0.65f * u) * dark * (float)strength / 100;
                r += (float)R(rc) * k; g += (float)G(rc) * k; b += (float)B(rc) * k;
            }
            if (stage_light > 0)
            {
                float px = u * SW, py = v * SH, dx = fmax2(0, fmax2(STAGE_X + 40 - px, px - (STAGE_X + STAGE_S - 40)));
                float dy = fmax2(0, fmax2(STAGE_Y + 40 - py, py - (STAGE_Y + STAGE_S - 40))), d = root(dx * dx + dy * dy) / 260, k;
                if (d < 1)
                {
                    k = (1 - d) * (1 - d) * 0.50f * stage_light;
                    r += (float)R(stage_col) * k; g += (float)G(stage_col) * k; b += (float)B(stage_col) * k;
                }
            }
            grid[y][x][0] = (int16_t)(fmin2(r, 250) * 16); grid[y][x][1] = (int16_t)(fmin2(g, 250) * 16); grid[y][x][2] = (int16_t)(fmin2(b, 250) * 16);
        }
    bands(aurora_rows, QH);
}

/* ---- text ------------------------------------------------------------------ */
static inline int glyph_step(const LFont *f, int i, unsigned char next)
{
    return f->g[i].adv + (next >= 32 && next < 127 ? f->kern[i * 95 + next - 32] : 0);
}

static int text_width(const LFont *f, const char *s)
{
    int w = 0;
    for (; *s; s++) w += glyph_step(f, lfont_index((unsigned char)*s), (unsigned char)s[1]);
    return (w + 63) >> 6;
}

/* One letter with its baseline at y256 (1/256 pixel), so slow movement stays smooth. */
static void glyph(const LFont *f, int x, int y256, int i, uint32_t c, int alpha)
{
    const LGlyph *g = &f->g[i];
    int yi = y256 >> 8, k = y256 & 255, rows = g->h + (k ? 1 : 0);
    for (int gy = 0; gy < rows; gy++)
    {
        int py = yi + g->yoff + gy;
        const unsigned char *row = f->atlas + (size_t)(g->y + gy) * f->atlas_w + g->x, *up = row - f->atlas_w;
        if (py < 0 || py >= SH) continue;
        for (int gx = 0; gx < g->w; gx++)
        {
            int px = x + g->xoff + gx, a;
            if (px < 0 || px >= SW) continue;
            a = !k ? row[gx] : ((gy < g->h ? row[gx] : 0) * (256 - k) + (gy ? up[gx] : 0) * k) >> 8;
            a = a * alpha / 255;
            if (a) canvas[py * SW + px] = blend(canvas[py * SW + px], c, a);
        }
    }
}

/* Draws s with its baseline at y; returns the x after the last letter. */
static int text(const LFont *f, int x, int y, const char *s, uint32_t c, int alpha)
{
    int pen = x * 64;
    for (; *s; s++)
    {
        int i = lfont_index((unsigned char)*s);
        glyph(f, (pen + 32) >> 6, y * 256, i, c, alpha);
        pen += glyph_step(f, i, (unsigned char)s[1]);
    }
    return (pen + 63) >> 6;
}

/* The baseline that centres capital letters on cy. */
static inline int base(const LFont *f, int cy) { return cy + f->cap / 2; }

static int text_fit(const LFont *f, int x, int y, const char *s, int max_w, uint32_t c)
{
    char out[256];
    snprintf(out, sizeof(out), "%s", s);
    if (text_width(f, out) > max_w)
        for (size_t n = strlen(out); n > 0; )
        {
            char tmp[300];
            out[--n] = 0;
            while (n && out[n - 1] == ' ') out[--n] = 0;
            snprintf(tmp, sizeof(tmp), "%s...", out);
            if (text_width(f, tmp) <= max_w) { snprintf(out, sizeof(out), "%s", tmp); break; }
        }
    return text(f, x, y, out, c, 255);
}

/* Word-wraps s into lines no wider than max_w; returns the y after the last line. */
static int text_wrap(const LFont *f, int x, int y, int line_h, const char *s, int max_w, uint32_t c)
{
    char line[400] = "", word[128], test[400];
    const char *p = s;
    for (;;)
    {
        size_t n = 0;
        while (*p == ' ') p++;
        while (*p && *p != ' ' && n < sizeof(word) - 1) word[n++] = *p++;
        word[n] = 0;
        if (!n) break;
        snprintf(test, sizeof(test), "%s%s%s", line, line[0] ? " " : "", word);
        if (line[0] && text_width(f, test) > max_w)
        {
            text(f, x, y, line, c, 255);
            y += line_h;
            snprintf(line, sizeof(line), "%s", word);
        }
        else snprintf(line, sizeof(line), "%s", test);
    }
    if (line[0]) { text(f, x, y, line, c, 255); y += line_h; }
    return y;
}


/* ---- library --------------------------------------------------------------- */
#define MAX_GAMES 128
#define MAX_LIST 16
#define COVER 384
#define CARD 240
#define PLATE COVER
#define ICON 256
#define MINI 168
#define RAD 22
#define MAX_LOADED 26      /* covers kept in memory */

enum { ST_OK, ST_NO_EXE, ST_32BIT };

typedef struct
{
    char id[128], name[96], info[96], exe[256];
    char args[MAX_LIST][160];
    char envs[MAX_LIST][200];
    int nargs, nenvs, recent, steam, hidden, found, state, risky;
    /* launch modes: "mode=Label" starts one; arg=/env= lines after it belong to it */
#define MAX_MODES 4
#define MODE_LIST 6
    char mode_name[MAX_MODES][48];
    char mode_args[MAX_MODES][MODE_LIST][160];
    char mode_envs[MAX_MODES][MODE_LIST][200];
    int mode_nargs[MAX_MODES], mode_nenvs[MAX_MODES], nmodes;
    uint32_t color, color2;
    int has_color, art_tried;
    long used;             /* frame the cover was last drawn */
    Image cover, plate, icon;   /* finished picture; the same without its logo; the logo alone (premultiplied) */
    int icon_at, icon_size;     /* where the logo sits on the cover */
    uint32_t *card, *mini; /* CARD x CARD and MINI x MINI, ready to copy */
} Game;

/* A folder without pcps4.txt that is still being looked at. */
enum { W_COPYING, W_READY, W_NO_EXE, W_32BIT };
typedef struct { char id[128]; uint64_t bytes; int entries, state, same; uint64_t next; } Watch;
#define MAX_WATCH 32

static Game *games;
static int ngames, nskipped;
static Watch watch[MAX_WATCH];
static int nwatch, loose_files;
static int opt_motion = 1, opt_hidden, opt_intro = 1, opt_tint = 1, opt_sound = 1;
static long frame_no;

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
}

static const uint32_t palette[] = { 0x2e7d6b, 0x3a5ba0, 0x8a3b5c, 0x9a6a2a, 0x4b4f9c, 0x2f7f9a, 0x7a4aa0, 0x6b7a2e };

/* Where a game's exe= is on the console ("Z:\data\x" and "/data/x" are the same file). */
static void host_path(char *out, size_t cap, const char *exe)
{
    if ((exe[0] == 'Z' || exe[0] == 'z') && exe[1] == ':') snprintf(out, cap, "%s", exe + 2);
    else if ((exe[0] == 'C' || exe[0] == 'c') && exe[1] == ':') snprintf(out, cap, "/data/wine/drive_c%s", exe + 2);
    else snprintf(out, cap, "%s", exe);
    for (; *out; out++) if (*out == '\\') *out = '/';
}

static int valid_id(const char *id)
{
    size_t n = strlen(id);
    if (!n || n >= sizeof(games[0].id) || id[0] == '.') return 0;
    for (; *id; id++) if ((unsigned char)*id < 32 || *id == '/' || *id == '\\') return 0;
    return 1;
}

static int cached_exe(const char *id, char *exe, size_t cap)
{
    char path[384];
    PeInfo pi;
    FILE *f;
    int ok;
    snprintf(path, sizeof(path), "%s/%s.txt", CACHE_DIR, id);
    if (!(f = fopen(path, "r"))) return 0;
    ok = fgets(exe, (int)cap, f) != NULL;
    fclose(f);
    if (!ok) return 0;
    trim(exe);
    snprintf(path, sizeof(path), "%s/%s/", LIB_DIR, id);
    if (strncmp(exe, path, strlen(path)) || strstr(exe, "/../")) return 0;
    pe_inspect(exe, &pi);
    return pi.kind == PE_OK;
}

static void remember_exe(const char *id, const char *exe)
{
    char path[384];
    FILE *f;
    mkdir(CACHE_DIR, 0777);
    snprintf(path, sizeof(path), "%s/%s.txt", CACHE_DIR, id);
    if ((f = fopen(path, "w"))) { fprintf(f, "%s\n", exe); fclose(f); }
}

static Watch *find_watch(const char *id)
{
    for (int i = 0; i < nwatch; i++) if (!strcmp(watch[i].id, id)) return &watch[i];
    return NULL;
}

/* "PCPS4_MULTIPROCESS=1", however it is spaced: any value but 0 or nothing turns several processes on. */
static int risky_line(const char *line)
{
    const char *key = "PCPS4_MULTIPROCESS";
    size_t n = strlen(key);
    while (*line == ' ' || *line == '\t') line++;
    if (strncmp(line, key, n)) return 0;
    line += n;
    while (*line == ' ' || *line == '\t') line++;
    if (*line++ != '=') return 0;
    while (*line == ' ' || *line == '\t') line++;
    return *line && *line != '0' && *line != '\r' && *line != '\n';
}

/* Looks at everything that would be written for this launch: the shared settings, the game's own, and its run mode's.
 * mode -1: none chosen. mode < -1: any of them (what the tile shows). */
static int is_risky(const Game *g, int mode)
{
    char line[512];
    int risky = 0;
    FILE *f = fopen(PCPS4_ROOT "/env_common.txt", "r");
    if (f) { while (!risky && fgets(line, sizeof(line), f)) risky = risky_line(line); fclose(f); }
    for (int i = 0; !risky && i < g->nenvs; i++) risky = risky_line(g->envs[i]);
    for (int m = 0; m < g->nmodes; m++)
        if (mode < -1 || m == mode)
            for (int i = 0; !risky && i < g->mode_nenvs[m]; i++) risky = risky_line(g->mode_envs[m][i]);
    return risky;
}

static int by_recent(const void *a, const void *b)
{
    const Game *x = a, *y = b;
    if (x->recent != y->recent) return x->recent - y->recent;
    return strcasecmp(x->name, y->name);
}

static void load_game(const char *id)
{
    char path[512], line[512];
    struct stat st;
    FILE *f;
    Game *g;

    snprintf(path, sizeof(path), "%s/%s", LIB_DIR, id);
    if (stat(path, &st)) return;
    if (!S_ISDIR(st.st_mode)) { loose_files++; return; }
    if (ngames >= MAX_GAMES) { nskipped++; return; }
    g = &games[ngames];
    memset(g, 0, sizeof(*g));
    snprintf(g->id, sizeof(g->id), "%s", id);
    pretty_name(g->name, sizeof(g->name), id);
    g->color = palette[ngames % (sizeof(palette) / sizeof(palette[0]))] | 0xFF000000u;
    g->recent = 1 << 20;
    snprintf(path, sizeof(path), "%s/%s/pcps4.txt", LIB_DIR, id);
    if ((f = fopen(path, "r")))
    {
        while (fgets(line, sizeof(line), f))
        {
            char *eq = strchr(line, '=');
            trim(line);
            if (line[0] == '#' || !eq) continue;
            *eq++ = 0;
            if (!strcmp(line, "name")) { if (*eq) snprintf(g->name, sizeof(g->name), "%s", eq); }
            else if (!strcmp(line, "info")) snprintf(g->info, sizeof(g->info), "%s", eq);
            else if (!strcmp(line, "exe")) snprintf(g->exe, sizeof(g->exe), "%s", eq);
            else if (!strcmp(line, "hidden")) g->hidden = atoi(eq);
            else if (!strcmp(line, "mode") && g->nmodes < MAX_MODES) snprintf(g->mode_name[g->nmodes++], sizeof(g->mode_name[0]), "%s", eq);
            else if (!strcmp(line, "arg") && g->nmodes)
            {
                int m = g->nmodes - 1;
                if (g->mode_nargs[m] < MODE_LIST) snprintf(g->mode_args[m][g->mode_nargs[m]++], sizeof(g->mode_args[0][0]), "%s", eq);
            }
            else if (!strcmp(line, "env") && g->nmodes)
            {
                int m = g->nmodes - 1;
                if (g->mode_nenvs[m] < MODE_LIST) snprintf(g->mode_envs[m][g->mode_nenvs[m]++], sizeof(g->mode_envs[0][0]), "%s", eq);
            }
            else if (!strcmp(line, "arg") && g->nargs < MAX_LIST) snprintf(g->args[g->nargs++], sizeof(g->args[0]), "%s", eq);
            else if (!strcmp(line, "env") && g->nenvs < MAX_LIST) snprintf(g->envs[g->nenvs++], sizeof(g->envs[0]), "%s", eq);
            else if (!strcmp(line, "color")) { g->color = 0xFF000000u | ((uint32_t)strtoul(eq, NULL, 16) & 0xFFFFFF); g->has_color = 1; }
        }
        fclose(f);
    }
    if (g->hidden && !opt_hidden) return;
    if (!g->exe[0])
    {
        Watch *w;
        if (cached_exe(id, g->exe, sizeof(g->exe))) g->found = 1;
        else
        {
            if (!find_watch(id) && nwatch < MAX_WATCH)
            {
                w = &watch[nwatch++];
                memset(w, 0, sizeof(*w));
                snprintf(w->id, sizeof(w->id), "%s", id);
            }
            return;
        }
    }
    else
    {
        host_path(path, sizeof(path), g->exe);
        if (!(f = fopen(path, "rb"))) g->state = ST_NO_EXE;
        else fclose(f);
    }
    g->risky = is_risky(g, -2);
    ngames++;
}

#include "steam_tiles.h"

static void free_art(Game *g)
{
    free(g->cover.px);
    free(g->card);
    free(g->mini);
    free(g->plate.px);
    free(g->icon.px);
    g->cover.px = g->plate.px = g->icon.px = NULL;
    g->card = g->mini = NULL;
}

static void free_library(void)
{
    for (int i = 0; i < ngames; i++) free_art(&games[i]);
    ngames = 0;
}

static uint32_t lib_hash;
static int lib_gen;        /* counts scans */

/* Changes whenever a folder is added, removed or renamed. */
static uint32_t library_hash(void)
{
    uint32_t sum = 0;
    DIR *d = opendir(LIB_DIR);
    struct dirent *e;
    if (!d) return 0;
    while ((e = readdir(d)))
    {
        uint32_t h = 2166136261u;
        if (e->d_name[0] == '.') continue;
        for (const char *p = e->d_name; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
        sum += h | 1;
    }
    closedir(d);
    return sum;
}

static void scan_library(void)
{
    DIR *d;
    struct dirent *e;
    FILE *f;
    char line[160], path[384];
    int rank = 0;

    free_library();
    nskipped = loose_files = 0;
    lib_hash = library_hash();
    lib_gen++;
    for (int i = 0; i < nwatch; i++)
    {
        struct stat st;
        snprintf(path, sizeof(path), "%s/%s", LIB_DIR, watch[i].id);
        if (stat(path, &st)) { watch[i] = watch[--nwatch]; i--; }
    }
    if ((d = opendir(LIB_DIR)))
    {
        while ((e = readdir(d)))
            if (valid_id(e->d_name)) load_game(e->d_name);
        closedir(d);
    }
    scan_steam_tiles();
    if ((f = fopen(PCPS4_ROOT "/recent.txt", "r")))
    {
        while (fgets(line, sizeof(line), f))
        {
            trim(line);
            for (int i = 0; i < ngames; i++)
                if (!strcmp(games[i].id, line) && games[i].recent > rank) games[i].recent = rank;
            rank++;
        }
        fclose(f);
    }
    qsort(games, (size_t)ngames, sizeof(Game), by_recent);
    if (nskipped) llog("%ld games over the limit of %ld were not listed", nskipped, MAX_GAMES);
}

/* Looks at one waiting folder. Returns the id of a game that just became ready. */
static const char *poll_watch(uint64_t now)
{
    static Detect d;
    static int turn;
    for (int tries = 0; tries < nwatch; tries++)
    {
        Watch *w = &watch[turn++ % nwatch];
        char path[384];
        uint64_t took;
        if (w->state == W_READY || now < w->next) continue;
        snprintf(path, sizeof(path), "%s/%s", LIB_DIR, w->id);
        detect_game(&d, w->id, path);
        took = sceKernelGetProcessTime() - now;
        w->same = d.entries == w->entries && d.bytes == w->bytes ? w->same + 1 : 0;
        w->entries = d.entries;
        w->bytes = d.bytes;
        /* big folders are looked at less often, so the screen never stutters for long */
        w->next = now + (took * 10 > 2000000 ? took * 10 : 2000000);
        if (w->same < 1 || d.partial || !d.entries) { w->state = W_COPYING; return NULL; }
        if (!d.exe[0]) { w->state = W_NO_EXE; return NULL; }
        if (d.kind != PE_OK) { w->state = W_32BIT; return NULL; }
        remember_exe(w->id, d.exe);
        w->state = W_READY;
        return w->id;
    }
    return NULL;
}

static void remember_played(const Game *g)
{
    static char ids[MAX_GAMES][128];
    char line[160];
    int n = 0;
    FILE *f = fopen(PCPS4_ROOT "/recent.txt", "r");
    if (f)
    {
        while (n < MAX_GAMES - 1 && fgets(line, sizeof(line), f))
        {
            trim(line);
            if (line[0] && strcmp(line, g->id)) snprintf(ids[n++], sizeof(ids[0]), "%.127s", line);
        }
        fclose(f);
    }
    if (!(f = fopen(PCPS4_ROOT "/recent.txt", "w"))) return;
    fprintf(f, "%s\n", g->id);
    for (int i = 0; i < n; i++) fprintf(f, "%s\n", ids[i]);
    fclose(f);
}

static void load_config(void)
{
    char line[64];
    FILE *f = fopen(CFG_FILE, "r");
    if (!f) return;
    while (fgets(line, sizeof(line), f))
    {
        if (!strncmp(line, "motion=", 7)) opt_motion = atoi(line + 7) != 0;
        if (!strncmp(line, "show_hidden=", 12)) opt_hidden = atoi(line + 12) != 0;
        if (!strncmp(line, "intro=", 6)) opt_intro = atoi(line + 6) != 0;
        if (!strncmp(line, "tint=", 5)) opt_tint = atoi(line + 5) != 0;
        if (!strncmp(line, "sound=", 6)) opt_sound = atoi(line + 6) != 0;
    }
    fclose(f);
}

static void save_config(void)
{
    FILE *f = fopen(CFG_FILE, "w");
    if (f) { fprintf(f, "motion=%d\nshow_hidden=%d\nintro=%d\ntint=%d\nsound=%d\n", opt_motion, opt_hidden, opt_intro, opt_tint, opt_sound); fclose(f); }
}

/* ---- artwork --------------------------------------------------------------- */
/* The two strongest colours of some art; keeps the game's own colour when the art is grey. */
static void art_colours(Game *g, const Rgba *im)
{
    static const int hue_steps = 12;
    float w[12] = { 0 }, c[12][3] = { { 0 } };
    int best = -1, second = -1;
    int step = im->w * im->h > 40000 ? im->w * im->h / 20000 : 1;
    for (int i = 0; i < im->w * im->h; i += step)
    {
        const uint8_t *p = im->px + (size_t)i * 4;
        int mx = p[0] > p[1] ? p[0] : p[1], mn = p[0] < p[1] ? p[0] : p[1], d, h;
        float k;
        if (p[2] > mx) mx = p[2];
        if (p[2] < mn) mn = p[2];
        d = mx - mn;
        if (p[3] < 128 || d < 40 || mx < 60) continue;
        h = mx == p[0] ? ((p[1] - p[2]) * 60 / d + 360) % 360 : mx == p[1] ? (p[2] - p[0]) * 60 / d + 120 : (p[0] - p[1]) * 60 / d + 240;
        h = (h % 360) * hue_steps / 360;
        k = (float)d * (float)mx / 65025;
        w[h] += k; c[h][0] += (float)p[0] * k; c[h][1] += (float)p[1] * k; c[h][2] += (float)p[2] * k;
    }
    for (int i = 0; i < hue_steps; i++)
    {
        if (w[i] <= 0) continue;
        if (best < 0 || w[i] > w[best]) { second = best; best = i; }
        else if (second < 0 || w[i] > w[second]) second = i;
    }
    if (best >= 0 && !g->has_color) g->color = rgb((int)(c[best][0] / w[best]), (int)(c[best][1] / w[best]), (int)(c[best][2] / w[best]));
    g->color2 = second >= 0 && w[second] > w[best] * 0.12f ? rgb((int)(c[second][0] / w[second]), (int)(c[second][1] / w[second]), (int)(c[second][2] / w[second])) : 0;
}

static inline void rgba_sample(const Rgba *im, float fx, float fy, float out[4])
{
    int x = (int)fx, y = (int)fy, x1, y1;
    float ax = fx - (float)x, ay = fy - (float)y, wsum = 0;
    x1 = x + 1 < im->w ? x + 1 : x; y1 = y + 1 < im->h ? y + 1 : y;
    out[0] = out[1] = out[2] = out[3] = 0;
    {
        const int xs[4] = { x, x1, x, x1 }, ys[4] = { y, y, y1, y1 };
        const float ws[4] = { (1 - ax) * (1 - ay), ax * (1 - ay), (1 - ax) * ay, ax * ay };
        for (int i = 0; i < 4; i++)
        {
            const uint8_t *p = im->px + ((size_t)ys[i] * im->w + xs[i]) * 4;
            float a = ws[i] * (float)p[3] / 255;
            out[0] += (float)p[0] * a; out[1] += (float)p[1] * a; out[2] += (float)p[2] * a; out[3] += a;
            wsum += ws[i];
        }
    }
    if (out[3] > 0) { out[0] /= out[3]; out[1] /= out[3]; out[2] /= out[3]; }
    (void)wsum;
}

/* Averages a box of the source, so large art shrinks cleanly. */
static void rgba_box(const Rgba *im, float x0, float y0, float step, float out[4])
{
    int n = step > 1 ? (int)step + 1 : 1;
    float acc[4] = { 0 };
    if (n > 8) n = 8;
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++)
        {
            float p[4], fx = x0 + step * ((float)i + 0.5f) / (float)n - 0.5f, fy = y0 + step * ((float)j + 0.5f) / (float)n - 0.5f;
            rgba_sample(im, fmax2(0, fmin2(fx, (float)im->w - 1)), fmax2(0, fmin2(fy, (float)im->h - 1)), p);
            acc[0] += p[0] * p[3]; acc[1] += p[1] * p[3]; acc[2] += p[2] * p[3]; acc[3] += p[3];
        }
    out[3] = acc[3] / (float)(n * n);
    for (int k = 0; k < 3; k++) out[k] = acc[3] > 0 ? acc[k] / acc[3] : 0;
}

static void make_cover(Game *g, const Rgba *im, int is_cover)
{
    uint32_t *px = malloc(COVER * COVER * 4), *plate = im && !is_cover ? malloc(PLATE * PLATE * 4) : NULL;
    uint32_t tint = calm(g->color), top = blend(rgb(44, 48, 62), tint, 92), bot = blend(rgb(17, 19, 27), tint, 24);
    int side = im ? (im->w > im->h ? im->w : im->h) : 0, draw;
    float ox, oy, step;
    if (!px) { free(plate); return; }
    if (is_cover && im)
    {
        side = im->w < im->h ? im->w : im->h;
        ox = (float)(im->w - side) / 2; oy = (float)(im->h - side) / 2;
        draw = COVER;
    }
    else
    {
        draw = side >= 128 ? 240 : side >= 64 ? 176 : side * 3 > 128 ? 128 : side * 3;
        ox = im ? -(float)(side - im->w) / 2 : 0; oy = im ? -(float)(side - im->h) / 2 : 0;
    }
    step = draw ? (float)side / (float)draw : 1;
    for (int y = 0; y < COVER; y++)
        for (int x = 0; x < COVER; x++)
        {
            float dx = ((float)x - COVER * 0.5f) / COVER, dy = ((float)y - COVER * 0.46f) / COVER, k = 1 - (dx * dx + dy * dy) * 3.2f;
            uint32_t c = blend(top, bot, y * 255 / COVER), base_c;
            int at = (COVER - draw) / 2, lx = x - at, ly = y - at;
            if (k > 0) c = add_light(c, blend(tint, 0xFFFFFFFF, 60), (int)(k * 40));
            base_c = c;
            if (im && !is_cover && draw)      /* soft shadow where the logo will float */
            {
                float e = rr_dist((float)x + 0.5f - COVER / 2, (float)y + 0.5f - COVER / 2 - 16, (float)draw * 0.40f, (float)draw * 0.40f, (float)draw * 0.2f);
                if (e < 46) base_c = c = blend(c, rgb(0, 0, 0), (int)(86 * smooth(1 - fmax2(e + 20, 0) / 66)));
            }
            if (im && lx >= 0 && ly >= 0 && lx < draw && ly < draw)
            {
                float sx = ox + (float)lx * step, sy = oy + (float)ly * step, p[4];
                if (sx > -step && sy > -step && sx < (float)im->w && sy < (float)im->h)
                {
                    rgba_box(im, sx, sy, step, p);
                    c = blend(c, rgb((int)fmin2(p[0], 255), (int)fmin2(p[1], 255), (int)fmin2(p[2], 255)), (int)(p[3] * 255));
                }
            }
            {   /* a thin line of light along the top edge, as on glass */
                float e = rr_dist((float)x + 0.5f - COVER / 2, (float)y + 0.5f - COVER / 2, COVER / 2, COVER / 2, (float)RAD * COVER / CARD);
                float rim = clamp01(1.4f - fabs2(e + 2.2f)) * (1 - (float)y / COVER);
                if (rim > 0) { c = blend(c, 0xFFFFFFFFu, (int)(rim * 92)); base_c = blend(base_c, 0xFFFFFFFFu, (int)(rim * 92)); }
            }
            px[y * COVER + x] = c;
            if (plate) plate[y * PLATE + x] = base_c;
        }
    g->cover.w = g->cover.h = COVER;
    g->cover.px = px;
    if (plate && draw && (g->icon.px = malloc(ICON * ICON * 4)))
    {
        float st = (float)side / ICON;
        for (int y = 0; y < ICON; y++)
            for (int x = 0; x < ICON; x++)
            {
                float p[4] = { 0 }, sx = ox + (float)x * st, sy = oy + (float)y * st;
                uint32_t a;
                if (x && y && x < ICON - 1 && y < ICON - 1 && sx > -st && sy > -st && sx < (float)im->w && sy < (float)im->h) rgba_box(im, sx, sy, st, p);
                a = (uint32_t)(p[3] * 255);
                g->icon.px[y * ICON + x] = a << 24 | (uint32_t)(fmin2(p[0], 255) * p[3]) << 16 | (uint32_t)(fmin2(p[1], 255) * p[3]) << 8 | (uint32_t)(fmin2(p[2], 255) * p[3]);
            }
        g->icon.w = g->icon.h = ICON;
        g->plate.w = g->plate.h = PLATE;
        g->plate.px = plate;
        g->icon_size = draw;
        g->icon_at = (COVER - draw) / 2;
        plate = NULL;
    }
    free(plate);
}

static uint32_t *make_tile(const Image *im, int size)
{
    uint32_t *t = malloc((size_t)size * size * 4);
    int sx = (im->w << 16) / size, sy = (im->h << 16) / size;
    if (!t) return NULL;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++)
        {
            /* four samples, so shrinking does not shimmer */
            uint32_t p = image_sample(im, x * sx, y * sy), q = image_sample(im, x * sx + sx / 2, y * sy + sy / 2);
            t[y * size + x] = blend(p, q, 128);
        }
    return t;
}

static void make_card(Game *g)
{
    if (!g->cover.px) return;
    g->card = make_tile(&g->cover, CARD);
    g->mini = make_tile(&g->cover, MINI);
}

/* Loads what the game looks like: its own cover, else the logo inside its .exe. */
static void load_art(Game *g)
{
    char path[512];
    Rgba im = { 0 };
    Image raw = { 0 };

    g->art_tried = 1;
    snprintf(path, sizeof(path), "%s/%s/cover.png", LIB_DIR, g->id);
    if (!png_load(path, &im)) { art_colours(g, &im); make_cover(g, &im, 1); }
    else
    {
        snprintf(path, sizeof(path), "%s/%s/cover.rgb", LIB_DIR, g->id);
        if (!image_load(&raw, path))
        {
            if ((im.px = malloc((size_t)raw.w * raw.h * 4)))
            {
                im.w = raw.w; im.h = raw.h;
                for (int i = 0; i < raw.w * raw.h; i++) { uint8_t *q = im.px + (size_t)i * 4; q[0] = (uint8_t)R(raw.px[i]); q[1] = (uint8_t)G(raw.px[i]); q[2] = (uint8_t)B(raw.px[i]); q[3] = 255; }
                art_colours(g, &im);
                make_cover(g, &im, 1);
            }
            free(raw.px);
        }
        else
        {
            host_path(path, sizeof(path), g->exe);
            if (!exe_icon(path, &im)) { art_colours(g, &im); make_cover(g, &im, 0); }
        }
    }
    free(im.px);
    make_card(g);
}

/* Called for every card drawn: at most one cover is decoded per frame, and the oldest is dropped. */
static int art_budget;
static void want_art(Game *g)
{
    g->used = frame_no;
    if (g->cover.px || g->art_tried || art_budget <= 0) return;
    art_budget--;
    load_art(g);
    {
        int loaded = 0, oldest = -1;
        for (int i = 0; i < ngames; i++)
            if (games[i].cover.px)
            {
                loaded++;
                if (games[i].used < frame_no && (oldest < 0 || games[i].used < games[oldest].used)) oldest = i;
            }
        if (loaded > MAX_LOADED && oldest >= 0) { free_art(&games[oldest]); games[oldest].art_tried = 0; }
    }
}

/* ---- sound ------------------------------------------------------------------- */
#include "launcher_sounds.h"
#define VOICES 10
#define GRAIN 256            /* frames handed to the console at a time: 5 ms */
#define SOUND_RATE 48000

typedef struct { const Sound *s; int at, left, right, fade, age; } Voice;   /* left, right: gain of 256; fade: frames left, 0 = none */
static struct
{
    pthread_mutex_t m;
    pthread_t th;
    Voice v[VOICES];
    int port, on, stop, count, ready;
    int32_t (*output)(int32_t, const void *);
    int32_t (*close)(int32_t);
} snd;

/* Adds every playing sound into n stereo frames. Called with the lock held. */
static void sound_mix(int16_t *out, int n)
{
    int32_t mix[GRAIN * 2];
    memset(mix, 0, (size_t)n * 8);
    for (int i = 0; i < VOICES; i++)
    {
        Voice *v = &snd.v[i];
        if (!v->s) continue;
        for (int k = 0; k < n; k++)
        {
            int l, r, g = 256;
            if (v->at >= v->s->frames) { v->s = NULL; break; }
            if (v->fade) { g = v->fade * 256 / 4800; if (g > 256) g = 256; if (!--v->fade) { v->s = NULL; break; } }
            if (v->s->stereo) { l = v->s->pcm[v->at * 2]; r = v->s->pcm[v->at * 2 + 1]; }
            else l = r = v->s->pcm[v->at];
            mix[k * 2] += l * v->left / 256 * g / 256;
            mix[k * 2 + 1] += r * v->right / 256 * g / 256;
            v->at++;
        }
    }
    for (int k = 0; k < n * 2; k++)
    {
        int32_t x = mix[k];
        /* soft above three quarters of full scale, so sounds on top of each other never crackle */
        if (x > 24576) x = 24576 + (x - 24576) * 8191 / (x - 24576 + 8191);
        else if (x < -24576) x = -24576 - (-x - 24576) * 8191 / (-x - 24576 + 8191);
        out[k] = (int16_t)x;
    }
}

/* pan -100..100, gain in percent */
static void sound_play(int id, int pan, int gain)
{
    int slot = 0;
    if (!snd.on || !opt_sound || id < 0 || id >= NSOUNDS) return;
    pthread_mutex_lock(&snd.m);
    for (int i = 0; i < VOICES; i++)
    {
        if (!snd.v[i].s) { slot = i; break; }
        if (snd.v[i].age < snd.v[slot].age) slot = i;        /* all busy: the oldest makes way */
    }
    snd.v[slot].s = &sounds[id];
    snd.v[slot].at = snd.v[slot].fade = 0;
    snd.v[slot].left = gain * 256 / 100 * (pan > 0 ? 100 - pan * 6 / 10 : 100) / 100;
    snd.v[slot].right = gain * 256 / 100 * (pan < 0 ? 100 + pan * 6 / 10 : 100) / 100;
    snd.v[slot].age = ++snd.count;
    pthread_mutex_unlock(&snd.m);
}

static void sound_fade(int id)      /* id < 0: everything */
{
    if (!snd.on) return;
    pthread_mutex_lock(&snd.m);
    for (int i = 0; i < VOICES; i++) if (snd.v[i].s && !snd.v[i].fade && (id < 0 || snd.v[i].s == &sounds[id])) snd.v[i].fade = 4800;
    pthread_mutex_unlock(&snd.m);
}

/* Moving between games: one of three clicks, placed where the game is on the screen. */
static void sound_move(int pan)
{
    static int turn;
    sound_play(SND_MOVE1 + turn++ % 3, pan, 100);
}

static void *sound_thread(void *arg)
{
    static int16_t out[GRAIN * 2] __attribute__((aligned(64)));
    int bad = 0;
    (void)arg;
    for (;;)
    {
        int stop;
        pthread_mutex_lock(&snd.m);
        stop = snd.stop;
        sound_mix(out, GRAIN);
        pthread_mutex_unlock(&snd.m);
        if (stop) break;
        if (snd.output(snd.port, out) < 0)      /* waits until the console has taken it: this is the clock */
        {
            if (++bad > 200) break;
            sceKernelUsleep(5000);
        }
        else bad = 0;
    }
    return NULL;
}

/* The port is opened like the game audio driver's and loaded on demand; without it the launcher is simply silent. */
static void sound_start(void)
{
    int32_t (*init)(void) = NULL, (*open)(int32_t, int32_t, int32_t, uint32_t, uint32_t, uint32_t) = NULL, (*volume)(int32_t, int32_t, int32_t *) = NULL;
    int32_t vol[8];
    int res = 0, lib;

    memset(&snd, 0, sizeof(snd));
    snd.port = -1;
    if (pthread_mutex_init(&snd.m, NULL)) return;
    snd.ready = 1;
    lib = sceKernelLoadStartModule("libSceAudioOut.sprx", 0, NULL, 0, NULL, &res);
    if (lib < 0) { llog("no sound: module 0x%lx", (unsigned)lib, 0); return; }
    sceKernelDlsym(lib, "sceAudioOutInit", (void **)&init);
    sceKernelDlsym(lib, "sceAudioOutOpen", (void **)&open);
    sceKernelDlsym(lib, "sceAudioOutSetVolume", (void **)&volume);
    sceKernelDlsym(lib, "sceAudioOutOutput", (void **)&snd.output);
    sceKernelDlsym(lib, "sceAudioOutClose", (void **)&snd.close);
    if (!init || !open || !snd.output || !snd.close) { llog("no sound: functions missing", 0, 0); return; }
    init();      /* "already initialised" is fine: the open decides */
    if ((snd.port = open(0xff, 0, 0, GRAIN, SOUND_RATE, 1)) < 0) { llog("no sound: open 0x%lx", (unsigned)snd.port, 0); return; }
    for (int i = 0; i < 8; i++) vol[i] = 32768;
    if (volume) volume(snd.port, 3, vol);
    if (pthread_create(&snd.th, NULL, sound_thread, NULL)) { snd.close(snd.port); snd.port = -1; llog("no sound: thread", 0, 0); return; }
    snd.on = 1;
    llog("sound on", 0, 0);
}

/* The port is given back before a game starts, because the game's own audio opens the same one. */
static void sound_end(void)
{
    if (snd.on)
    {
        sound_fade(-1);
        sceKernelUsleep(110000);
        pthread_mutex_lock(&snd.m);
        snd.stop = 1;
        pthread_mutex_unlock(&snd.m);
        pthread_join(snd.th, NULL);
        snd.output(snd.port, NULL);      /* lets the last grain finish */
        snd.close(snd.port);
        snd.on = 0;
    }
    if (snd.ready) pthread_mutex_destroy(&snd.m);
    snd.ready = 0;
}

/* ---- state ----------------------------------------------------------------- */
enum { TAB_HOME, TAB_LIBRARY, TAB_SETTINGS, NTABS };
static const char *tab_names[NTABS] = { "Home", "Library", "Settings" };
enum { SET_ADD, SET_MOTION, SET_SOUND, SET_INTRO, SET_TINT, SET_HIDDEN, SET_RESCAN, SET_QUIT, NSETTINGS };
enum { P_NONE, P_MODE, P_OPTIONS, P_RISK, P_EXE, P_PROBLEM };

static struct
{
    int tab, in_tabs;            /* page shown; focus is on the tab bar */
    int sel;                     /* focused game, or item on other pages */
    int hero_for;                /* game whose art is in hero_buf, -1 none */
    int panel, psel, pn;         /* open panel */
    char pitem[8][96];
    int pval[8];
    char ptext[320];
    int mode;                    /* run mode chosen before a warning */
    char toast[160];
    float toast_t;
    char user[32];
    /* motion */
    float time, focus, scroll, enter, title_t, panel_t, hero_t, focus_t, tab_to, tabw_to;
    Spring tab_x, tab_w, sp_focus, lift, pop, row;
    int tab_set;
    float c1[3], c2[3];
    int lite;                    /* frames took too long: calmer effects */
    float idle;
} ui;

static Detect pick;              /* programs found for the "choose program" panel */

static void toast(const char *fmt, const char *what)
{
    snprintf(ui.toast, sizeof(ui.toast), fmt, what);
    ui.toast_t = 4;
}

static int moving(void) { return opt_motion && !ui.lite; }

static const Game *cur(void) { return ngames && ui.sel >= 0 && ui.sel < ngames ? &games[ui.sel] : NULL; }

/* ---- widgets --------------------------------------------------------------- */
#define MARGIN 112

/* A lit rim: light falls from the upper left and comes out again at the lower right, as through thick glass. */
static void rim(int x0, int y0, int w, int h, float rad, float t, int alpha)
{
    const float hw = (float)w / 2, hh = (float)h / 2, cx = (float)x0 + hw, cy = (float)y0 + hh;
    const int skip = (int)rad + 3;
    for (int y = y0 < 0 ? 0 : y0; y < y0 + h && y < SH; y++)
    {
        int thin = y > y0 + skip && y < y0 + h - skip, flat = y > y0 + (int)t + 2 && y < y0 + h - (int)t - 3;
        for (int x = x0 < 0 ? 0 : x0; x < x0 + w && x < SW; x++)
        {
            float px, py, a, nx, ny, l, qx, qy;
            if (thin && x > x0 + (int)t + 2 && x < x0 + w - (int)t - 2) x = x0 + w - (int)t - 2;
            else if (flat && x > x0 + skip && x < x0 + w - skip) x = x0 + w - skip;
            px = (float)x + 0.5f - cx; py = (float)y + 0.5f - cy;
            a = clamp01(t / 2 + 0.5f - fabs2(rr_dist(px, py, hw, hh, rad) + t / 2));
            if (a <= 0) continue;
            qx = fabs2(px) - hw + rad; qy = fabs2(py) - hh + rad;
            if (qx > 0 && qy > 0) { float n = root(qx * qx + qy * qy); nx = qx / n; ny = qy / n; }
            else { nx = qx > qy; ny = !(qx > qy); }
            l = (px < 0 ? -nx : nx) * 0.45f + (py < 0 ? -ny : ny) * 0.89f;
            l = 0.22f + 0.78f * l * l * (l < 0 ? 1.0f : 0.55f);
            canvas[y * SW + x] = blend(canvas[y * SW + x], 0xFFFFFFFFu, (int)(a * l * (float)alpha));
        }
    }
}

static void glass(int x, int y, int w, int h, int rad, int alpha)
{
    fill_rr(x, y, w, h, rad, rgb(255, 255, 255), alpha / 2);
    rim(x, y, w, h, (float)(rad > h / 2 ? h / 2 : rad), 1.7f, alpha * 6 > 200 ? 200 : alpha * 6);
}

/* Liquid glass: what lies behind is bent at the edges, with its colours pulled slightly apart, and lifted in the middle. */
#define LQ_W 1120
#define LQ_H 120
static void liquid(int x0, int y0, int w, int h, float rad, int lift)
{
    static uint32_t src[LQ_H][LQ_W];
    const float hw = (float)w / 2, hh = (float)h / 2, band = fmin2(hh * 0.92f, 30);
    if (w > LQ_W || h > LQ_H || x0 < 0 || y0 < 0 || x0 + w > SW || y0 + h > SH) { glass(x0, y0, w, h, (int)rad, 20); return; }
    for (int y = 0; y < h; y++) memcpy(src[y], canvas + (size_t)(y0 + y) * SW + x0, (size_t)w * 4);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            float px = (float)x + 0.5f - hw, py = (float)y + 0.5f - hh, d = -rr_dist(px, py, hw, hh, rad), k, nx, ny, qx, qy;
            uint32_t *o = canvas + (size_t)(y0 + y) * SW + x0 + x, c;
            int ch[3], a;
            if (d <= -0.5f) continue;
            k = d < band ? 1 - fmax2(d, 0) / band : 0;
            if (k > 0)
            {
                qx = fabs2(px) - hw + rad; qy = fabs2(py) - hh + rad;
                if (qx > 0 && qy > 0) { float n = root(qx * qx + qy * qy); nx = qx / n; ny = qy / n; }
                else { nx = qx > qy; ny = !(qx > qy); }
                if (px < 0) nx = -nx;
                if (py < 0) ny = -ny;
                k = k * k * k;
                for (int q = 0; q < 3; q++)
                {
                    float bend = k * (40 + 11 * (float)q);
                    int sx = x - (int)(nx * bend), sy = y - (int)(ny * bend);
                    sx = sx < 0 ? 0 : sx >= w ? w - 1 : sx; sy = sy < 0 ? 0 : sy >= h ? h - 1 : sy;
                    ch[q] = (int)(src[sy][sx] >> (16 - 8 * q) & 255);
                }
                c = rgb(ch[0], ch[1], ch[2]);
            }
            else
            {
                int xa = x > 5 ? x - 6 : x, xb = x + 6 < w ? x + 6 : x, ya = y > 5 ? y - 6 : y, yb = y + 6 < h ? y + 6 : y;
                c = blend(blend(src[ya][x], src[yb][x], 128), blend(src[y][xa], src[y][xb], 128), 128);
            }
            c = add_light(c, 0xFFFFFFFFu, lift + (int)(k * 24) + (int)(clamp01((py + hh * 0.2f) / hh) * 7));
            a = d < 0.5f ? (int)((d + 0.5f) * 255) : 255;
            *o = a >= 255 ? c : blend(*o, c, a);
        }
    rim(x0, y0, w, h, rad, 2.0f, 215);
}

enum { SYM_CROSS, SYM_CIRCLE, SYM_TRIANGLE, SYM_SQUARE };

static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay, t = clamp01(((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy));
    dx = px - ax - dx * t; dy = py - ay - dy * t;
    return root(dx * dx + dy * dy);
}

/* A controller symbol as real shapes, exactly centred on (cx, cy). */
static void symbol(float cx, float cy, float r, float thick, int kind, uint32_t c)
{
    int reach = (int)(r + thick) + 2;
    for (int y = (int)cy - reach; y <= (int)cy + reach; y++)
        for (int x = (int)cx - reach; x <= (int)cx + reach; x++)
        {
            float px = (float)x + 0.5f - cx, py = (float)y + 0.5f - cy, d, q = r * 0.74f;
            if (x < 0 || y < 0 || x >= SW || y >= SH) continue;
            if (kind == SYM_CROSS) d = fmin2(seg_dist(px, py, -q, -q, q, q), seg_dist(px, py, -q, q, q, -q));
            else if (kind == SYM_CIRCLE) d = fabs2(root(px * px + py * py) - r * 0.86f);
            else if (kind == SYM_SQUARE) { float e = r * 0.76f; d = fabs2(fmax2(fabs2(px), fabs2(py)) - e); if (fabs2(px) > e && fabs2(py) > e) d = root((fabs2(px) - e) * (fabs2(px) - e) + (fabs2(py) - e) * (fabs2(py) - e)); }
            else
            {
                const float w = r * 0.90f, top = -r * 1.02f, bot = r * 0.54f;     /* centred by weight, not by its box */
                d = fmin2(fmin2(seg_dist(px, py, 0, top, w, bot), seg_dist(px, py, 0, top, -w, bot)), seg_dist(px, py, -w, bot, w, bot));
            }
            d = thick * 0.5f - d + 0.5f;
            if (d > 0) canvas[y * SW + x] = blend(canvas[y * SW + x], c, (int)(clamp01(d) * 255));
        }
}

static void disc(float cx, float cy, float r, uint32_t c, int alpha)
{
    for (int y = (int)(cy - r) - 1; y <= (int)(cy + r) + 1; y++)
        for (int x = (int)(cx - r) - 1; x <= (int)(cx + r) + 1; x++)
        {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy, a = r - root(dx * dx + dy * dy) + 0.5f;
            if (a > 0 && x >= 0 && y >= 0 && x < SW && y < SH) canvas[y * SW + x] = blend(canvas[y * SW + x], c, (int)(clamp01(a) * (float)alpha));
        }
}

static const uint32_t sym_col[4] = { 0xFF8FB8F2u, 0xFFF0777Fu, 0xFF62D2A8u, 0xFFE89BD0u };

/* A button as it looks on the controller. */
static void pad_button(float cx, float cy, float r, int kind)
{
    disc(cx, cy, r, rgb(255, 255, 255), 46);
    disc(cx, cy, r - 1.6f, rgb(20, 22, 29), 255);
    symbol(cx, cy + (kind == SYM_TRIANGLE ? r * 0.06f : 0), r * 0.46f, r * 0.125f, kind, sym_col[kind]);
}

static int chip(int x, int y, const char *s, uint32_t dot)
{
    int w = text_width(&font_small, s) + (dot ? 62 : 36);
    glass(x, y - 24, w, 48, 24, 20);
    if (dot) disc((float)x + 25, (float)y, 5.5f, dot, 255);
    text(&font_small, x + (dot ? 42 : 18), base(&font_small, y), s, C_TEXT, 240);
    return x + w + 14;
}

static void button_hint(int *x, int cy, int kind, const char *label)
{
    pad_button((float)*x + 21, (float)cy, 21, kind);
    *x = text(&font_body, *x + 56, base(&font_body, cy), label, C_TEXT, 240) + 44;
}

/* Split text: letters rise into place one after another. */
static int split_text(const LFont *f, int x, int y, const char *s, int max_w, uint32_t c, float t)
{
    char out[128];
    snprintf(out, sizeof(out), "%s", s);
    if (text_width(f, out) > max_w)
        for (size_t n = strlen(out); n > 1 && text_width(f, out) > max_w - f->size; ) out[--n] = 0;
    if (strlen(out) < strlen(s)) { size_t n = strlen(out); while (n && out[n - 1] == ' ') out[--n] = 0; snprintf(out + n, sizeof(out) - n, "..."); }
    {
        int pen = x * 64;
        for (int i = 0; out[i]; i++)
        {
            float k = moving() ? ease_out((t - (float)i * 0.016f) / 0.42f) : 1;
            int gi = lfont_index((unsigned char)out[i]);
            glyph(f, (pen + 32) >> 6, (int)(((float)y + (1 - k) * (1 - k) * (float)f->size * 0.5f) * 256), gi, c, (int)(smooth(k * 1.3f) * 255));
            pen += glyph_step(f, gi, (unsigned char)out[i + 1]);
        }
        return pen >> 6;
    }
}

static void art_flat(const Game *g, int x, int y, int size, int rad, int alpha)
{
    const LFont *f = size >= 320 ? &font_head : &font_small;
    fill_rr(x, y, size, size, rad, blend(rgb(34, 37, 48), calm(g->color), 46), alpha);
    if (alpha > 200) text_wrap(f, x + size / 10, y + size / 2, f->size + 8, g->name, size * 8 / 10, C_TEXT);
}

/* A flat card; lift 0..1 grows it and lights it up. */
static void card_at(Game *g, int cx, int cy, int size, int focused, float lift)
{
    float s = (float)size * (1 + 0.11f * lift), x = (float)cx - s / 2, y = (float)cy - s / 2 - 6 * lift, rad = (float)RAD * s / CARD;
    int ix = (int)(x + 0.5f), iy = (int)(y + 0.5f), is = (int)(s + 0.5f);
    float l = clamp01(lift);
    want_art(g);
    if (focused) glow_rr(ix, iy, is, is, (int)rad, moving() ? 72 : 36, opt_tint ? calm(g->color) : C_HOUSE, (int)(78 * l), 0);
    if (!focused && g->card && size == CARD) blit_tile(g->card, CARD, ix, iy, RAD);
    else if (!focused && g->mini && size == MINI) blit_tile(g->mini, MINI, ix, iy, (int)rad);
    else if (g->cover.px) blit_f(&g->cover, x, y, s, rad, 255);
    else art_flat(g, ix, iy, is, (int)rad, 255);
    if (g->state != ST_OK)
    {
        fill_rr(ix, iy, is, is, (int)rad, C_INK, 150);
        disc((float)(ix + is - 32), (float)iy + 32, 16, C_WARN, 255);
        text(&font_small, ix + is - 32 - text_width(&font_small, "!") / 2, base(&font_small, iy + 32), "!", C_INK, 255);
    }
    if (focused)
    {
        if (moving() && ui.focus_t > 0.08f && ui.focus_t < 0.62f) glare(ix, iy, is, (int)rad, (ui.focus_t - 0.08f) / 0.54f);
        outline(x - 6, y - 6, s + 12, s + 12, rad + 6, 3.2f, rgb(196, 206, 224), (int)(255 * l), moving() ? ui.time * 0.14f : 0.1f);
    }
}

/* The 3D stack is drawn into its own see-through buffer, which is kept while nothing moves. */
#define STK_X 640
#define STK_Y 150
#define STK_W (SW - STK_X)
#define STK_H 570
static uint32_t *stk;
static int16_t (*stk_run)[4];      /* per row: first used, first solid, end of solid, end of used */
static struct { float focus, enter; int sel, ready, n; long art, tick; } stk_key;
static uint32_t foil[2048];

static inline void stk_put(uint32_t *d, uint32_t c, int a)
{
    uint32_t da = *d >> 24;
    if (a >= 255) { *d = c | 0xFF000000u; return; }
    if (!da) { *d = (c & 0xFFFFFF) | (uint32_t)a << 24; return; }
    if (da == 255) { *d = blend(*d, c, a); return; }
    {
        uint32_t oa = (uint32_t)a + da * (255 - (uint32_t)a) / 255;
        uint32_t m = blend(*d, c, (int)((uint32_t)a * 255 / (oa ? oa : 1)));
        *d = (m & 0xFFFFFF) | oa << 24;
    }
}

static struct
{
    const Game *g;
    int x0, w, rad, solid_a, solid_b, xa, xb, alpha, bright, ymin, front, shx, shy, phase;
    uint32_t dim, flat;
    float top[800], end[800];
    int sxs[800], sys[800], y0s[800], y1s[800];
} tc;

/* Four channels of a premultiplied picture. */
static inline uint32_t premul_sample(const Image *img, int fx, int fy)
{
    int x = fx >> 16, y = fy >> 16;
    const uint32_t *p = img->px + (size_t)y * img->w + x;
    uint32_t ax = ((uint32_t)fx >> 8) & 255, ay = ((uint32_t)fy >> 8) & 255, rb[2], ag[2];
    for (int i = 0; i < 2; i++, p += img->w)
    {
        rb[i] = (((p[0] & 0xFF00FF) * (256 - ax) + (p[1] & 0xFF00FF) * ax) >> 8) & 0xFF00FF;
        ag[i] = (((p[0] >> 8 & 0xFF00FF) * (256 - ax) + (p[1] >> 8 & 0xFF00FF) * ax) >> 8) & 0xFF00FF;
    }
    return ((rb[0] * (256 - ay) + rb[1] * ay) >> 8 & 0xFF00FF) | ((ag[0] * (256 - ay) + ag[1] * ay) & 0xFF00FF00);
}

/* One pixel of the card's picture; the logo is a layer of its own that moves against the plate behind it. */
static inline uint32_t turned_px(const Game *g, int sx, int sy, int px, int py)
{
    uint32_t c;
    if (g->icon.px)
    {
        long iu = sx - (g->icon_at << 16) + tc.shx, iv = sy - (g->icon_at << 16) + tc.shy;
        c = image_sample(&g->plate, sx, sy);
        iu = iu * ICON / g->icon_size; iv = iv * ICON / g->icon_size;
        if (iu >= 0 && iv >= 0 && iu < (long)(ICON - 1) << 16 && iv < (long)(ICON - 1) << 16)
        {
            uint32_t p = premul_sample(&g->icon, (int)iu, (int)iv), ia = 256 - ((p >> 24) + (p >> 31));
            c = 0xFF000000u | ((((c & 0xFF00FF) * ia >> 8) & 0xFF00FF) + (p & 0xFF00FF)) | ((((c & 0xFF00) * ia >> 8) & 0xFF00) + (p & 0xFF00));
        }
    }
    else c = image_sample(&g->cover, sx, sy);
    if (tc.front)
    {
        uint32_t f = foil[(px * 2 + py + tc.phase) & 2047];
        if (f) c = add_light(c, f, 255);
    }
    return c;
}

static void turned_rows(int from, int to)
{
    const Game *g = tc.g;
    const int x0 = tc.x0, w = tc.w, rad = tc.rad, solid_a = tc.solid_a, solid_b = tc.solid_b, xa = tc.xa, xb = tc.xb, alpha = tc.alpha, lim = ((COVER - 1) << 16) - 1;
    const uint32_t dim = tc.dim, flat = tc.flat;
    int acc[800], fresh = 1;
    for (int y = tc.ymin + from; y < tc.ymin + to; y++)
    {
        uint32_t *row = stk + (size_t)y * STK_W + x0 - STK_X;
        if (y >= solid_a && y < solid_b && g->cover.px)      /* most of the card: no edges to think about */
        {
            if (fresh) { fresh = 0; for (int x = xa; x < xb; x++) acc[x] = (int)(((float)y - tc.top[x]) * (float)tc.sys[x]); }
            for (int x = xa; x < xb; x++)
            {
                uint32_t c = turned_px(g, tc.sxs[x], acc[x], x, y);
                if (dim) c = mix2(c, C_INK, dim);
                if (alpha >= 255) row[x] = c; else stk_put(row + x, c, alpha);
                acc[x] += tc.sys[x];
            }
            continue;
        }
        for (int x = xa; x < xb; x++)
        {
            int a = alpha, yy = y - tc.y0s[x], hh = tc.y1s[x] - tc.y0s[x] + 1;
            uint32_t c;
            if (yy < 0 || yy >= hh) continue;
            if (yy == 0) a = (int)((1 - (tc.top[x] - (float)tc.y0s[x])) * (float)a);
            else if (yy == hh - 1) a = (int)((tc.end[x] - (float)tc.y1s[x]) * (float)a);
            if ((x < rad || x >= w - rad) && (yy < rad || yy >= hh - rad)) a = rr_cover(x, yy, w, hh, rad) * a / 255;
            if (a <= 0) continue;
            if (g->cover.px)
            {
                int sy = (int)(((float)y - tc.top[x]) * (float)tc.sys[x]);
                c = turned_px(g, tc.sxs[x], sy < 0 ? 0 : sy > lim ? lim : sy, x, y);
            }
            else c = flat;
            if (dim) c = mix2(c, C_INK, dim);
            stk_put(row + x, c, a);
        }
    }
}

/* A card turned slightly away from the viewer: it gets shorter towards its far edge. Columns left of clip_x are
 * hidden by the card in front and not drawn. */
static void card_turned(const Game *g, int x0, int cy, int w, int h, float turn, int bright, int alpha, int clip_x, int front, float sway)
{
    int rad = h * RAD / CARD, ymin = 9999, ymax = -9999, solid_a = -9999, solid_b = 9999, xa = clip_x - x0, xb = w;
    uint32_t dim = (uint32_t)(256 - bright * 256 / 100);
    uint32_t flat = blend(rgb(34, 37, 48), calm(g->color), 46);
    if (w > 800) return;
    if (x0 + xa < STK_X) xa = STK_X - x0;
    if (xa < 0) xa = 0;
    if (x0 + xb > SW) xb = SW - x0;
    for (int x = xa; x < xb; x++)
    {
        float u = (float)x / (float)w, hf = (float)h * (1 - turn * u);
        tc.top[x] = (float)(cy - STK_Y) - hf / 2; tc.end[x] = tc.top[x] + hf;
        u = u * (1 - turn) / (1 - turn * u);                         /* keeps the picture's perspective right */
        tc.sxs[x] = (int)((u > 0.997f ? 0.997f : u) * COVER * 65536);
        tc.sys[x] = (int)(COVER * 65536 / hf);
        tc.y0s[x] = (int)tc.top[x]; tc.y1s[x] = (int)tc.end[x];
        if (tc.y0s[x] < ymin) ymin = tc.y0s[x];
        if (tc.y1s[x] > ymax) ymax = tc.y1s[x];
        if (tc.y0s[x] + rad > solid_a) solid_a = tc.y0s[x] + rad;
        if (tc.y1s[x] - rad < solid_b) solid_b = tc.y1s[x] - rad;
    }
    if (solid_a < 0) solid_a = 0;
    if (xa >= xb) return;
    if (ymin < 0) ymin = 0;
    if (ymax >= STK_H) ymax = STK_H - 1;
    if (ymax < ymin) return;
    tc.g = g; tc.x0 = x0; tc.w = w; tc.rad = rad; tc.solid_a = solid_a; tc.solid_b = solid_b; tc.xa = xa; tc.xb = xb;
    tc.front = front; tc.shx = (int)(sway * 65536 * 26); tc.shy = (int)(fabs2(sway) * 65536 * 3); tc.phase = -(int)(ui.time * 210) - (int)(sway * 240);
    tc.alpha = alpha; tc.bright = bright; tc.dim = dim; tc.flat = flat; tc.ymin = ymin;
    bands(turned_rows, ymax - ymin + 1);
}

static void draw_top_bar(void)
{
    int x = MARGIN + 92, tx[NTABS], tw[NTABS], total = 0;
    RtcTime t;
    const int cy = 84;

    disc(MARGIN + 34, cy, 34, rgb(255, 255, 255), 90);
    disc(MARGIN + 34, cy, 32, rgb(58, 66, 84), 255);
    {
        char c = ui.user[0] ? ui.user[0] : 'P', ini[2] = { (char)(c >= 'a' && c <= 'z' ? c - 32 : c), 0 };
        text(&font_ui, MARGIN + 34 - text_width(&font_ui, ini) / 2, base(&font_ui, cy), ini, C_TEXT, 255);
    }
    for (int i = 0; i < NTABS; i++) { tw[i] = text_width(&font_ui, tab_names[i]) + 60; tx[i] = x + 8 + total; total += tw[i]; }
    if (!ui.tab_set) { ui.tab_x.v = (float)tx[ui.tab]; ui.tab_w.v = (float)tw[ui.tab]; ui.tab_set = 1; }
    ui.tab_to = (float)tx[ui.tab]; ui.tabw_to = (float)tw[ui.tab];
    liquid(x, cy - 36, total + 16, 72, 36, 13);
    {   /* the pill stretches while it travels, like a drop */
        float sp = ui.tab_x.speed, str = fmin2(fabs2(sp) * 0.035f, 46), tx0 = ui.tab_x.v - (sp < 0 ? str * 0.3f : str * 0.7f), tw0 = ui.tab_w.v + str, sq = str * 0.09f;
        int bx = (int)(fmax2(tx0, (float)x + 4) + 0.5f), bw = (int)(fmin2(tw0, (float)(x + total + 12) - fmax2(tx0, (float)x + 4)) + 0.5f), by = cy - 28 + (int)sq, bh = 56 - 2 * (int)sq;
        if (ui.in_tabs) fill_rr(bx, by, bw, bh, bh / 2, C_TEXT, 255);
        else liquid(bx, by, bw, bh, (float)bh / 2, 34);
    }
    for (int i = 0; i < NTABS; i++)
        text(&font_ui, tx[i] + 30, base(&font_ui, cy), tab_names[i], ui.tab == i ? (ui.in_tabs ? C_INK : C_TEXT) : C_MUTED, 255);
    if (sceRtcGetCurrentClockLocalTime(&t) >= 0)
    {
        char clock[16];
        int h = t.hour % 12;
        snprintf(clock, sizeof(clock), "%d:%02d %s", h ? h : 12, t.minute, t.hour < 12 ? "AM" : "PM");
        text(&font_ui, SW - MARGIN - text_width(&font_ui, clock), base(&font_ui, cy), clock, C_TEXT, 255);
    }
}

static void draw_bottom_bar(void)
{
    int x = MARGIN, cy = SH - 54;
    if (ui.panel) { button_hint(&x, cy, SYM_CROSS, "Select"); button_hint(&x, cy, SYM_CIRCLE, "Back"); }
    else
    {
        if (ui.in_tabs) button_hint(&x, cy, SYM_CROSS, "Open");
        else if (ui.tab <= TAB_LIBRARY && ngames) { button_hint(&x, cy, SYM_CROSS, "Play"); button_hint(&x, cy, SYM_TRIANGLE, "Options"); }
        else if (ui.tab == TAB_SETTINGS && ui.sel != SET_ADD) button_hint(&x, cy, SYM_CROSS, ui.sel >= SET_RESCAN ? "Select" : "Change");
        if (ui.tab <= TAB_LIBRARY) button_hint(&x, cy, SYM_SQUARE, "Add games");
        if (!ui.in_tabs) button_hint(&x, cy, SYM_CIRCLE, "Menu");
        for (int i = 0; i < 2; i++)
        {
            glass(x, cy - 18, 58, 36, 10, 30);
            text(&font_small, x + 29 - text_width(&font_small, i ? "R1" : "L1") / 2, base(&font_small, cy), i ? "R1" : "L1", C_TEXT, 230);
            x += 68;
        }
        text(&font_body, x + 6, base(&font_body, cy), "Switch page", C_MUTED, 255);
    }
    if (ui.toast_t > 0)
    {
        float k = fmin2(ease_out((4 - ui.toast_t) / 0.35f), smooth(ui.toast_t / 0.35f));
        int w = text_width(&font_body, ui.toast) + 76, tx = SW - MARGIN - w + (int)((1 - k) * 40);
        fill_rr(tx, cy - 32, w, 64, 32, C_TEXT, (int)(k * 250));
        text(&font_body, tx + 38, base(&font_body, cy), ui.toast, C_INK, (int)(k * 255));
    }
}

/* A narrow band of shade crossing a light button. */
static void glint(int x0, int y0, int w, int h, int rad, float t)
{
    int at = (int)(t * (float)(w + h + 120)) - 60;
    for (int y = 0; y < h; y++)
        for (int x = at - y / 2 - 40 < 0 ? 0 : at - y / 2 - 40; x < w && x < at - y / 2 + 40; x++)
        {
            int d = x - (at - y / 2), k = 40 - (d < 0 ? -d : d);
            k = k * rr_cover(x, y, w, h, rad) / 255;
            if (k > 0) canvas[(y0 + y) * SW + x0 + x] = blend(canvas[(y0 + y) * SW + x0 + x], rgb(150, 176, 222), k * 2);
        }
}

static const char *game_kind(const Game *g)
{
    if (g->info[0]) return g->info;
    if (g->steam) return "Steam game";
    return g->found ? "Found automatically" : "Windows game";
}

/* ---- Home ------------------------------------------------------------------ */
#define DEPTH_X STAGE_X
#define DEPTH_CY (STAGE_Y + STAGE_S / 2)
#define DEPTH_S STAGE_S
#define SHELF_Y 786
#define SHELF_S MINI
#define SHELF_GAP 24

/* The dark edge a card casts on the ones behind it. */
static void card_shadow(int x0, int cy, int h, int alpha)
{
    for (int y = cy - h / 2 + 8; y < cy + h / 2 - 8; y++)
    {
        int end = y - (cy - h / 2) < cy + h / 2 - y ? y - (cy - h / 2) : cy + h / 2 - y, sy = y - STK_Y;
        if (sy < 0 || sy >= STK_H) continue;
        for (int x = 0; x < 64; x++)
        {
            int k = 64 - x, px = x0 + x - 24 - STK_X;
            if (px < 0 || px >= STK_W || !(stk[sy * STK_W + px] >> 24)) continue;     /* only on cards, not on the background */
            k = end < 72 ? k * end / 72 : k;
            stk_put(&stk[sy * STK_W + px], rgb(0, 0, 0), alpha * k * k / 4096);
        }
    }
}

static int stk_lo, stk_hi;
static int16_t stk_bot[STK_W];        /* last drawn row of each column, for the reflection */
#define REFLECT 100

static void stack_runs(int from, int to)
{
    for (int y = from; y < to; y++)
    {
        const uint32_t *r = stk + (size_t)y * STK_W;
        int a = stk_lo, b = stk_hi, best_a = 0, best_b = 0;
        while (a < b && !(r[a] >> 24)) a++;
        while (b > a && !(r[b - 1] >> 24)) b--;
        for (int x = a; x < b; )
        {
            int at;
            while (x < b && r[x] >> 24 != 255) x++;
            at = x;
            while (x < b && r[x] >> 24 == 255) x++;
            if (x - at > best_b - best_a) { best_a = at; best_b = x; }
        }
        if (best_b == best_a) best_a = best_b = b;
        stk_run[y][0] = (int16_t)a; stk_run[y][1] = (int16_t)best_a; stk_run[y][2] = (int16_t)best_b; stk_run[y][3] = (int16_t)b;
    }
}

static void stack_put(int from, int to)
{
    for (int y = from; y < to; y++)
    {
        const uint32_t *r = stk + (size_t)y * STK_W;
        uint32_t *o = canvas + (size_t)(y + STK_Y) * SW + STK_X;
        const int16_t *k = stk_run[y];
        for (int x = k[0]; x < k[1]; x++) if (r[x] >> 24) o[x] = blend(o[x], r[x], (int)(r[x] >> 24));
        if (k[2] > k[1]) memcpy(o + k[1], r + k[1], (size_t)(k[2] - k[1]) * 4);
        for (int x = k[2]; x < k[3]; x++) if (r[x] >> 24) o[x] = blend(o[x], r[x], (int)(r[x] >> 24));
    }
}

/* The floor: each column's lowest pixels again, upside down and fading. */
static void stack_floor(int from, int to)
{
    for (int i = from; i < to; i++)
        for (int x = stk_lo; x < stk_hi; x++)
        {
            int b = stk_bot[x], sy = b - i, dy = b + 5 + i + STK_Y, a;
            uint32_t c;
            if (b < 0 || sy < 0 || dy >= SH) continue;
            c = stk[(size_t)sy * STK_W + x];
            a = (int)(c >> 24) * (i < 5 ? 17 * i : 84) * (REFLECT - i) / REFLECT * (REFLECT - i) / (REFLECT * 255);
            if (a > 0) canvas[(size_t)dy * SW + STK_X + x] = blend(canvas[(size_t)dy * SW + STK_X + x], c, a);
        }
}

static void render_stack(void)
{
    float f = ui.focus, swing = ui.sp_focus.speed * 0.012f, sway = moving() ? 0.55f * wave(ui.time * 0.11f) + clamp01(fabs2(swing)) * (swing > 0 ? -1.4f : 1.4f) : 0;
    int n = 0, xs[8], ss[8], as[8], brights[8], ids[8], lo = STK_W, hi = 0;
    float turns[8];

    if (!foil[1000])
        for (int i = 0; i < 2048; i++)      /* two thin bands of light, with the colours of foil */
        {
            float k = hg_band((float)i, 700, 190), q = hg_band((float)i, 980, 60), t = ((float)i - 700) / 380;
            foil[i] = rgb((int)(38 * k * (0.6f + 0.4f * wave(t)) + 20 * q), (int)(38 * k * (0.6f + 0.4f * wave(t + 0.33f)) + 20 * q), (int)(44 * k * (0.6f + 0.4f * wave(t + 0.66f)) + 22 * q));
            if (!(foil[i] & 0xFFFFFF)) foil[i] = 0;
        }
    memset(stk, 0, (size_t)STK_W * STK_H * 4);
    /* where each card goes, nearest first */
    for (int i = (int)f - 1; i <= (int)f + 4 && n < 8; i++)
    {
        float d = (float)i - f, scale;
        if (i < 0 || i >= ngames || d <= -1 || d > 3.6f) continue;
        ids[n] = i; as[n] = 255; brights[n] = 100;
        if (d >= 0)
        {
            scale = 1 - 0.135f * d + 0.010f * d * d;
            ss[n] = (int)((float)DEPTH_S * scale);
            xs[n] = DEPTH_X + (int)(176 * d - 13 * d * d);
            turns[n] = 0.05f + 0.05f * fmin2(d, 1) + (d < 1 ? sway * 0.030f * (1 - d) : 0);
            brights[n] = (int)(100 - 30 * fmin2(d, 3));
            if (d > 2.6f) as[n] = (int)(255 * (3.6f - d));
        }
        else            /* the card just left behind swings out to the left */
        {
            ss[n] = (int)((float)DEPTH_S * (1 - 0.10f * d));
            xs[n] = DEPTH_X + (int)(400 * d);
            turns[n] = 0.05f - 0.30f * d;
            as[n] = (int)(255 * smooth(1 + d * 1.35f));
        }
        if (turns[n] < 0.004f) turns[n] = 0.004f;
        xs[n] += moving() ? (int)((1 - ease_out((ui.enter - 0.05f * fmax2(d, 0)) / 0.5f)) * 220) : 0;
        n++;
    }
    for (int k = n - 1; k >= 0; k--)
    {
        Game *g = &games[ids[k]];
        int clip = 0, front = fabs2((float)ids[k] - f) < 0.5f;
        if (as[k] <= 0) continue;
        /* a solid card in front hides everything left of its right edge (less its rounded corner) */
        if (k > 0 && as[k - 1] == 255) clip = xs[k - 1] + ss[k - 1] - 60;
        card_turned(g, xs[k], DEPTH_CY, ss[k], ss[k], turns[k], brights[k], as[k], clip, front, front ? sway : 0);
        if (k > 0 && as[k - 1] > 40) card_shadow(xs[k - 1] + ss[k - 1], DEPTH_CY, (int)((float)ss[k - 1] * (1 - turns[k - 1])), 150 * as[k - 1] / 255);
        if (g->state != ST_OK && as[k] == 255) card_turned(g, xs[k], DEPTH_CY, ss[k], ss[k], turns[k], 0, 110, clip, 0, 0);
    }
    for (int k = 0; k < n; k++)
    {
        if (xs[k] - STK_X < lo) lo = xs[k] - STK_X;
        if (xs[k] + ss[k] + 44 - STK_X > hi) hi = xs[k] + ss[k] + 44 - STK_X;
    }
    stk_lo = lo < 0 ? 0 : lo;
    stk_hi = hi > STK_W ? STK_W : hi;
    bands(stack_runs, STK_H);
    for (int x = stk_lo; x < stk_hi; x++) stk_bot[x] = -1;
    for (int y = DEPTH_CY - STK_Y; y < STK_H; y++)
    {
        const uint32_t *r = stk + (size_t)y * STK_W;
        for (int x = stk_run[y][0]; x < stk_run[y][3]; x++) if (r[x] >> 24 > 40) stk_bot[x] = (int16_t)y;
    }
}

static void draw_depth(void)
{
    long art = 0, beat = moving() ? frame_no / 2 : 0;
    if (!stk && !(stk = malloc((size_t)STK_W * STK_H * 4))) return;
    if (!stk_run && !(stk_run = malloc(STK_H * sizeof(*stk_run)))) return;
    for (int i = ui.sel - 1; i <= ui.sel + 4; i++) if (i >= 0 && i < ngames) { want_art(&games[i]); art += (games[i].cover.px != NULL) << (i - ui.sel + 1); }
    if (!stk_key.ready || stk_key.focus != ui.focus || stk_key.sel != ui.sel || stk_key.art != art || stk_key.n != lib_gen || stk_key.tick != beat || ui.enter < 0.8f)
    {
        render_stack();
        stk_key.ready = 1; stk_key.focus = ui.focus; stk_key.sel = ui.sel; stk_key.art = art; stk_key.n = lib_gen; stk_key.tick = beat;
    }
    bands(stack_floor, REFLECT);
    bands(stack_put, STK_H);
}

static void draw_home(void)
{
    const Game *g = cur();
    int x = MARGIN, y, first;
    float e = moving() ? ui.enter : 1;

    if (!g)
    {
        split_text(&font_hero, MARGIN, 440, "Ready for your games", 1300, C_TEXT, ui.title_t);
        text_wrap(&font_body, MARGIN + 4, 520, 42, "Copy a game's folder to /data/pcps4/games over FTP. It shows up here by itself, logo and all.", 900, C_MUTED);
        x = MARGIN + 4;
        button_hint(&x, 640, SYM_SQUARE, "How to add games");
        return;
    }
    draw_depth();
    {
        const char *p = game_kind(g);
        if (text_width(&font_hero, g->name) <= 860) split_text(&font_hero, MARGIN - 4, 386, g->name, 860, C_TEXT, ui.title_t);
        else if (text_width(&font_title, g->name) <= 860) split_text(&font_title, MARGIN, 380, g->name, 860, C_TEXT, ui.title_t);
        else split_text(&font_head, MARGIN, 376, g->name, 860, C_TEXT, ui.title_t);
        x = MARGIN;
        y = 452;
        if (g->state == ST_NO_EXE) x = chip(x, y, "Program missing", C_WARN);
        else if (g->risky) x = chip(x, y, "Experimental", C_WARN);
        else if (g->found && g->recent == 1 << 20) x = chip(x, y, "New", C_OK);
        while (p && *p && x < 820)       /* "64-bit  -  Vulkan  -  Controller" becomes three tags */
        {
            char tag[64];
            const char *end = strstr(p, " - ");
            size_t len = end ? (size_t)(end - p) : strlen(p);
            snprintf(tag, sizeof(tag), "%.*s", (int)(len < 60 ? len : 60), p);
            trim(tag);
            if (tag[0] && x + text_width(&font_small, tag) < 960) x = chip(x, y, tag, 0);
            p = end ? end + 3 : NULL;
            while (p && *p == ' ') p++;
        }
        if (g->nmodes >= 2 && x < 780) { char b[32]; snprintf(b, sizeof(b), "%d ways to run", g->nmodes); chip(x, y, b, 0); }
        {
            const char *label = g->state == ST_OK ? "Play" : "Details";
            const int bw = text_width(&font_ui, label) + 148, bh = 88, by = 522;
            const int on = !ui.in_tabs;
            if (on) fill_rr(MARGIN, by, bw, bh, 44, C_TEXT, 255);
            else liquid(MARGIN, by, bw, bh, 44, 20);
            pad_button(MARGIN + 50, (float)(by + bh / 2), 26, SYM_CROSS);
            text(&font_ui, MARGIN + 96, base(&font_ui, by + bh / 2), label, on ? C_INK : C_TEXT, 255);
            if (on && moving())      /* a glint passing over the button every few seconds */
            {
                float gt = ui.time * 0.22f;
                gt -= (float)(int)gt;
                if (gt < 0.25f) glint(MARGIN, by, bw, bh, 44, gt / 0.25f);
            }
        }
    }
    /* shelf */
    first = (int)ui.scroll;
    {
        char b[32];
        snprintf(b, sizeof(b), "%d of %d", ui.sel + 1, ngames);
        text(&font_small, MARGIN + 4, SHELF_Y - 44, "Your games", C_TEXT, 220);
        text(&font_small, SW - MARGIN - text_width(&font_small, b), SHELF_Y - 44, b, C_FAINT, 255);
    }
    for (int pass = 0; pass < 2; pass++)
        for (int i = first > 0 ? first - 1 : 0; i < ngames && i < first + 11; i++)
        {
            float k = ease_out((e - 0.035f * (float)(i - first)) / 0.45f), lift = 0;
            int cx = MARGIN + SHELF_S / 2 + (int)(((float)i - ui.scroll) * (SHELF_S + SHELF_GAP));
            if ((i == ui.sel && !ui.in_tabs) != pass) continue;
            if (cx < -SHELF_S || cx > SW + SHELF_S) continue;
            if (pass) lift = ui.lift.v;
            card_at(&games[i], cx, SHELF_Y + SHELF_S / 2 + (int)((1 - k) * 44), SHELF_S, pass, lift);
        }
}

/* ---- Library ---------------------------------------------------------------- */
#define LIB_COLS 6
#define LIB_GAP 46
#define LIB_Y 250
#define LIB_ROW_H (CARD + 100)

static void draw_library(void)
{
    char buf[96];
    float e = moving() ? ui.enter : 1;
    snprintf(buf, sizeof(buf), ngames == 1 ? "1 game" : "%d games", ngames);
    if (nskipped) snprintf(buf, sizeof(buf), "%d games, %d more don't fit the list", ngames, nskipped);
    split_text(&font_head, MARGIN, 208, "Library", 600, C_TEXT, ui.enter);
    text(&font_body, MARGIN + text_width(&font_head, "Library") + 24, 206, buf, C_MUTED, 255);
    if (!ngames)
    {
        text_wrap(&font_body, MARGIN, 320, 42, "Nothing here yet. Copy a game's folder to /data/pcps4/games and it shows up by itself.", 1100, C_MUTED);
        return;
    }
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < ngames; i++)
        {
            float row = (float)(i / LIB_COLS) - ui.scroll, k;
            int col = i % LIB_COLS, x = MARGIN + col * (CARD + LIB_GAP), y, focused = !ui.in_tabs && i == ui.sel;
            if (focused != pass || row < -1.2f || row > 2.6f) continue;
            k = ease_out((e - 0.03f * (float)(col + (i / LIB_COLS) * 2)) / 0.4f);
            y = LIB_Y + (int)(row * LIB_ROW_H) + (int)((1 - k) * 120);
            if (y + CARD < 180) continue;
            card_at(&games[i], x + CARD / 2, y + CARD / 2, CARD, focused, focused ? ui.lift.v : 0);
            text_fit(&font_small, x + 2, y + CARD + 46, games[i].name, CARD, focused ? C_TEXT : C_MUTED);
        }
}

/* ---- Settings ----------------------------------------------------------------- */
#define SET_ROW 92
#define SET_TOP 246
#define SET_W 700

static void add_steps(int px, int py, int pw)
{
    static const char *const steps[3][2] = {
        { "Connect", "Open an FTP app on your computer and connect to this PS4's address, port 2121." },
        { "Drop", "Drag the game's whole folder into /data/pcps4/games" },
        { "Play", "It shows up by itself, with its own logo." } };
    int y = py + 128, n = 0;
    text(&font_head, px + 52, py + 84, "Add a game", C_TEXT, 255);
    for (int i = 0; i < 3; i++)
    {
        char num[2] = { (char)('1' + i), 0 };
        int end;
        disc((float)px + 78, (float)y + 28, 26, rgb(255, 255, 255), 34);
        text(&font_ui, px + 78 - text_width(&font_ui, num) / 2, base(&font_ui, y + 28), num, C_TEXT, 255);
        text(&font_ui, px + 130, base(&font_ui, y + 28), steps[i][0], C_TEXT, 255);
        end = text_wrap(&font_small, px + 130, y + 72, 32, steps[i][1], pw - 184, C_MUTED);
        y = end + 18;
    }
    /* only when there is something to say about a folder that was dropped in */
    for (int i = 0; i < nwatch && n < 2; i++)
    {
        static const char *const what[] = { "copying", "ready", "no Windows program inside", "32-bit, not supported yet" };
        char line[200], nm[100];
        if (watch[i].state == W_READY) continue;
        pretty_name(nm, sizeof(nm), watch[i].id);
        snprintf(line, sizeof(line), "%s: %s", nm, what[watch[i].state]);
        disc((float)px + 62, (float)(py + 596 + n * 42), 6, watch[i].state == W_COPYING ? C_HOUSE : C_WARN, 255);
        text_fit(&font_small, px + 84, base(&font_small, py + 596 + n * 42), line, pw - 140, C_TEXT);
        n++;
    }
    if (!n) text_wrap(&font_small, px + 52, py + 600, 32, loose_files ? "There are loose files in the games folder. Unzip each game into a folder of its own." : "64-bit Windows games for now. Own art? Put a cover.png in the folder.", pw - 104, C_FAINT);
}

static void draw_settings(void)
{
    static const char *const names[NSETTINGS] = { "Add games", "Animations", "Sound", "Opening", "Game colours", "Hidden apps", "Look for games again", "Quit to the PS4" };
    static const char *const about[NSETTINGS] = { "", "Motion, floating cards and moving light. Off makes the launcher as light as possible.",
        "The clicks in the menus and the sound of the opening. Games keep their own sound either way.",
        "The hourglass when PCPS4 opens. Any button skips it, and it stays out of the way when you come back from a game.",
        "Lets the light behind a game take that game's colour. Off keeps one colour everywhere.",
        "Shows test apps marked hidden=1 in their pcps4.txt.", "Reads the games folder from scratch. New games are found by themselves, so this is rarely needed.",
        "Closes PCPS4 and goes back to the PS4's own menu." };
    const int on[NSETTINGS] = { 0, opt_motion, opt_sound, opt_intro, opt_tint, opt_hidden, 0, 0 };
    const int px = MARGIN + SET_W + 48, pw = SW - MARGIN - px, ph = NSETTINGS * SET_ROW - 14;
    float e = moving() ? ui.enter : 1;

    split_text(&font_head, MARGIN, 208, "Settings", 900, C_TEXT, ui.enter);
    for (int i = 0; i < NSETTINGS; i++) glass(MARGIN, SET_TOP + i * SET_ROW + (int)((1 - ease_out((e - 0.04f * (float)i) / 0.4f)) * 70), SET_W, SET_ROW - 14, 26, 16);
    if (!ui.in_tabs) fill_rr(MARGIN, SET_TOP + (int)(ui.row.v * SET_ROW + 0.5f), SET_W, SET_ROW - 14, 26, C_TEXT, 255);
    for (int i = 0; i < NSETTINGS; i++)
    {
        int focused = !ui.in_tabs && ui.sel == i, cy = SET_TOP + i * SET_ROW + (SET_ROW - 14) / 2 + (int)((1 - ease_out((e - 0.04f * (float)i) / 0.4f)) * 70);
        text(&font_ui, MARGIN + 40, base(&font_ui, cy), names[i], focused ? C_INK : C_TEXT, 255);
        if (i >= SET_MOTION && i <= SET_HIDDEN)
        {
            fill_rr(MARGIN + SET_W - 124, cy - 23, 88, 46, 23, on[i] ? rgb(52, 180, 116) : focused ? rgb(176, 180, 190) : C_SURFACE_2, 255);
            disc((float)(MARGIN + SET_W - 124 + (on[i] ? 65 : 23)), (float)cy, 18.5f, rgb(255, 255, 255), 255);
        }
    }
    glass(px, SET_TOP, pw, ph, 36, 16);
    if (ui.sel == SET_ADD) add_steps(px, SET_TOP, pw);
    else
    {
        text(&font_head, px + 52, SET_TOP + 84, names[ui.sel < NSETTINGS ? ui.sel : 0], C_TEXT, 255);
        text_wrap(&font_body, px + 52, SET_TOP + 142, 42, about[ui.sel < NSETTINGS ? ui.sel : 0], pw - 104, C_MUTED);
    }
    {
        char buf[64];
        snprintf(buf, sizeof(buf), "PCPS4 launcher %s", LAUNCHER_VERSION);
        text(&font_small, SW - MARGIN - text_width(&font_small, buf), 202, buf, C_FAINT, 255);
    }
}

/* ---- panels -------------------------------------------------------------------- */
static void open_panel(int kind)
{
    Game *g = ngames ? &games[ui.sel] : NULL;
    ui.panel = kind;
    ui.psel = ui.pn = 0;
    ui.panel_t = 0;
    ui.row.v = 0; ui.row.speed = 0;
    ui.ptext[0] = 0;
    if (!g) { ui.panel = P_NONE; return; }
    if (kind == P_MODE)
    {
        snprintf(ui.ptext, sizeof(ui.ptext), "Choose how to run it");
        for (int i = 0; i < g->nmodes; i++) snprintf(ui.pitem[ui.pn++], sizeof(ui.pitem[0]), "%s", g->mode_name[i]);
    }
    else if (kind == P_RISK)
    {
        snprintf(ui.ptext, sizeof(ui.ptext), "This runs several Windows programs at once, which is experimental. If one goes wrong, the PS4 can stop "
                 "responding and may have to be switched off. Save anything you have open first.");
        snprintf(ui.pitem[ui.pn++], sizeof(ui.pitem[0]), "Go back");
        snprintf(ui.pitem[ui.pn++], sizeof(ui.pitem[0]), "Start anyway");
    }
    else if (kind == P_PROBLEM)
    {
        snprintf(ui.ptext, sizeof(ui.ptext), "This game's program isn't there: %s", g->exe);
        snprintf(ui.pitem[ui.pn++], sizeof(ui.pitem[0]), "OK");
    }
    else if (kind == P_OPTIONS)
    {
        snprintf(ui.ptext, sizeof(ui.ptext), "%s", g->exe);
        ui.pval[ui.pn] = 0; snprintf(ui.pitem[ui.pn++], sizeof(ui.pitem[0]), "Play");
        if (g->found) { ui.pval[ui.pn] = 1; snprintf(ui.pitem[ui.pn++], sizeof(ui.pitem[0]), "Choose a different program"); }
        ui.pval[ui.pn] = 2; snprintf(ui.pitem[ui.pn++], sizeof(ui.pitem[0]), "Look for games again");
    }
    else if (kind == P_EXE)
    {
        char path[384];
        snprintf(path, sizeof(path), "%s/%s", LIB_DIR, g->id);
        detect_game(&pick, g->id, path);
        snprintf(ui.ptext, sizeof(ui.ptext), "Which program starts the game?");
        for (int i = 0; i < pick.ncand && ui.pn < 6; i++)
        {
            const char *rel = pick.cand[i] + strlen(path);
            ui.pval[ui.pn] = i;
            snprintf(ui.pitem[ui.pn++], sizeof(ui.pitem[0]), "%.94s", *rel == '/' ? rel + 1 : rel);
        }
        if (!ui.pn) { ui.panel = P_NONE; toast("%s", "No programs found in its folder"); }
    }
}

static int dim_k;
static void dim_rows(int from, int to)
{
    for (size_t i = (size_t)from * SW; i < (size_t)to * SW; i++) canvas[i] = blend(canvas[i], C_INK, dim_k);
}

static void draw_panel(void)
{
    const Game *g = cur();
    const int w = 940, row = 88;
    int h, x = SW / 2 - w / 2, y, ty, lines;
    float k = clamp01(ui.pop.v);
    if (!g) return;
    lines = text_width(&font_body, ui.ptext) / (w - 180) + 1;
    h = 168 + lines * 40 + ui.pn * row + 24;
    y = SH / 2 - h / 2 + (int)((1 - ui.pop.v) * 46);
    dim_k = (int)(168 * k);
    bands(dim_rows, SH);
    glow_rr(x, y, w, h, 36, 70, rgb(0, 0, 0), (int)(150 * k), 0);
    fill_rr(x, y, w, h, 36, C_SURFACE, (int)(252 * k));
    ring_rr(x, y, w, h, 36, 2, rgb(255, 255, 255), (int)(40 * k));
    text_fit(&font_head, x + 56, y + 92, ui.panel == P_RISK ? "Before you start this" : g->name, w - 112, C_TEXT);
    ty = text_wrap(&font_body, x + 56, y + 148, 40, ui.ptext, w - 112, C_MUTED) + 2;
    for (int i = 0; i < ui.pn; i++) fill_rr(x + 36, ty + i * row, w - 72, row - 14, 24, C_SURFACE_2, 255);
    fill_rr(x + 36, ty + (int)(ui.row.v * (float)row + 0.5f), w - 72, row - 14, 24, C_TEXT, 255);
    for (int i = 0; i < ui.pn; i++)
        text_fit(&font_ui, x + 70, base(&font_ui, ty + i * row + (row - 14) / 2), ui.pitem[i], w - 140, i == ui.psel ? C_INK : C_TEXT);
}

/* ---- whole screen ----------------------------------------------------------------- */
/* The mark at any place and size, turned by `turn` (in turns). */
static void mark(float cx, float cy, float half, float turn, int alpha)
{
    float c = wave(turn + 0.25f), sn = wave(turn);
    int reach = (int)(half * 1.05f) + 2;
    for (int y = (int)cy - reach; y <= (int)cy + reach; y++)
        for (int x = (int)cx - reach; x <= (int)cx + reach; x++)
        {
            float px = ((float)x + 0.5f - cx) / half, py = ((float)y + 0.5f - cy) / half, o[3] = { 0 }, a;
            if (x < 0 || y < 0 || x >= SW || y >= SH) continue;
            a = hg_shade(px * c + py * sn, py * c - px * sn, 1.0f / half, 0, 0, 0, 0, o);
            if (a > 0) canvas[y * SW + x] = blend(canvas[y * SW + x], rgb((int)(o[0] * 255), (int)(o[1] * 255), (int)(o[2] * 255)), (int)(a * (float)alpha));
        }
}

static void draw_starting(Game *g, float t)
{
    float s = 340 + 36 * ease_out(t), x = SW / 2 - s / 2, y = 400 - s / 2, flip = ui.time * 0.8f, part = flip - (float)(int)flip;
    stage_light = 0;
    aurora(C_HOUSE, C_HOUSE_2, ui.time, 74);
    glow_rr((int)x, (int)y, (int)s, (int)s, 40, 170, opt_tint ? calm(g->color) : C_HOUSE, 90, 0);
    if (g->cover.px) blit_f(&g->cover, x, y, s, 36, 255);
    else art_flat(g, (int)x, (int)y, (int)s, 36, 255);
    rim((int)x - 1, (int)y - 1, (int)s + 2, (int)s + 2, 37, 2, 120);
    {
        const LFont *f = text_width(&font_title, g->name) <= 1500 ? &font_title : &font_head;
        int w = text_width(f, g->name);
        text_fit(f, w > 1600 ? 160 : SW / 2 - w / 2, 716, g->name, 1600, C_TEXT);
    }
    mark(SW / 2, 830, 34, ((float)((int)flip & 1) + smooth(clamp01(part / 0.55f))) * 0.5f, 255);
    text(&font_body, SW / 2 - text_width(&font_body, "The first launch can take a minute") / 2, 930, "The first launch can take a minute", C_MUTED, 255);
}

static void load_hero(void)
{
    const Game *g = cur();
    Image hero = { 0 };
    char path[384];
    uint32_t *save = canvas;

    ui.hero_for = -1;
    ui.hero_t = 0;
    if (!g || ui.tab > TAB_LIBRARY || !hero_buf) return;
    snprintf(path, sizeof(path), "%s/%s/hero.rgb", LIB_DIR, g->id);
    if (image_load(&hero, path) < 0) return;
    canvas = hero_buf;
    blit_rr(&hero, 0, 0, SW, SH, 1, 255);
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++)
        {
            int a = 130 + (SW - x) * 80 / SW;
            if (y > 560) a += (y - 560) * 80 / 520;
            if (a > 240) a = 240;
            canvas[y * SW + x] = blend(canvas[y * SW + x], rgb(10, 11, 15), a);
        }
    canvas = save;
    free(hero.px);
    ui.hero_for = ui.sel;
}

static void hero_rows(int from, int to)
{
    for (size_t i = (size_t)from * SW; i < (size_t)to * SW; i++) canvas[i] = blend(canvas[i], hero_buf[i], dim_k);
}

static void draw(void)
{
    const Game *g = cur();
    uint32_t a = g && ui.tab <= TAB_LIBRARY && opt_tint ? calm(g->color) : C_HOUSE;
    const float to1[3] = { (float)R(a), (float)G(a), (float)B(a) };

    art_budget = 1;
    stage_col = rgb((int)ui.c1[0], (int)ui.c1[1], (int)ui.c1[2]);
    stage_light = g && ui.tab == TAB_HOME ? (moving() ? ease_out(ui.enter / 0.9f) : 1) : 0;
    for (int i = 0; i < 3; i++)
    {
        if (moving()) follow(&ui.c1[i], to1[i], 5, 1.0f / 60);
        else ui.c1[i] = to1[i];
    }
    if (ui.hero_for == ui.sel && ui.tab <= TAB_LIBRARY && ui.hero_t >= 1) memcpy(canvas, hero_buf, FB_BYTES);
    else
    {
        aurora(C_HOUSE, C_HOUSE_2, moving() ? ui.time : 8, 74);
        if (ui.hero_for == ui.sel && ui.tab <= TAB_LIBRARY)
        {
            dim_k = (int)(255 * smooth(ui.hero_t));
            bands(hero_rows, SH);
        }
    }
    switch (ui.tab)
    {
    case TAB_HOME: draw_home(); break;
    case TAB_LIBRARY: draw_library(); break;
    case TAB_SETTINGS: draw_settings(); break;
    }
    draw_top_bar();
    if (ui.panel) draw_panel();
    draw_bottom_bar();
}

/* Advances everything that moves. */
static void tick(float dt)
{
    float want;
    ui.time += dt;
    if (ui.time > 3600) ui.time -= 3600;
    ui.enter += dt; ui.title_t += dt; ui.focus_t += dt; ui.panel_t += dt; ui.idle += dt;
    if (ui.hero_for == ui.sel) ui.hero_t = moving() ? fmin2(1, ui.hero_t + dt * 2.5f) : 1;
    if (ui.toast_t > 0) ui.toast_t -= dt;
    if (ui.tab == TAB_HOME)
    {
        want = ui.sel > 3 ? (float)(ui.sel - 3) : 0;
        if (ngames <= 8) want = 0;
        else if (want > (float)(ngames - 8)) want = (float)(ngames - 8);
    }
    else
    {
        int row = ui.sel / LIB_COLS;
        want = row > 0 ? (float)(row - 1) : 0;
        if (ui.tab == TAB_LIBRARY && row <= 1 ) want = 0;
    }
    if (moving())
    {
        follow(&ui.scroll, want, 13, dt);
        spring(&ui.sp_focus, (float)ui.sel, 190, 25, dt);
        spring(&ui.lift, ui.in_tabs ? 0 : 1, 420, 27, dt);
        spring(&ui.pop, ui.panel ? 1 : 0, 420, 34, dt);
        spring(&ui.row, (float)(ui.panel ? ui.psel : ui.sel), 520, 38, dt);
        spring(&ui.tab_x, ui.tab_to, 360, 32, dt);
        spring(&ui.tab_w, ui.tabw_to, 360, 32, dt);
    }
    else
    {
        ui.scroll = want; ui.sp_focus.v = (float)ui.sel; ui.lift.v = ui.in_tabs ? 0 : 1; ui.pop.v = ui.panel != 0;
        ui.row.v = (float)(ui.panel ? ui.psel : ui.sel); ui.tab_x.v = ui.tab_to; ui.tab_w.v = ui.tabw_to;
        ui.sp_focus.speed = ui.lift.speed = ui.pop.speed = ui.row.speed = ui.tab_x.speed = ui.tab_w.speed = 0;
    }
    if (fabs2(ui.sp_focus.v - (float)ui.sel) > 4) ui.sp_focus.v = (float)ui.sel + (ui.sp_focus.v > (float)ui.sel ? 4 : -4);
    ui.focus = ui.sp_focus.v < 0 ? 0 : ui.sp_focus.v;
}

static void focus_game(int i)
{
    if (i < 0 || i >= ngames || (i == ui.sel && ui.hero_for == i)) return;
    ui.sel = i;
    ui.title_t = ui.focus_t = 0;
    ui.lift.v = 0.25f; ui.lift.speed = 0;
    load_hero();
}

static void set_tab(int tab)
{
    ui.tab = (tab + NTABS) % NTABS;
    ui.sel = 0;
    ui.scroll = ui.focus = 0;
    ui.sp_focus.v = ui.sp_focus.speed = 0;
    ui.row.v = 0;
    ui.enter = ui.title_t = ui.focus_t = 0;
    load_hero();
}

static void rescan(const char *keep)
{
    char id[128] = "";
    const Game *g = cur();
    if (keep) snprintf(id, sizeof(id), "%s", keep);
    else if (g && ui.tab <= TAB_LIBRARY) snprintf(id, sizeof(id), "%s", g->id);
    ui.panel = P_NONE;
    scan_library();
    if (ui.tab > TAB_LIBRARY) return;
    ui.sel = 0;
    for (int i = 0; id[0] && i < ngames; i++) if (!strcmp(games[i].id, id)) ui.sel = i;
    if (!ngames) ui.in_tabs = 1;
    load_hero();
}

#ifndef PCPS4_CMDLINE
#define PCPS4_CMDLINE "/data/pcps4_cmdline.txt"
#define PCPS4_ENV "/data/pcps4_env.txt"
#endif
/* ---- launch mode picker ---------------------------------------------------- */
static int last_mode(const Game *g)
{
    char path[384];
    int m = 0;
    FILE *f;
    snprintf(path, sizeof(path), "%s/%s/last_mode.txt", LIB_DIR, g->id);
    if ((f = fopen(path, "r"))) { if (fscanf(f, "%d", &m) != 1) m = 0; fclose(f); }
    return (m >= 0 && m < g->nmodes) ? m : 0;
}

/* ---- launch ---------------------------------------------------------------- */
static int write_launch_files(const Game *g, int mode)
{
    FILE *out, *in;
    char line[512];

    if (g->steam)
    {
        char current[sizeof(g->exe)];
        if (!steam_exe(g->id + 6, current, sizeof(current)) || strcmp(current, g->exe)) return -1;
    }
    if (!(out = fopen(PCPS4_CMDLINE, "w"))) return -1;
    fprintf(out, "%s\n", g->exe);
    for (int i = 0; i < g->nargs; i++) fprintf(out, "%s\n", g->args[i]);
    if (mode >= 0 && mode < g->nmodes)
        for (int i = 0; i < g->mode_nargs[mode]; i++) fprintf(out, "%s\n", g->mode_args[mode][i]);
    fclose(out);

    if (!(out = fopen(PCPS4_ENV, "w"))) return -1;
    if ((in = fopen(PCPS4_ROOT "/env_common.txt", "r")))
    {
        while (fgets(line, sizeof(line), in)) fputs(line, out);
        fclose(in);
        fputc('\n', out);
    }
    for (int i = 0; i < g->nenvs; i++) fprintf(out, "%s\n", g->envs[i]);
    if (mode >= 0 && mode < g->nmodes)
        for (int i = 0; i < g->mode_nenvs[mode]; i++) fprintf(out, "%s\n", g->mode_envs[mode][i]);
    fclose(out);
    if (mode >= 0)
    {
        char path[384];
        snprintf(path, sizeof(path), "%s/%s/last_mode.txt", LIB_DIR, g->id);
        if ((out = fopen(path, "w"))) { fprintf(out, "%d\n", mode); fclose(out); }
    }
    remember_played(g);
    return 0;
}


/* A program on the same network (over FTP) can ask for a launch by writing one game folder id to this file. The id is
 * matched against the scanned library, never treated as a path. It goes through the same checks as a press of Cross:
 * a game whose program is missing is refused, and one that can lock the console up is only started when the file's
 * second line says risk=accepted. A refused request is removed, so it cannot fire later by surprise; one that matches
 * nothing is left in place, as it may be for a game that is still being copied. */
#define AUTO_LAUNCH_FILE PCPS4_ROOT "/auto_launch.txt"

static int poll_auto_launch(int *out)
{
    char id[sizeof(games[0].id)], more[64] = "";
    FILE *f;

    if (!(f = fopen(AUTO_LAUNCH_FILE, "r"))) return 0;
    if (!fgets(id, sizeof(id), f)) { fclose(f); return 0; }
    if (!fgets(more, sizeof(more), f)) more[0] = 0;
    fclose(f);
    trim(id);
    trim(more);
    if (!id[0]) return 0;
    for (int i = 0; i < ngames; i++)
        if (!strcmp(games[i].id, id))
        {
            const int mode = games[i].nmodes >= 1 ? last_mode(&games[i]) : -1;
            const int risky = is_risky(&games[i], mode);
            if (games[i].state != ST_OK || (risky && strcmp(more, "risk=accepted")))
            {
                llog("auto launch refused (state %ld, experimental %ld)", games[i].state, risky);
                remove(AUTO_LAUNCH_FILE);
                toast(games[i].state != ST_OK ? "%s: program missing" : "%s needs to be started by hand", games[i].name);
                return 0;
            }
            if (write_launch_files(&games[i], mode) < 0) return 0;
            if (remove(AUTO_LAUNCH_FILE) < 0) llog("auto launch consume failed", 0, 0);
            *out = i;
            return 1;
        }
    return 0;
}

/* Remembers a hand-picked program in the game's own folder, unless the owner wrote a pcps4.txt. */
static void choose_exe(Game *g, const char *exe)
{
    char path[384];
    struct stat st;
    snprintf(path, sizeof(path), "%s/%s/pcps4.txt", LIB_DIR, g->id);
    snprintf(g->exe, sizeof(g->exe), "%s", exe);
    if (stat(path, &st) || g->found) remember_exe(g->id, exe);
    free_art(g);
    g->art_tried = 0;
    lib_gen++;
    toast("%s", "Program changed");
}

/* ---- input ----------------------------------------------------------------- */
enum { DO_NOTHING = -1, DO_LAUNCH = 0, DO_QUIT = 1 };

/* Starting a game asks first when there is something to ask. `step`: 0 from the top, 1 mode chosen, 2 warning read. */
static int start_game(int step)
{
    Game *g = ngames ? &games[ui.sel] : NULL;
    if (!g) return DO_NOTHING;
    if (g->state == ST_NO_EXE) { open_panel(P_PROBLEM); return DO_NOTHING; }
    if (step < 1)
    {
        ui.mode = g->nmodes == 1 ? 0 : -1;
        if (g->nmodes >= 2) { open_panel(P_MODE); ui.psel = last_mode(g); return DO_NOTHING; }
    }
    if (step < 2 && is_risky(g, ui.mode)) { open_panel(P_RISK); return DO_NOTHING; }
    ui.panel = P_NONE;
    if (write_launch_files(g, ui.mode) == 0) return DO_LAUNCH;
    toast("%s", "Couldn't save the launch settings");
    return DO_NOTHING;
}

static int handle_panel(uint32_t pressed)
{
    Game *g = &games[ui.sel];
    if (pressed & B_UP) ui.psel = (ui.psel + ui.pn - 1) % ui.pn;
    if (pressed & B_DOWN) ui.psel = (ui.psel + 1) % ui.pn;
    if (pressed & B_CIRCLE) { ui.panel = P_NONE; return DO_NOTHING; }
    if (!(pressed & B_CROSS)) return DO_NOTHING;
    switch (ui.panel)
    {
    case P_MODE: ui.mode = ui.psel; return start_game(1);
    case P_RISK: if (ui.psel == 1) return start_game(2); ui.panel = P_NONE; break;
    case P_EXE: choose_exe(g, pick.cand[ui.pval[ui.psel]]); ui.panel = P_NONE; break;
    case P_OPTIONS:
        if (ui.pval[ui.psel] == 0) return start_game(0);
        if (ui.pval[ui.psel] == 1) { open_panel(P_EXE); break; }
        rescan(NULL);
        toast("%s", "Library refreshed");
        break;
    default: ui.panel = P_NONE;
    }
    return DO_NOTHING;
}

static int handle_keys(uint32_t pressed)
{
    ui.idle = 0;
    if (ui.panel) return handle_panel(pressed);
    if ((pressed & B_SQUARE) && ui.tab <= TAB_LIBRARY) { set_tab(TAB_SETTINGS); ui.in_tabs = 0; return DO_NOTHING; }
    if (pressed & B_L1) { set_tab(ui.tab + NTABS - 1); return DO_NOTHING; }
    if (pressed & B_R1) { set_tab(ui.tab + 1); return DO_NOTHING; }

    if (ui.in_tabs)
    {
        if (pressed & B_LEFT) set_tab(ui.tab + NTABS - 1);
        if (pressed & B_RIGHT) set_tab(ui.tab + 1);
        if ((pressed & (B_DOWN | B_CROSS)) && (ui.tab == TAB_SETTINGS || (ui.tab <= TAB_LIBRARY && ngames))) { ui.in_tabs = 0; ui.focus_t = 0; }
    }
    else if (ui.tab == TAB_HOME && ngames)
    {
        if (pressed & B_RIGHT) focus_game(ui.sel + 1);
        if (pressed & B_LEFT) focus_game(ui.sel - 1);
        if (pressed & B_UP) ui.in_tabs = 1;
        if (pressed & B_CROSS) return start_game(0);
        if (pressed & (B_TRIANGLE | B_OPTIONS)) { open_panel(P_OPTIONS); return DO_NOTHING; }
    }
    else if (ui.tab == TAB_LIBRARY && ngames)
    {
        if ((pressed & B_RIGHT) && ui.sel + 1 < ngames && (ui.sel + 1) % LIB_COLS) focus_game(ui.sel + 1);
        if ((pressed & B_LEFT) && ui.sel % LIB_COLS) focus_game(ui.sel - 1);
        if ((pressed & B_DOWN) && ui.sel / LIB_COLS < (ngames - 1) / LIB_COLS) focus_game(ui.sel + LIB_COLS < ngames ? ui.sel + LIB_COLS : ngames - 1);
        if (pressed & B_UP) { if (ui.sel >= LIB_COLS) focus_game(ui.sel - LIB_COLS); else ui.in_tabs = 1; }
        if (pressed & B_CROSS) return start_game(0);
        if (pressed & (B_TRIANGLE | B_OPTIONS)) { open_panel(P_OPTIONS); return DO_NOTHING; }
    }
    else if (ui.tab == TAB_SETTINGS)
    {
        if (pressed & B_UP) { if (ui.sel) ui.sel--; else ui.in_tabs = 1; }
        if ((pressed & B_DOWN) && ui.sel + 1 < NSETTINGS) ui.sel++;
        if (pressed & B_CROSS)
        {
            if (ui.sel == SET_MOTION) { opt_motion = !opt_motion; ui.lite = 0; save_config(); sound_play(opt_motion ? SND_ON : SND_OFF, 0, 100); }
            if (ui.sel == SET_SOUND) { if (opt_sound) sound_play(SND_OFF, 0, 100); opt_sound = !opt_sound; save_config(); if (opt_sound) sound_play(SND_ON, 0, 100); }
            if (ui.sel == SET_INTRO) { opt_intro = !opt_intro; save_config(); sound_play(opt_intro ? SND_ON : SND_OFF, 0, 100); }
            if (ui.sel == SET_TINT) { opt_tint = !opt_tint; save_config(); sound_play(opt_tint ? SND_ON : SND_OFF, 0, 100); }
            if (ui.sel == SET_HIDDEN) { opt_hidden = !opt_hidden; save_config(); scan_library(); sound_play(opt_hidden ? SND_ON : SND_OFF, 0, 100); }
            if (ui.sel == SET_RESCAN) { scan_library(); toast("%s", ngames == 1 ? "1 game found" : "Library refreshed"); }
            if (ui.sel == SET_QUIT) return DO_QUIT;
        }
    }
    else if (pressed & B_UP) ui.in_tabs = 1;

    if ((pressed & B_CIRCLE) && !ui.in_tabs) ui.in_tabs = 1;
    return DO_NOTHING;
}

/* One press, one sound: it is chosen from what the press changed. */
static int handle(uint32_t pressed)
{
    const int tab = ui.tab, sel = ui.sel, tabs = ui.in_tabs, panel = ui.panel, psel = ui.psel, dirs = (pressed & (B_LEFT | B_RIGHT | B_UP | B_DOWN)) != 0;
    int r = handle_keys(pressed), pan = 0;
    if (r == DO_LAUNCH) { sound_play(SND_LAUNCH, 0, 100); return r; }
    if (ui.tab <= TAB_LIBRARY && !ui.panel)
        pan = ui.tab == TAB_HOME ? (int)(((float)ui.sel - ui.scroll) * 22) - 90 : (ui.sel % LIB_COLS) * 34 - 85;
    if (pan > 80) pan = 80;
    if (pan < -80) pan = -80;
    if (ui.panel != panel) sound_play(ui.panel == P_RISK ? SND_WARN : ui.panel ? SND_OPEN : SND_BACK, 0, 100);
    else if (ui.panel && ui.psel != psel) sound_move(0);
    else if (ui.tab != tab) sound_play(SND_TAB, 0, 100);
    else if (ui.in_tabs != tabs) sound_play(ui.in_tabs ? SND_BACK : SND_OPEN, 0, 80);
    else if (ui.sel != sel) sound_move(pan);
    else if (dirs && !(pressed & B_CROSS)) sound_play(SND_EDGE, 0, 100);
    return r;
}

/* New folders show up by themselves. */
static void watch_folders(uint64_t now)
{
    const char *ready;
    if (frame_no % 120 == 60 && !ui.panel && library_hash() != lib_hash) rescan(NULL);
    if (frame_no % 30 == 0 && nwatch && !ui.panel && (ready = poll_watch(now)))
    {
        char id[128], nm[128];
        snprintf(id, sizeof(id), "%s", ready);
        pretty_name(nm, sizeof(nm), id);
        rescan(NULL);
        toast("%s is ready to play", nm);
        sound_play(SND_READY, 0, 100);
        if (ngames == 1 && ui.tab == TAB_HOME) ui.in_tabs = 0;
    }
}

/* ---- the opening ------------------------------------------------------------- */
/* Liquid metal gathers into the hourglass, settles, and the view flies through its waist into the launcher.
 * The launcher's first picture is ready beforehand (home), so nothing is waited for. */
#define INTRO_LEN 2.55f
#define IW (SW / 2)
#define IH (SH / 2)
static struct { uint32_t *home, *half; float t, size, liquid, metal, split, open, zoom, metal_left, show; int full; } in;

static inline float span(float t, float a, float b) { return clamp01((t - a) / (b - a)); }

static void intro_rows(int from, int to)        /* half size, while the whole screen is involved */
{
    const float k = in.zoom;
    for (int y = from; y < to; y++)
    {
        int xa = 0, xb = IW;
        float vy = (((float)y + 0.5f) * 2 - SH / 2) / in.size;
        memset(in.half + (size_t)y * IW, 0, IW * 4);
        if (in.liquid < 0.002f)
        {
            int r = (int)(hg_reach(vy) * in.size * 0.5f) + 2;
            if (fabs2(vy) > HG_H + 0.03f) continue;
            if (r < IW / 2) { xa = IW / 2 - r; xb = IW / 2 + r; }
        }
        for (int x = xa; x < xb; x++)
        {
            float X = ((float)x + 0.5f) * 2 - SW / 2, Y = ((float)y + 0.5f) * 2 - SH / 2, u = X / in.size, v = Y / in.size, c[3] = { 0 }, a, w;
            int ch[3] = { 0, 0, 0 };
            float d = in.open > 0 ? -hg_dist(u, v) * in.size : 0, bend = in.open > 0 ? clamp01(1 - d / 150) : 1;
            bend = bend * bend;                                        /* the metal thins to a lens, then to nothing */
            w = in.open * (1 - bend * in.metal_left);
            if (w > 0.996f && d > 2) a = 1;
            else a = in.open > 0 && d < -3 ? 0 : hg_shade(u, v, 2.0f / in.size, in.t, in.liquid, in.metal, in.split, c);
            if (a > 0 && w <= 0.004f) for (int q = 0; q < 3; q++) ch[q] = (int)(c[q] * 255 * a * in.show);
            else if (a > 0)
            {
                for (int q = 0; q < 3; q++)
                {
                    float z = 1 / (1 + (0.30f + 0.05f * (float)(q - 1)) * (1 - k)), b = 1 - bend * 0.16f * (float)(q + 1) * (1 - k);
                    int hx = (int)(X * z * b) + SW / 2, hy = (int)(Y * z * b) + SH / 2, h;
                    hx = hx < 0 ? 0 : hx >= SW ? SW - 1 : hx; hy = hy < 0 ? 0 : hy >= SH ? SH - 1 : hy;
                    h = (int)(in.home[(size_t)hy * SW + hx] >> (16 - 8 * q) & 255);
                    ch[q] = (int)(((float)h * w + c[q] * 255 * (1 - w)) * a);
                }
            }
            in.half[(size_t)y * IW + x] = rgb(ch[0], ch[1], ch[2]);
        }
    }
}

static void intro_grow(int from, int to)        /* half size to full, smoothed */
{
    for (int y = from; y < to; y++)
    {
        const uint32_t *p = in.half + (size_t)(y / 2) * IW, *q = (y & 1) && y / 2 + 1 < IH ? p + IW : p;
        uint32_t *o = canvas + (size_t)y * SW;
        for (int x = 0; x < IW; x++)
        {
            uint32_t a = mix2(p[x], q[x], 128), b = x + 1 < IW ? mix2(p[x + 1], q[x + 1], 128) : a;
            o[x * 2] = a; o[x * 2 + 1] = mix2(a, b, 128);
        }
    }
}

static void intro_mark(int from, int to)        /* full size, while the mark is small */
{
    for (int y = from; y < to; y++)
    {
        uint32_t *o = canvas + (size_t)y * SW;
        int reach = (int)(in.size * 0.95f), xa = SW / 2 - reach < 0 ? 0 : SW / 2 - reach, xb = SW / 2 + reach > SW ? SW : SW / 2 + reach;
        memset(o, 0, SW * 4);
        if (fabs2((float)y - SH / 2) > in.size * 1.15f) continue;
        for (int x = xa; x < xb; x++)
        {
            float u = ((float)x + 0.5f - SW / 2) / in.size, v = ((float)y + 0.5f - SH / 2) / in.size, c[3] = { 0 }, a = hg_shade(u, v, 1 / in.size, in.t, in.liquid, in.metal, in.split, c);
            a *= in.show;
            if (a > 0) o[x] = rgb((int)(c[0] * a * 255), (int)(c[1] * a * 255), (int)(c[2] * a * 255));
        }
    }
}

static void intro_draw(float t)
{
    float fly = span(t, 1.50f, INTRO_LEN), f = fly * fly * (0.35f + 0.65f * fly), b;
    in.t = t;
    in.liquid = 1.25f * (1 - ease_out(span(t, 0, 1.05f)));
    in.metal = 1 - 0.55f * smooth(span(t, 0.95f, 1.5f)) * (1 - fly);
    in.split = 0.30f + 0.9f * (1 - ease_out(span(t, 0, 1.0f))) + 1.5f * fly;
    in.open = smooth(span(t, 1.62f, 2.10f));
    in.zoom = ease_out(fly);
    in.metal_left = 1 - smooth(span(t, 2.0f, INTRO_LEN));
    in.show = smooth(span(t, 0, 0.35f));
    b = 250 + 26 * ease_out(span(t, 0, 1.4f));
    /* exponential: the same sense of speed from far away to right through it */
    in.size = b;
    for (int i = 0; i < 24; i++) in.size *= 1 + f * 0.178f;
    if (in.size < 420 && in.full)
    {
        uint64_t t0 = sceKernelGetProcessTime();
        bands(intro_mark, SH);
        if (sceKernelGetProcessTime() - t0 > 24000) in.full = 0;
    }
    else { bands(intro_rows, IH); bands(intro_grow, SH); }
    {
        float k = smooth(span(t, 0.85f, 1.2f)) * (1 - span(t, 1.46f, 1.6f));
        if (k > 0) text(&font_head, SW / 2 - text_width(&font_head, "PCPS4") / 2, 880 + (int)((1 - ease_out(span(t, 0.85f, 1.3f))) * 16), "PCPS4", C_TEXT, (int)(k * 235));
    }
}

/* Plays only when PCPS4 is opened, not on the way back from a game. */
#define RUN_MARK PCPS4_ROOT "/in_game.txt"
static int intro_wanted(void)
{
    FILE *f = fopen(RUN_MARK, "r");
    if (f) { fclose(f); remove(RUN_MARK); return 0; }
    return opt_intro && opt_motion;
}

static int intro_begin(void)
{
    in.home = malloc(FB_BYTES);
    in.half = malloc((size_t)IW * IH * 4);
    in.full = 1;
    if (!in.home || !in.half) { free(in.home); free(in.half); in.home = in.half = NULL; return 0; }
    ui.enter = ui.title_t = ui.focus_t = 9;
    ui.lift.v = !ui.in_tabs;
    for (int i = 0; i < 8; i++) { tick(1.0f / 60); draw(); }      /* loads the first covers as well */
    ui.enter = ui.title_t = ui.focus_t = 9;
    draw();
    memcpy(in.home, canvas, FB_BYTES);
    return 1;
}

static void intro_end(void)
{
    free(in.home);
    free(in.half);
    in.home = in.half = NULL;
    ui.enter = ui.title_t = ui.focus_t = 9;
}

/* ---- entry ----------------------------------------------------------------- */
static void launcher_init(void)
{
    char name[32];
    memcpy(name, ui.user, sizeof(name));
    memset(&ui, 0, sizeof(ui));
    memcpy(ui.user, name, sizeof(name));
    ui.hero_for = -1;
    nwatch = 0;
    load_config();
    scan_library();
    ui.in_tabs = !ngames;
    for (int i = 0; i < 3; i++) { ui.c1[i] = 60; ui.c2[i] = 60; }
    load_hero();
}

__attribute__((visibility("default"))) int pcps4_launcher_run(void)
{
    int32_t user = 0, pad = -1;
    int result = -1, hold = 0, slow = 0, auto_game = 0;
    uint32_t prev = ~0u;
    uint64_t last, now_us;

    remove(PCPS4_ROOT "/launcher.log");
    splash_hidden = 0;
    llog("launcher %ld start", 3, 0);
    if (!(games = calloc(MAX_GAMES, sizeof(Game)))) { llog("calloc games failed (%ld bytes)", (long)(MAX_GAMES * sizeof(Game)), 0); return -1; }
    if (!(canvas = malloc(FB_BYTES))) { llog("malloc of %ld bytes failed", (long)FB_BYTES, 0); goto out; }
    hero_buf = malloc(FB_BYTES);      /* optional: without it games just have no full-screen art */
    if (video_open() < 0) goto out;
    llog("video up", 0, 0);
    pool_start();
    sound_start();

    sceUserServiceInitialize(NULL);
    scePadInit();
    {
        int32_t r = sceUserServiceGetInitialUser(&user);
        if (r >= 0)
        {
            pad = scePadOpen(user, 0, 0, NULL);
            sceUserServiceGetUserName(user, ui.user, sizeof(ui.user) - 1);
        }
        llog("user 0x%lx, pad open -> 0x%lx", r >= 0 ? (unsigned)user : (unsigned)r, (unsigned)pad);
    }
    launcher_init();
    if (intro_wanted() && intro_begin())
    {
        uint64_t t0 = sceKernelGetProcessTime();
        int frames = 0;
        sound_play(SND_INTRO, 0, 100);
        uint32_t held = ~0u;
        for (;;)
        {
            float t = (float)(sceKernelGetProcessTime() - t0) / 1000000.0f;
            PadData pd;
            memset(&pd, 0, sizeof(pd));
            if (pad >= 0 && scePadReadState(pad, &pd) >= 0)
            {
                if (held == ~0u) held = pd.buttons;
                if (pd.buttons & ~held) { sound_fade(SND_INTRO); break; }      /* any button skips it */
                held = pd.buttons;
            }
            if (t >= INTRO_LEN) break;
            intro_draw(t);
            present();
            frames++;
        }
        llog("opening: %ld frames", frames, 0);
        intro_end();
    }
    last = sceKernelGetProcessTime();

    for (frame_no = 0;; frame_no++)
    {
        PadData pd;
        uint32_t now = 0, pressed;
        const uint32_t dirs = B_LEFT | B_RIGHT | B_UP | B_DOWN;
        float dt;
        int r;

        memset(&pd, 0, sizeof(pd));
        /* Started again straight after a game, the console may not have
         * released the controller yet: keep trying to open it. */
        if (pad < 0 && frame_no % 30 == 0)
        {
            if (!user) sceUserServiceGetInitialUser(&user);
            pad = scePadOpen(user, 0, 0, NULL);
            if (frame_no % 300 == 0 || pad >= 0) llog("pad retry at frame %ld -> 0x%lx", frame_no, (unsigned)pad);
        }
        if (pad >= 0 && scePadReadState(pad, &pd) >= 0)
        {
            now = pd.buttons;
            if (pd.lx < 50) now |= B_LEFT;
            if (pd.lx > 205) now |= B_RIGHT;
            if (pd.ly < 50) now |= B_UP;
            if (pd.ly > 205) now |= B_DOWN;
        }
        if (prev == ~0u) prev = now;   /* buttons held at start (the Cross that opened the app) don't count */
        pressed = now & ~prev;
        if (now & dirs) { if (++hold > 22 && hold % 6 == 0) pressed |= now & dirs; }
        else hold = 0;
        prev = now;

        now_us = sceKernelGetProcessTime();
        dt = (float)(now_us - last) / 1000000.0f;
        last = now_us;
        dt = dt < 0.001f ? 0.001f : dt > 0.05f ? 0.05f : dt;

        r = pressed ? handle(pressed) : DO_NOTHING;
        if (r == DO_QUIT) { result = 1; break; }
        if (frame_no % 15 == 0 && poll_auto_launch(&auto_game))
        {
            llog("auto launch accepted (game %ld)", auto_game, 0);
            ui.sel = auto_game;
            sound_play(SND_LAUNCH, 0, 100);
            r = DO_LAUNCH;
        }
        if (r == DO_LAUNCH)
        {
            Game *g = &games[ui.sel];
            if (!g->cover.px && !g->art_tried) load_art(g);
            { FILE *f = fopen(RUN_MARK, "w"); if (f) { fputs(g->id, f); fclose(f); } }
            {
                uint64_t t0 = sceKernelGetProcessTime();
                float t = 0;
                do      /* long enough for the start sound to be heard; the game's own audio comes next */
                {
                    ui.time += 1.0f / 60;
                    draw_starting(g, t / 0.55f);
                    present();
                    t = (float)(sceKernelGetProcessTime() - t0) / 1000000.0f;
                } while (t < (moving() ? 0.95f : snd.on && opt_sound ? 0.5f : 0.03f));
            }
            present();
            result = 0;
            break;
        }
        watch_folders(now_us);
        tick(dt);

        /* Every frame while things move; a calm screen is redrawn now and then to keep the console cool. */
        if (pressed || (moving() && (ui.idle < 45 || frame_no % 4 == 0)) || ui.enter < 1 || ui.toast_t > 0 || frame_no % 60 == 0 || ui.hero_t < 1)
        {
            uint64_t t0 = sceKernelGetProcessTime();
            draw();
            t0 = sceKernelGetProcessTime() - t0;
            present();
            if (frame_no < 1200 && frame_no % 200 == 120) llog("frame drawn in %ld us (frame %ld)", (long)t0, frame_no);
            /* too slow for too long (2 seconds over 28 ms): drop the moving light, keep everything else */
            slow = t0 > 28000 ? slow + 1 : slow > 0 ? slow - 1 : 0;
            if (slow > 120 && !ui.lite) { ui.lite = 1; llog("frames take %ld us: calmer effects", (long)t0, 0); }
        }
        else sceKernelUsleep(16000);
    }

out:
    llog("launcher exit, result %ld", result, 0);
    sound_end();
    pool_stop();
    if (pad >= 0) scePadClose(pad);
    video_close();
    free_library();
    free(canvas);
    free(hero_buf);
    free(stk);
    free(stk_run);
    free(games);
    stk = NULL;
    stk_run = NULL;
    stk_key.ready = 0;
    canvas = hero_buf = NULL;
    games = NULL;
    return result;
}
