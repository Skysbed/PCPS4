#include "preview_stubs.h"
static void dump(const char *dir, const char *name)
{
    static unsigned char row[SW * 3];
    int pipe = !strcmp(dir, "-");          /* "-": straight into a video encoder, nothing is written to disk */
    char path[512]; snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
    FILE *f = pipe ? stdout : fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(1); }
    fprintf(f, "P6 %d %d 255\n", SW, SH);
    for (int y = 0; y < SH; y++)
    {
        for (int x = 0; x < SW; x++) { uint32_t c = canvas[y * SW + x]; row[x * 3] = c >> 16; row[x * 3 + 1] = c >> 8; row[x * 3 + 2] = c; }
        if (fwrite(row, 3, SW, f) != SW) { fprintf(stderr, "disk full\n"); exit(1); }
    }
    if (!pipe) fclose(f);
}
static FILE *wav;
static void audio_frame(void)      /* the launcher's own mixer, one video frame's worth */
{
    int16_t o[GRAIN * 2];
    for (int left = 800; left > 0 && wav; left -= GRAIN)
    {
        int n = left < GRAIN ? left : GRAIN;
        pthread_mutex_lock(&snd.m); sound_mix(o, n); pthread_mutex_unlock(&snd.m);
        fwrite(o, 4, (size_t)n, wav);
    }
}
static double worst;
static void run(int frames)
{
    for (int i = 0; i < frames; i++)
    {
        uint64_t t = sceKernelGetProcessTime();
        frame_no++; tick(1.0f / 60); draw();
        t = sceKernelGetProcessTime() - t;
        if (t > worst) worst = (double)t;
    }
}
static void press(uint32_t b) { handle(b); }
int main(int argc, char **argv)
{
    const char *out = argv[1];
    int film = argc > 2 && !strcmp(argv[2], "film");
    games = calloc(MAX_GAMES, sizeof(Game)); canvas = malloc(FB_BYTES); hero_buf = malloc(FB_BYTES);
    snprintf(ui.user, sizeof(ui.user), "Player");
    pool_start();
    launcher_init();
    fprintf(stderr, "games %d, watching %d\n", ngames, nwatch);
    if (film)
    {
        char n[32]; int k = 0;
pthread_mutex_init(&snd.m, NULL); snd.on = 1; wav = argc > 3 ? fopen(argv[3], "wb") : NULL;
#define SHOOT(c) for (int q = 0; q < (c); q++) { audio_frame(); run(1); snprintf(n, sizeof(n), "f%04d", k++); dump(out, n); }
        if (intro_begin()) { sound_play(SND_INTRO, 0, 100); for (float t = 0; t < INTRO_LEN; t += 1.0f / 60) { audio_frame(); intro_draw(t); snprintf(n, sizeof(n), "f%04d", k++); dump(out, n); } intro_end(); }
        SHOOT(80) press(B_RIGHT); SHOOT(40) press(B_RIGHT); SHOOT(40) press(B_RIGHT); SHOOT(45) press(B_LEFT); SHOOT(40)
        press(B_R1); SHOOT(45) press(B_RIGHT); SHOOT(14) press(B_RIGHT); SHOOT(14) press(B_DOWN); SHOOT(30) press(B_R1); SHOOT(30) press(B_DOWN); SHOOT(26) press(B_DOWN); SHOOT(20) press(B_DOWN); SHOOT(20) press(B_DOWN); SHOOT(30)
        press(B_R1); ui.in_tabs = 0; SHOOT(40)
        ui.sel = 0; press(B_LEFT); SHOOT(30) press(B_CROSS); SHOOT(60) press(B_DOWN); SHOOT(20) press(B_CROSS); ui.sel = 0; for (int i = 0; i < 95; i++) { audio_frame(); ui.time += 1.0f / 60; draw_starting(&games[ui.sel], (float)i / 34); snprintf(n, sizeof(n), "f%04d", k++); dump(out, n); }
        if (wav) fclose(wav);
        return 0;
    }
    if (argc > 2 && !strcmp(argv[2], "time"))
    {
#define T(label, n, code) { uint64_t a = sceKernelGetProcessTime(); for (int q = 0; q < n; q++) { code; } printf("%-28s %6.2f ms\n", label, (double)(sceKernelGetProcessTime() - a) / n / 1000); }
        run(120);
        T("home, still", 60, run(1)) press(B_RIGHT); T("home, moving", 20, run(1))
        T("  background only", 60, aurora(0xFFB03040, 0xFF3040B0, (float)q, 100)) T("  3D stack", 60, draw_depth())
        ui.focus = 0.4f; T("  stack, redrawn", 30, render_stack()) T("    clear", 30, memset(stk, 0, (size_t)STK_W * STK_H * 4))
        T("    one card", 30, card_turned(&games[1], DEPTH_X, DEPTH_CY, 420, 420, 0.05f, 100, 255, 0, 1, 0.3f))
        T("  title text", 30, split_text(&font_hero, MARGIN, 374, "SuperTuxKart", 860, C_TEXT, 1)) T("  shelf card focus", 30, card_at(&games[1], 400, 876, 168, 1, 1))
        T("  shelf glow", 30, glow_rr(310, 780, 185, 185, 15, 64, games[1].color, 105, 0)) T("  star", 30, outline(300, 770, 200, 200, 22, 4, games[1].color, 255, 0.3f)) T("  top bar", 30, draw_top_bar())
        set_tab(TAB_LIBRARY); T("library", 60, run(1)) set_tab(TAB_SETTINGS); run(60); T("settings", 60, run(1)) set_tab(TAB_HOME); if (intro_begin()) { T("opening: liquid", 30, intro_draw(0.3f + q * 0.02f)) T("opening: flying", 30, intro_draw(1.7f + q * 0.025f)) intro_end(); }
        return 0;
    }
    if (intro_begin()) { const float ts[6] = { 0.15f, 0.5f, 1.3f, 1.85f, 2.1f, 2.35f }; for (int i = 0; i < 6; i++) { char nm[24]; snprintf(nm, sizeof(nm), "i%d", i); intro_draw(ts[i]); dump(out, nm); } intro_end(); }
    run(90); dump(out, "1-home");
    press(B_RIGHT); run(8); dump(out, "2-home-moving"); run(60); dump(out, "3-home-second");
    press(B_RIGHT); run(60); press(B_TRIANGLE); run(40); dump(out, "4-options"); press(B_CIRCLE);
    for (int i = 0; i < ngames; i++) if (games[i].risky) { focus_game(i); run(60); dump(out, "5-home-risky"); press(B_CROSS); run(40); dump(out, "6-warning"); press(B_CIRCLE); break; }
    press(B_R1); run(90); press(B_RIGHT); run(40); dump(out, "7-library");
    press(B_SQUARE); for (int i = 0; i < 3; i++) { for (int w = 0; w < nwatch; w++) { watch[w].next = 0; } for (int w = 0; w < nwatch + 1; w++) { const char *r = poll_watch(sceKernelGetProcessTime()); if (r) printf("ready: %s\n", r); } }
    run(90); dump(out, "8-add");
    press(B_DOWN); press(B_DOWN); press(B_DOWN); run(90); dump(out, "9-settings");
    set_tab(TAB_HOME); scan_library(); printf("after watch: games %d\n", ngames); ui.in_tabs = 0; run(60);
    draw_starting(&games[0], 1); dump(out, "a-starting");
    free_library(); ui.sel = 0; ui.in_tabs = 1; run(90); dump(out, "b-empty");
    pool_stop();
    printf("slowest frame on this Mac: %.1f ms\n", worst / 1000);
    return 0;
}
