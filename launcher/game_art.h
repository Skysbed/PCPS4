/* Logos and covers: a PNG reader and a Windows .exe icon reader.
 * Everything here parses files copied onto the console by its owner, so every
 * offset and size is checked against the buffer before it is used. */
typedef struct { int w, h; uint8_t *px; } Rgba;   /* 4 bytes per pixel, straight alpha */

#define ART_MAX_DIM 2048
#define ART_MAX_FILE (24u << 20)

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[3] << 24 | p[2] << 16 | p[1] << 8 | p[0]; }
static uint32_t le16(const uint8_t *p) { return (uint32_t)p[1] << 8 | p[0]; }

/* ---- inflate (RFC 1951) ---- */
typedef struct { const uint8_t *in; size_t n, pos; uint32_t bit; int nbit; uint8_t *out; size_t cap, len; int bad; } Inflate;
typedef struct { uint16_t count[16], sym[288]; } Huff;

static uint32_t inf_bits(Inflate *s, int need)
{
    uint32_t v;
    while (s->nbit < need)
    {
        if (s->pos >= s->n) { s->bad = 1; return 0; }
        s->bit |= (uint32_t)s->in[s->pos++] << s->nbit;
        s->nbit += 8;
    }
    v = s->bit & ((1u << need) - 1);
    s->bit >>= need;
    s->nbit -= need;
    return v;
}

static int huff_build(Huff *h, const uint8_t *len, int n)
{
    uint16_t off[16];
    int left = 1;
    memset(h, 0, sizeof(*h));
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    for (int i = 1; i < 16; i++) { left = left * 2 - h->count[i]; if (left < 0) return -1; }
    off[1] = 0;
    for (int i = 1; i < 15; i++) off[i + 1] = off[i] + h->count[i];
    for (int i = 0; i < n; i++) if (len[i]) h->sym[off[len[i]]++] = (uint16_t)i;
    return 0;
}

static int huff_get(Inflate *s, const Huff *h)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++)
    {
        int count = h->count[len];
        code |= (int)inf_bits(s, 1);
        if (s->bad) return -1;
        if (code - count < first) return h->sym[index + (code - first)];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    s->bad = 1;
    return -1;
}

/* Returns the number of bytes written, or 0 when the stream is damaged. */
static size_t inflate_zlib(const uint8_t *in, size_t n, uint8_t *out, size_t cap)
{
    static const uint16_t lbase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
    static const uint8_t lext[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
    static const uint16_t dbase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
    static const uint8_t dext[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
    static const uint8_t order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
    Inflate s = { in, n, 2, 0, 0, out, cap, 0, 0 };
    int last;
    if (n < 6 || (in[0] & 15) != 8 || (in[1] & 32)) return 0;
    do
    {
        uint32_t type;
        last = (int)inf_bits(&s, 1);
        type = inf_bits(&s, 2);
        if (s.bad || type == 3) return 0;
        if (type == 0)
        {
            size_t len;
            s.bit = 0; s.nbit = 0;
            if (s.n - s.pos < 4) return 0;
            len = le16(s.in + s.pos);
            if ((len ^ 0xFFFF) != le16(s.in + s.pos + 2)) return 0;
            s.pos += 4;
            if (s.n - s.pos < len || s.cap - s.len < len) return 0;
            memcpy(s.out + s.len, s.in + s.pos, len);
            s.pos += len; s.len += len;
            continue;
        }
        {
            Huff hl, hd;
            uint8_t lens[320];
            int nl = 288, nd = 30;
            if (type == 1)
            {
                for (int i = 0; i < 288; i++) lens[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
                for (int i = 0; i < 30; i++) lens[288 + i] = 5;
            }
            else
            {
                uint8_t cl[19] = { 0 };
                Huff hc;
                int nc, i = 0;
                nl = (int)inf_bits(&s, 5) + 257; nd = (int)inf_bits(&s, 5) + 1; nc = (int)inf_bits(&s, 4) + 4;
                if (s.bad || nl > 286 || nd > 30) return 0;
                for (int k = 0; k < nc; k++) cl[order[k]] = (uint8_t)inf_bits(&s, 3);
                if (s.bad || huff_build(&hc, cl, 19)) return 0;
                while (i < nl + nd)
                {
                    int sym = huff_get(&s, &hc), rep, val = 0;
                    if (s.bad) return 0;
                    if (sym < 16) { lens[i++] = (uint8_t)sym; continue; }
                    if (sym == 16) { if (!i) return 0; val = lens[i - 1]; rep = 3 + (int)inf_bits(&s, 2); }
                    else rep = sym == 17 ? 3 + (int)inf_bits(&s, 3) : 11 + (int)inf_bits(&s, 7);
                    if (s.bad || i + rep > nl + nd) return 0;
                    while (rep--) lens[i++] = (uint8_t)val;
                }
            }
            if (huff_build(&hl, lens, nl) || huff_build(&hd, lens + nl, nd)) return 0;
            for (;;)
            {
                int sym = huff_get(&s, &hl);
                size_t len, dist;
                if (s.bad) return 0;
                if (sym < 256) { if (s.len >= s.cap) return 0; s.out[s.len++] = (uint8_t)sym; continue; }
                if (sym == 256) break;
                if ((sym -= 257) >= 29) return 0;
                len = lbase[sym] + inf_bits(&s, lext[sym]);
                sym = huff_get(&s, &hd);
                if (s.bad || sym >= 30) return 0;
                dist = dbase[sym] + inf_bits(&s, dext[sym]);
                if (s.bad || dist > s.len || s.cap - s.len < len) return 0;
                while (len--) { s.out[s.len] = s.out[s.len - dist]; s.len++; }
            }
        }
    } while (!last);
    return s.len;
}

/* ---- PNG ---- */
static int png_decode(const uint8_t *d, size_t n, Rgba *out)
{
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    uint32_t w = 0, h = 0;
    int depth = 0, type = -1, ch = 0, bpp, ret = -1;
    const uint8_t *pal = NULL, *trns = NULL;
    size_t npal = 0, ntrns = 0, idn = 0, pos = 8, stride, raw_n;
    uint8_t *idat = NULL, *raw = NULL, *px = NULL;

    out->px = NULL;
    if (n < 33 || memcmp(d, sig, 8)) return -1;
    if (!(idat = malloc(n))) return -1;
    while (n - pos >= 12)
    {
        uint32_t len = be32(d + pos);
        const uint8_t *t = d + pos + 4, *b = d + pos + 8;
        if (len > n - pos - 12) goto done;
        if (!memcmp(t, "IHDR", 4) && len >= 13)
        {
            w = be32(b); h = be32(b + 4); depth = b[8]; type = b[9];
            if (b[12]) goto done;                      /* interlaced */
        }
        else if (!memcmp(t, "PLTE", 4)) { pal = b; npal = len / 3; }
        else if (!memcmp(t, "tRNS", 4)) { trns = b; ntrns = len; }
        else if (!memcmp(t, "IDAT", 4)) { memcpy(idat + idn, b, len); idn += len; }
        else if (!memcmp(t, "IEND", 4)) break;
        pos += 12 + (size_t)len;
    }
    if (!w || !h || w > ART_MAX_DIM || h > ART_MAX_DIM) goto done;
    ch = type == 0 ? 1 : type == 2 ? 3 : type == 3 ? 1 : type == 4 ? 2 : type == 6 ? 4 : 0;
    if (!ch || !(depth == 8 || (depth == 16 && type != 3) || ((depth == 1 || depth == 2 || depth == 4) && (type == 0 || type == 3)))) goto done;
    if (type == 3 && !pal) goto done;
    stride = ((size_t)w * ch * depth + 7) / 8;
    bpp = ch * depth / 8; if (!bpp) bpp = 1;
    raw_n = (stride + 1) * h;
    if (!(raw = malloc(raw_n)) || !(px = malloc((size_t)w * h * 4))) goto done;
    if (inflate_zlib(idat, idn, raw, raw_n) != raw_n) goto done;
    for (uint32_t y = 0; y < h; y++)
    {
        uint8_t *row = raw + y * (stride + 1), f = row[0], *cur = row + 1;
        const uint8_t *up = y ? cur - (stride + 1) : NULL;
        if (f > 4) goto done;
        for (size_t i = 0; i < stride; i++)
        {
            int a = i >= (size_t)bpp ? cur[i - bpp] : 0, b = up ? up[i] : 0, c = up && i >= (size_t)bpp ? up[i - bpp] : 0, p = 0;
            if (f == 1) p = a;
            else if (f == 2) p = b;
            else if (f == 3) p = (a + b) / 2;
            else if (f == 4)
            {
                int pa = abs(b - c), pb = abs(a - c), pc = abs(a + b - 2 * c);
                p = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
            }
            cur[i] = (uint8_t)(cur[i] + p);
        }
        for (uint32_t x = 0; x < w; x++)
        {
            uint8_t *o = px + ((size_t)y * w + x) * 4;
            int v[4] = { 0, 0, 0, 255 };
            if (depth < 8) v[0] = (cur[(size_t)x * depth / 8] >> (8 - depth - (x * depth) % 8)) & ((1 << depth) - 1);
            else for (int k = 0; k < ch; k++) v[k] = cur[((size_t)x * ch + k) * (depth / 8)];
            if (type == 3)
            {
                int i = v[0];
                if ((size_t)i >= npal) i = 0;
                if (!npal) goto done;
                o[0] = pal[i * 3]; o[1] = pal[i * 3 + 1]; o[2] = pal[i * 3 + 2];
                o[3] = trns && (size_t)i < ntrns ? trns[i] : 255;
            }
            else if (ch <= 2)
            {
                int g = depth < 8 ? v[0] * 255 / ((1 << depth) - 1) : v[0];
                o[0] = o[1] = o[2] = (uint8_t)g; o[3] = (uint8_t)(ch == 2 ? v[1] : 255);
            }
            else { o[0] = (uint8_t)v[0]; o[1] = (uint8_t)v[1]; o[2] = (uint8_t)v[2]; o[3] = (uint8_t)(ch == 4 ? v[3] : 255); }
        }
    }
    out->w = (int)w; out->h = (int)h; out->px = px; px = NULL; ret = 0;
done:
    free(idat); free(raw); free(px);
    return ret;
}

/* ---- a device-independent bitmap inside an icon ---- */
static int dib_decode(const uint8_t *d, size_t n, Rgba *out)
{
    uint32_t hdr, bits, ncol;
    int32_t w, h;
    size_t pal, data, stride, mask, mstride;
    int any = 0;

    out->px = NULL;
    if (n < 40) return -1;
    hdr = le32(d); w = (int32_t)le32(d + 4); h = (int32_t)le32(d + 8) / 2; bits = le16(d + 14); ncol = le32(d + 32);
    if (hdr < 40 || hdr > n || w <= 0 || h <= 0 || w > 1024 || h > 1024 || le32(d + 16)) return -1;
    if (bits != 1 && bits != 4 && bits != 8 && bits != 24 && bits != 32) return -1;
    if (bits > 8) ncol = 0;
    else if (!ncol || ncol > (1u << bits)) ncol = 1u << bits;
    pal = hdr; data = pal + (size_t)ncol * 4;
    stride = (((size_t)w * bits + 31) / 32) * 4; mstride = (((size_t)w + 31) / 32) * 4;
    if (data > n || stride * h > n - data) return -1;
    mask = data + stride * h;
    if (mstride * h > n - mask) mask = 0;
    if (!(out->px = malloc((size_t)w * h * 4))) return -1;
    for (int y = 0; y < h; y++)
    {
        const uint8_t *row = d + data + stride * (h - 1 - y);
        for (int x = 0; x < w; x++)
        {
            uint8_t *o = out->px + ((size_t)y * w + x) * 4;
            const uint8_t *c;
            if (bits >= 24) { c = row + (size_t)x * (bits / 8); o[3] = bits == 32 ? c[3] : 255; any |= o[3] && bits == 32; }
            else
            {
                uint32_t i = (row[(size_t)x * bits / 8] >> (8 - bits - (x * bits) % 8)) & ((1u << bits) - 1);
                c = d + pal + (i < ncol ? i : 0) * 4; o[3] = 255;
            }
            o[0] = c[2]; o[1] = c[1]; o[2] = c[0];
        }
    }
    if (!any)     /* no alpha channel in use: the 1-bit mask says what is see-through */
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                out->px[((size_t)y * w + x) * 4 + 3] =
                    mask && (d[mask + mstride * (h - 1 - y) + x / 8] >> (7 - x % 8) & 1) ? 0 : 255;
    out->w = w; out->h = h;
    return 0;
}

/* ---- Windows programs ---- */
enum { PE_BAD, PE_INCOMPLETE, PE_32BIT, PE_OTHER, PE_OK };
typedef struct { int kind, gui; long size; uint32_t rsrc_rva, rsrc_off, rsrc_len; } PeInfo;

static int pe_read(FILE *f, long off, void *buf, size_t n)
{
    return off >= 0 && !fseek(f, off, SEEK_SET) && fread(buf, 1, n, f) == n ? 0 : -1;
}

static void pe_inspect_file(FILE *f, PeInfo *pi)
{
    uint8_t mz[64], hd[24], opt[240], sec[40];
    uint32_t pe, nsec, optn, machine, magic, dir, rva = 0;
    long end = 0, sec_at;

    memset(pi, 0, sizeof(*pi));
    pi->kind = PE_BAD;
    if (fseek(f, 0, SEEK_END)) return;
    pi->size = ftell(f);
    if (pe_read(f, 0, mz, 64) || mz[0] != 'M' || mz[1] != 'Z') return;
    pe = le32(mz + 60);
    if (pe > 0x1000000 || pe_read(f, pe, hd, 24)) { pi->kind = PE_INCOMPLETE; return; }
    if (memcmp(hd, "PE\0\0", 4)) return;
    machine = le16(hd + 4); nsec = le16(hd + 6); optn = le16(hd + 20);
    if (nsec > 96 || optn < 112 || optn > 4096) { if (machine != 0x14c || optn < 96) return; }
    memset(opt, 0, sizeof(opt));
    if (pe_read(f, (long)pe + 24, opt, optn < sizeof(opt) ? optn : sizeof(opt))) { pi->kind = PE_INCOMPLETE; return; }
    magic = le16(opt);
    pi->gui = le16(opt + 68) == 2;
    dir = magic == 0x20b ? 112 : 96;
    if (optn >= dir + 24) rva = le32(opt + dir + 16);
    sec_at = (long)pe + 24 + optn;
    for (uint32_t i = 0; i < nsec; i++)
    {
        uint32_t va, vs, ro, rs;
        if (pe_read(f, sec_at + (long)i * 40, sec, 40)) { pi->kind = PE_INCOMPLETE; return; }
        vs = le32(sec + 8); va = le32(sec + 12); rs = le32(sec + 16); ro = le32(sec + 20);
        if (rs && (long)((uint64_t)ro + rs) > end) end = (long)((uint64_t)ro + rs);
        if (rva && rva >= va && rva - va < (vs > rs ? vs : rs) && rva - va < rs)
        { pi->rsrc_rva = rva; pi->rsrc_off = ro + (rva - va); pi->rsrc_len = rs - (rva - va); }
    }
    if (end > pi->size) pi->kind = PE_INCOMPLETE;
    else pi->kind = machine == 0x8664 ? PE_OK : machine == 0x14c ? PE_32BIT : PE_OTHER;
}

static void pe_inspect(const char *path, PeInfo *pi)
{
    FILE *f = fopen(path, "rb");
    memset(pi, 0, sizeof(*pi));
    if (!f) return;
    pe_inspect_file(f, pi);
    fclose(f);
}

/* Finds entry `want` (or the first when want < 0) in a resource directory; returns its offset field or 0. */
static uint32_t res_find(const uint8_t *r, size_t n, uint32_t dir, int want)
{
    uint32_t cnt;
    if (dir > n || n - dir < 16) return 0;
    cnt = le16(r + dir + 12) + le16(r + dir + 14);
    if (cnt > 4096 || n - dir - 16 < (size_t)cnt * 8) return 0;
    for (uint32_t i = 0; i < cnt; i++)
    {
        const uint8_t *e = r + dir + 16 + i * 8;
        if (want < 0 || le32(e) == (uint32_t)want) return le32(e + 4);
    }
    return 0;
}

static const uint8_t *res_data(const uint8_t *r, size_t n, uint32_t rva, int type, int id, uint32_t *len)
{
    uint32_t o = res_find(r, n, 0, type), p;
    if (!(o & 0x80000000u) || !((o = res_find(r, n, o & 0x7FFFFFFF, id)) & 0x80000000u)) return NULL;
    o = res_find(r, n, o & 0x7FFFFFFF, -1);
    if (!o || (o & 0x80000000u) || o > n || n - o < 16) return NULL;
    p = le32(r + o); *len = le32(r + o + 4);
    if (p < rva || p - rva > n || *len > n - (p - rva)) return NULL;
    return r + (p - rva);
}

/* The largest icon of a program, the one Explorer shows first. */
static int exe_icon(const char *path, Rgba *out)
{
    PeInfo pi;
    uint8_t *r = NULL;
    const uint8_t *grp;
    uint32_t gl, best = 0, n;
    int best_id = -1, ret = -1;
    FILE *f = fopen(path, "rb");

    out->px = NULL;
    if (!f) return -1;
    pe_inspect_file(f, &pi);
    n = pi.rsrc_len > ART_MAX_FILE ? ART_MAX_FILE : pi.rsrc_len;
    if (pi.rsrc_off && n && (uint64_t)pi.rsrc_off + n <= (uint64_t)pi.size && (r = malloc(n)) && !pe_read(f, pi.rsrc_off, r, n) &&
        (grp = res_data(r, n, pi.rsrc_rva, 14, -1, &gl)) && gl >= 6)
    {
        uint32_t cnt = le16(grp + 4);
        for (uint32_t i = 0; i < cnt && 6 + (i + 1) * 14 <= gl; i++)
        {
            const uint8_t *e = grp + 6 + i * 14;
            uint32_t score = (e[0] ? e[0] : 256u) * 64 + le16(e + 6);
            if (score > best) { best = score; best_id = (int)le16(e + 12); }
        }
        if (best_id >= 0 && (grp = res_data(r, n, pi.rsrc_rva, 3, best_id, &gl)))
            ret = gl > 8 && grp[0] == 0x89 ? png_decode(grp, gl, out) : dib_decode(grp, gl, out);
    }
    free(r);
    fclose(f);
    return ret;
}

static int png_load(const char *path, Rgba *out)
{
    FILE *f = fopen(path, "rb");
    uint8_t *d = NULL;
    long n;
    int ret = -1;
    out->px = NULL;
    if (!f) return -1;
    if (!fseek(f, 0, SEEK_END) && (n = ftell(f)) > 0 && (unsigned long)n <= ART_MAX_FILE && (d = malloc((size_t)n)) && !pe_read(f, 0, d, (size_t)n))
        ret = png_decode(d, (size_t)n, out);
    free(d);
    fclose(f);
    return ret;
}
