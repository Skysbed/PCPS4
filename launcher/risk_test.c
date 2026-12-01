#include "preview_stubs.h"
static int n, bad;
#define CHECK(c) do { n++; if (!(c)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static void put(const char *p, const char *t) { char q[512]; snprintf(q, sizeof(q), "%s/%s", PCPS4_ROOT, p); FILE *f = fopen(q, "w"); fputs(t, f); fclose(f); }
static int there(const char *p) { char q[512]; struct stat st; snprintf(q, sizeof(q), "%s/%s", PCPS4_ROOT, p); return !stat(q, &st); }
static int idx(const char *id) { for (int i = 0; i < ngames; i++) if (!strcmp(games[i].id, id)) return i; return -1; }
int main(void)
{
    int out = -1;
    mkdir(PCPS4_ROOT, 0777); mkdir(LIB_DIR, 0777);
    const char *ids[] = { "safe", "risky", "spaced", "modal", "gone", "off" };
    for (int i = 0; i < 6; i++) { char p[256]; snprintf(p, sizeof(p), "%s/%s", LIB_DIR, ids[i]); mkdir(p, 0777); }
    put("games/safe/pcps4.txt", "exe=/bin/ls\n"); put("games/risky/pcps4.txt", "exe=/bin/ls\nenv=PCPS4_MULTIPROCESS=1\n");
    put("games/spaced/pcps4.txt", "exe=/bin/ls\nenv= PCPS4_MULTIPROCESS = 2 \n"); put("games/modal/pcps4.txt", "exe=/bin/ls\nmode=Plain\nmode=Many\nenv=PCPS4_MULTIPROCESS=1\n");
    put("games/gone/pcps4.txt", "exe=/nope/x.exe\n"); put("games/off/pcps4.txt", "exe=/bin/ls\nenv=PCPS4_MULTIPROCESS=0\n");
    put("env_common.txt", "A=1\n");
    games = calloc(MAX_GAMES, sizeof(Game)); canvas = malloc(FB_BYTES); launcher_init();
    CHECK(ngames == 6);
    CHECK(!games[idx("safe")].risky && games[idx("risky")].risky && games[idx("spaced")].risky && games[idx("modal")].risky && !games[idx("off")].risky);
    CHECK(!is_risky(&games[idx("modal")], 0) && is_risky(&games[idx("modal")], 1));
    put("auto_launch.txt", "safe\n"); CHECK(poll_auto_launch(&out) == 1 && out == idx("safe") && !there("auto_launch.txt"));
    put("auto_launch.txt", "risky\n"); CHECK(poll_auto_launch(&out) == 0 && !there("auto_launch.txt"));
    put("auto_launch.txt", "risky\r\nrisk=accepted\r\n"); CHECK(poll_auto_launch(&out) == 1 && out == idx("risky"));
    put("auto_launch.txt", "spaced\n"); CHECK(poll_auto_launch(&out) == 0);
    put("games/modal/last_mode.txt", "1\n"); put("auto_launch.txt", "modal\n"); CHECK(poll_auto_launch(&out) == 0);
    put("games/modal/last_mode.txt", "0\n"); put("auto_launch.txt", "modal\n"); CHECK(poll_auto_launch(&out) == 1);
    put("auto_launch.txt", "gone\nrisk=accepted\n"); CHECK(poll_auto_launch(&out) == 0 && !there("auto_launch.txt"));
    put("auto_launch.txt", "../risky\n"); CHECK(poll_auto_launch(&out) == 0 && there("auto_launch.txt"));
    ui.sel = idx("modal"); ui.mode = 1; CHECK(start_game(1) == DO_NOTHING && ui.panel == P_RISK);
    ui.panel = P_NONE; ui.mode = 0; CHECK(start_game(1) == DO_LAUNCH);
    put("env_common.txt", "PCPS4_MULTIPROCESS=1\n"); ui.sel = idx("safe"); ui.mode = -1; CHECK(start_game(0) == DO_NOTHING && ui.panel == P_RISK);
    put("auto_launch.txt", "safe\n"); CHECK(poll_auto_launch(&out) == 0);
    printf("%d checks, %d failed\n", n, bad);
    return bad != 0;
}
