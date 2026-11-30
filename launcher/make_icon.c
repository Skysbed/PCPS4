/* Package art: a glossy hourglass standing in front of a dark wall, casting a soft shadow. make_icon <outdir> */
#include "preview_stubs.h"
/* blurred silhouette: how much of a soft light the mark hides at (u, v) */
static float hides(float u, float v, float soft)
{
    float s = 0; const int n = 9;
    for (int j = 0; j < n; j++) for (int i = 0; i < n; i++)
    {
        float a = ((float)i + .5f) / n * 2 - 1, b = ((float)j + .5f) / n * 2 - 1;
        s += clamp01(.5f - hg_dist(u + a * soft, v + b * soft) / (soft * .45f));
    }
    return s / (n * n);
}
static void art(const char *path, int W, int H, float cx, float cy, float half)
{
    FILE *f = fopen(path, "wb"); const int SS = 3; unsigned sd = 7;
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
    {
        float U = ((float)x + .5f - cx) / half, V = ((float)y + .5f - cy) / half, bg[3], acc[3] = { 0 }, shadow = 0, near_ = 0, pool, wall;
        /* the wall: grey-black, lit softly from the upper left */
        {
            float dx = U + .75f, dy = V + 1.0f, d = root(dx * dx + dy * dy);
            pool = clamp01(1 - d / 3.6f); wall = .082f + .185f * pool * pool;
            if (fabs2(U) < 2.4f && fabs2(V) < 2.4f)
            {
                shadow = hides(U - .27f, V - .22f, .19f);       /* long, soft, down to the right */
                near_ = hides(U - .07f, V - .06f, .07f);         /* tight contact shadow */
            }
            wall *= 1 - .84f * shadow; wall *= 1 - .50f * near_;
            bg[0] = wall * .965f; bg[1] = wall * .985f; bg[2] = wall * 1.05f;
        }
        for (int j = 0; j < SS; j++) for (int i = 0; i < SS; i++)
        {
            float u = ((float)x + ((float)i + .5f) / SS - cx) / half, v = ((float)y + ((float)j + .5f) / SS - cy) / half, d = hg_dist(u, v), a = clamp01(.5f - d * half * SS * .7f), c[3];
            if (a > 0)
            {
                const float e = .012f; float dx = (hg_dist(u + e, v) - d) / e, dy = (hg_dist(u, v + e) - d) / e, n = root(dx * dx + dy * dy), edge, t, base, lit, sheen, curve, rimd;
                if (n > 1) { dx /= n; dy /= n; }
                edge = clamp01(1 + d / .085f); t = edge * edge;                                 /* 1 at the edge, 0 inside: the rounded lip */
                base = hg_mix(.945f, .715f, smooth((v + HG_H) / (2 * HG_H)));
                lit = -(dx * .50f + dy * .86f);                                                 /* light from the upper left */
                base += t * (lit > 0 ? .16f * lit : .26f * lit);
                /* gloss: the reflection of a window, a curved bright sheet over each bulb's upper part */
                curve = v + .10f * u * u + .16f * u;
                sheen = smooth((.02f - curve) / .10f) * .050f * (1 - t);
                rimd = clamp01(1 - fabs2(d + .014f) / .010f) * clamp01(lit) * .20f;
                base += sheen + rimd;
                c[0] = base * .982f; c[1] = base * .990f; c[2] = base * 1.004f;
            }
            else c[0] = c[1] = c[2] = 0;
            for (int k = 0; k < 3; k++) acc[k] += hg_mix(bg[k], c[k], a);
        }
        for (int k = 0; k < 3; k++) { float q; sd = sd * 1664525u + 1013904223u; q = acc[k] / (SS * SS) * 255 + (float)(sd >> 24) / 255 - .5f; fputc(q < 0 ? 0 : q > 255 ? 255 : (int)(q + .5f), f); }
    }
    fclose(f);
}
int main(int c, char **v)
{
    char p[512];
    snprintf(p, sizeof(p), "%s/icon0.ppm", v[1]); art(p, 512, 512, 250, 252, 196);
    snprintf(p, sizeof(p), "%s/pic1.ppm", v[1]); art(p, 1920, 1080, 1430, 510, 360);
    return 0;
}
