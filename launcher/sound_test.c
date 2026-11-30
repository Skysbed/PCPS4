/* Runs the real sound thread against a pretend console port: start, play from several places, stop, start again. */
#include <unistd.h>
#define OWN_DLSYM
#include "preview_stubs.h"
static int opened, closed, grains, loud;
static int32_t t_init(void) { return 0; }
static int32_t t_open(int32_t u, int32_t t, int32_t i, uint32_t l, uint32_t r, uint32_t p) { opened++; return l == 256 && r == 48000 && p == 1 && u == 0xff ? 7 : -1; }
static int32_t t_out(int32_t h, const void *p) { const int16_t *s = p; if (!p) return 0; grains++; for (int i = 0; i < 512; i++) if (s[i] > loud) loud = s[i]; usleep(1000); return 0; }
static int32_t t_vol(int32_t h, int32_t f, int32_t *v) { return 0; }
static int32_t t_close(int32_t h) { closed++; return 0; }
int32_t sceKernelDlsym(int32_t h, const char *n, void **a)
{ *a = strstr(n, "Init") ? (void *)t_init : strstr(n, "Open") ? (void *)t_open : strstr(n, "Volume") ? (void *)t_vol : strstr(n, "Close") ? (void *)t_close : (void *)t_out; return 0; }
int main(void)
{
    for (int round = 0; round < 3; round++)
    {
        sound_start();
        if (!snd.on) { printf("did not start\n"); return 1; }
        for (int i = 0; i < 400; i++) { sound_play(i % NSOUNDS, i % 200 - 100, 100); if (i % 50 == 0) sound_fade(i % 100 ? -1 : SND_INTRO); usleep(700); }
        sound_end();
    }
    printf("opened %d closed %d grains %d peak %d (limit 32767)\n", opened, closed, grains, loud);
    return opened != closed;
}
