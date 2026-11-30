/* SteamDL publishes one relative Windows executable path per completed app. */
#define RECEIPTS PCPS4_ROOT "/steam-tiles"
#define STEAM_DIR PCPS4_ROOT "/steam"

static int steam_id(const char *id)
{
    size_t n = strlen(id);
    return n && id[0] != '0' && n <= 10 && strspn(id, "0123456789") == n &&
           (n < 10 || strcmp(id, "4294967295") <= 0);
}

static int steam_exe(const char *id, char *exe, size_t capacity)
{
    char path[384], rel[256];
    snprintf(path, sizeof(path), "%s/%s", RECEIPTS, id);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(rel, 1, sizeof(rel), f);
    int valid = !ferror(f) && n >= 6 && n < sizeof(rel) && rel[n-1] == '\n';
    fclose(f);
    if (!valid) return 0;
    rel[--n] = 0;
    if (strspn(rel, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 _().+/-") != n ||
        strcasecmp(rel+n-4, ".exe")) return 0;
    for (const char *part = rel; part; )
    {
        size_t len = strcspn(part, "/");
        if (!len || part[0] == '.' || part[len-1] == ' ' || part[len-1] == '.') return 0;
        part = part[len] ? part+len+1 : NULL;
    }
    int written = snprintf(exe, capacity, "%s/%s/%s", STEAM_DIR, id, rel);
    if (written < 0 || (size_t)written >= capacity) return 0;
    f = fopen(exe, "rb");
    if (!f) return 0;
    valid = fgetc(f) == 'M' && fgetc(f) == 'Z';
    fclose(f);
    return valid;
}

static void scan_steam_tiles(void)
{
    DIR *d = opendir(RECEIPTS);
    if (!d) return;
    struct dirent *entry;
    while (ngames < MAX_GAMES && (entry = readdir(d)))
    {
        const char *id = entry->d_name;
        Game tile = {0};
        if (!steam_id(id) || !steam_exe(id, tile.exe, sizeof(tile.exe))) continue;
        snprintf(tile.id, sizeof(tile.id), "steam-%.10s", id);
        const char *base = strrchr(tile.exe, '/') + 1;
        snprintf(tile.name, sizeof(tile.name), "%.*s", (int)strlen(base)-4, base);
        int duplicate = 0;
        for (int i = 0; i < ngames; i++)
        {
            if (!strcasecmp(games[i].id, tile.id) || !strcasecmp(games[i].exe, tile.exe) ||
                (!games[i].steam && (!strcasecmp(games[i].name, tile.name) ||
                                     !strcasecmp(games[i].id, tile.name)))) duplicate = 1;
        }
        if (duplicate) continue;
        tile.steam = 1;
        tile.recent = 1 << 20;
        tile.color = palette[ngames % (sizeof(palette)/sizeof(palette[0]))] | 0xff000000u;
        snprintf(tile.info, sizeof(tile.info), "Steam App %.10s", id);
        games[ngames++] = tile;
    }
    closedir(d);
}
