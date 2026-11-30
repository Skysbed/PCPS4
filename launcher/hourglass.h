/* The PCPS4 mark: a plain hourglass, worked out per pixel so one piece of code draws the package icon, the opening and
 * the loading mark at any size. u, v: the mark is 1.72 tall and 1.08 wide, centred on 0. */
#define HG_H 0.86f
#define HG_W 0.54f
#define HG_NECK 0.108f
#define HG_R 0.16f
static inline float hg_mix(float a, float b, float k) { return a + (b - a) * k; }

/* Half width of the plain shape at height y, a little generous: nothing of it lies outside. */
static inline float hg_reach(float y)
{
    float a = clamp01(fabs2(y) / HG_H), s = a * a * (3 - 2 * a);
    return HG_NECK + (HG_W - HG_NECK) * (s + (a - s) * 0.22f) + 0.03f;
}

static float hg_dist(float x, float y)
{
    /* rounded absolute values: no crease down the middle or across the waist */
    const float ay = root(y * y + 0.0036f) - 0.06f + 0.06f * clamp01(fabs2(y) / 0.5f), ax = root(x * x + 0.0012f);
    float a = clamp01(ay / HG_H), s = a * a * (3 - 2 * a), hw = HG_NECK + (HG_W - HG_NECK) * (s + (a - s) * 0.22f);
    float sl = (HG_W - HG_NECK) * (0.78f * 6 * a * (1 - a) + 0.22f) / HG_H, b = (ax - hw) / root(1 + sl * sl), c = fabs2(y) - HG_H, h;
    b += HG_R; c += HG_R;
    h = clamp01(0.5f + 0.5f * (b - c) / 0.10f);
    h = fmin2(c + (b - c) * h + 0.10f * h * (1 - h), 0);       /* the larger of the two, blended where they meet */
    b = fmax2(b, 0); c = fmax2(c, 0);
    return (b > 0 && c > 0 ? root(b * b + c * c) : b + c) - HG_R + h;
}

static inline float hg_band(float x, float at, float w) { x = fabs2(x - at) / w; return x < 1 ? smooth(1 - x) : 0; }

/* Polished metal: the bright and dark bands of a studio reflection. x: where the surface looks, in turns. */
static inline float hg_metal(float x)
{
    x -= (float)(int)x;
    if (x < 0) x += 1;
    return 0.16f + 0.80f * hg_band(x, 0.30f, 0.17f) + 0.36f * hg_band(x, 0.56f, 0.10f) + 0.64f * hg_band(x, 0.83f, 0.13f) + 0.5f * hg_band(x, 1.30f, 0.17f);
}

/* metal 0: plain silver-white. 1: liquid metal. liquid: how far it flows out of shape. split: colour fringes. */
static float hg_shade(float u, float v, float px, float time, float liquid, float metal, float split, float out[3])
{
    float uu = u, vv = v, d, cover, flat = hg_mix(0.985f, 0.83f, clamp01((v + HG_H) / (2 * HG_H)));
    if (liquid > 0.002f)
    {
        uu += liquid * (0.13f * wave(v * 0.50f + time * 0.43f) + 0.06f * wave(v * 1.25f - time * 0.61f + 0.3f));
        vv += liquid * (0.10f * wave(u * 0.60f - time * 0.37f) + 0.05f * wave(u * 1.40f + time * 0.53f + 0.6f));
    }
    d = hg_dist(uu, vv) - liquid * 0.05f;
    cover = clamp01(0.5f - d / px);
    if (cover <= 0) return 0;
    out[0] = flat * 0.985f; out[1] = flat * 0.99f; out[2] = flat;
    if (metal > 0.004f)
    {
        const float e = 0.012f, tint[3] = { 0.955f, 0.975f, 1.0f };
        float dx = (hg_dist(uu + e, vv) - d - liquid * 0.05f) / e, dy = (hg_dist(uu, vv + e) - d - liquid * 0.05f) / e, n = root(dx * dx + dy * dy), rise, t, look, light;
        if (n > 1) { dx /= n; dy /= n; }
        rise = clamp01(-d / 0.20f);
        rise = root(1 - (1 - rise) * (1 - rise));
        t = 1 - rise;
        look = 0.30f + dy * t * 0.42f + dx * t * 0.26f + vv * 0.30f - uu * 0.20f + time * 0.16f + 0.10f * wave(uu * 0.6f + vv * 0.35f + time * 0.28f) + 0.06f * wave(vv * 1.1f - time * 0.4f);
        light = clamp01(-(dx * 0.45f + dy * 0.9f) * t) * 0.45f;
        for (int k = 0; k < 3; k++)
        {
            float c = fmin2(1, hg_metal(look + (float)(k - 1) * (0.010f + split * (0.03f + 0.10f * t))) * tint[k] + light) * (0.80f + 0.20f * rise);
            out[k] = hg_mix(out[k], c, metal);
        }
    }
    return cover;
}
