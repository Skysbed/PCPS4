/* Drop-in games: works out what to run in a folder that has no pcps4.txt. */
#include <sys/stat.h>
#include <ctype.h>

#define DET_MAX_ENTRIES 6000
#define DET_MAX_DEPTH 5

#define DET_CAND 6
typedef struct
{
    char exe[256];                 /* the best candidate */
    int score, kind, bad32, partial, entries, exes;
    uint64_t bytes;
    char cand[DET_CAND][256];      /* best first */
    int cand_score[DET_CAND], ncand;
} Detect;

static int has_word(const char *s, const char *const *words)
{
    for (; *words; words++) if (strstr(s, *words)) return 1;
    return 0;
}

/* Lower-case letters and digits only, so "Hollow Knight" and "hollow_knight" match. */
static void plain(char *out, size_t cap, const char *s)
{
    size_t n = 0;
    for (; *s && n + 1 < cap; s++) if (isalnum((unsigned char)*s)) out[n++] = (char)tolower((unsigned char)*s);
    out[n] = 0;
}

static void detect_exe(Detect *d, const char *folder, const char *path, const char *file, const char *dir, int depth, long size)
{
    static const char *const never[] = { "unins", "setup", "install", "redist", "vcredist", "vc_redist", "dxsetup", "directx", "dotnet",
        "crashhandler", "crashpad", "crashreport", "crashsender", "bugreport", "errorreport", "easyanticheat", "battleye", "beservice",
        "touchup", "cleanup", "prereq", "oalinst", "physx", "subprocess", "cefprocess", "webhelper", "ffmpeg", NULL };
    static const char *const unlikely[] = { "launcher", "updater", "update", "helper", "config", "settings", "editor", "server", "benchmark",
        "tool", "report", "patch", "test", NULL };
    char low[256], a[128], b[128], data[400];
    struct stat st;
    PeInfo pi;
    int score;

    snprintf(low, sizeof(low), "%s", file);
    for (char *p = low; *p; p++) *p = (char)tolower((unsigned char)*p);
    if (has_word(low, never) || strlen(path) >= sizeof(d->exe)) return;
    pe_inspect(path, &pi);
    if (pi.kind == PE_INCOMPLETE) { d->partial = 1; return; }
    if (pi.kind == PE_BAD || pi.kind == PE_OTHER) return;
    d->exes++;
    score = 100 - depth * 12 + (pi.gui ? 30 : 0) + (pi.rsrc_off ? 6 : 0) + (has_word(low, unlikely) ? -45 : 0);
    if (size > (1 << 20)) score += 4;
    if (strstr(low, "-win64-shipping")) score += 90;              /* Unreal: the real game, not its starter */
    plain(a, sizeof(a), folder);
    snprintf(low, sizeof(low), "%.*s", (int)(strlen(file) - 4), file);
    plain(b, sizeof(b), low);
    if (a[0] && b[0] && (!strcmp(a, b) || (strlen(b) > 3 && (strstr(a, b) || strstr(b, a))))) score += 40;
    snprintf(data, sizeof(data), "%s/%s_Data", dir, low);          /* Unity */
    if (!stat(data, &st) && S_ISDIR(st.st_mode)) score += 60;
    if (pi.kind == PE_32BIT) { d->bad32 = 1; score -= 500; }
    {
        int at = 0;
        while (at < d->ncand && (d->cand_score[at] > score || (d->cand_score[at] == score && strcmp(d->cand[at], path) < 0))) at++;
        if (at < DET_CAND)
        {
            int n = d->ncand < DET_CAND ? d->ncand++ : DET_CAND - 1;
            for (int i = n; i > at; i--) { memcpy(d->cand[i], d->cand[i - 1], sizeof(d->cand[0])); d->cand_score[i] = d->cand_score[i - 1]; }
            snprintf(d->cand[at], sizeof(d->cand[0]), "%s", path);
            d->cand_score[at] = score;
            if (!at) { snprintf(d->exe, sizeof(d->exe), "%s", path); d->score = score; d->kind = pi.kind; }
        }
    }
}

/* Files first, then folders: the game's own .exe sits near the top, and a huge data folder must not use up the
 * entry limit before it is reached. */
static void detect_walk(Detect *d, const char *folder, const char *dir, int depth)
{
    for (int pass = 0; pass < 2; pass++)
    {
        DIR *dp = opendir(dir);
        struct dirent *e;
        if (!dp) return;
        while (d->entries < DET_MAX_ENTRIES && (e = readdir(dp)))
        {
            char path[512];
            struct stat st;
            size_t n;
            if (e->d_name[0] == '.' || (size_t)snprintf(path, sizeof(path), "%s/%s", dir, e->d_name) >= sizeof(path)) continue;
            if (pass == 1 && depth >= DET_MAX_DEPTH) break;
            if (stat(path, &st)) continue;
            if (S_ISDIR(st.st_mode)) { if (pass == 1) detect_walk(d, folder, path, depth + 1); continue; }
            if (pass == 1) continue;
            d->entries++;
            d->bytes += (uint64_t)st.st_size;
            n = strlen(e->d_name);
            if (n > 4 && !strcasecmp(e->d_name + n - 4, ".exe")) detect_exe(d, folder, path, e->d_name, dir, depth, (long)st.st_size);
        }
        closedir(dp);
    }
}

static void detect_game(Detect *d, const char *folder, const char *dir)
{
    memset(d, 0, sizeof(*d));
    detect_walk(d, folder, dir, 0);
}

/* "hollow_knight" -> "Hollow Knight"; a name that already has capitals or spaces is kept. */
static void pretty_name(char *out, size_t cap, const char *id)
{
    size_t n = 0;
    int keep = 0, start = 1;
    for (const char *p = id; *p; p++) if (isupper((unsigned char)*p) || *p == ' ') keep = 1;
    for (; *id && n + 1 < cap; id++)
    {
        char c = *id == '_' ? ' ' : *id;
        if (!keep && c == '-') c = ' ';
        out[n++] = !keep && start ? (char)toupper((unsigned char)c) : c;
        start = c == ' ';
    }
    out[n] = 0;
}
