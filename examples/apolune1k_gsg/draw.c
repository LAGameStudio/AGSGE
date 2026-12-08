/*
 * draw.c - rendering at the 480x270 design resolution: locale backdrops,
 * procedural hulls for the ship and the swarm, fire, drops, HUD.
 */
#include "apo.h"


uint16_t rgb565(rgb8 c) { return gsg_rgb(c.r, c.g, c.b); }

uint16_t hsv565(float h, float s, float v)
{
    h = fmodf(h, 1.f);
    if (h < 0) h += 1.f;
    float r, g, b, f = h * 6.f, p = v * (1 - s), q, t;
    int i = (int)f;
    f -= i;
    q = v * (1 - s * f);
    t = v * (1 - s * (1 - f));
    switch (i % 6) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
    }
    return gsg_rgb((uint8_t)(clampf(r, 0, 1) * 255), (uint8_t)(clampf(g, 0, 1) * 255), (uint8_t)(clampf(b, 0, 1) * 255));
}

uint16_t mix565(uint16_t a, uint16_t b, float t) { return gsgfx_blend(a, b, (int)(clampf(t, 0, 1) * 255)); }

static uint16_t mul565(uint16_t c, float kr, float kg, float kb)
{
    int r = (int)(((c >> 11) & 31) * kr), g = (int)(((c >> 5) & 63) * kg), b = (int)((c & 31) * kb);
    if (r > 31) r = 31;
    if (g > 63) g = 63;
    if (b > 31) b = 31;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

/* ---- primitives --------------------------------------------------------------- */
void poly_fill(gsgfx *g, const float *xy, int n, uint16_t c, int a)
{
    if (n < 3) return;
    float miny = 1e9f, maxy = -1e9f;
    for (int i = 0; i < n; i++) {
        if (xy[i * 2 + 1] < miny) miny = xy[i * 2 + 1];
        if (xy[i * 2 + 1] > maxy) maxy = xy[i * 2 + 1];
    }
    int y0 = (int)ceilf(miny - 0.5f), y1 = (int)floorf(maxy - 0.5f);
    if (y0 < 0) y0 = 0;
    if (y1 >= g->h) y1 = g->h - 1;
    float xs[32];
    for (int y = y0; y <= y1; y++) {
        float sy = y + 0.5f;
        int k = 0;
        for (int i = 0, j = n - 1; i < n && k < 32; j = i++) {
            float ay = xy[i * 2 + 1], by = xy[j * 2 + 1];
            if ((ay <= sy && by > sy) || (by <= sy && ay > sy)) {
                float ax = xy[i * 2], bx = xy[j * 2];
                xs[k++] = ax + (sy - ay) / (by - ay) * (bx - ax);
            }
        }
        for (int i = 1; i < k; i++) {
            float v = xs[i];
            int j = i - 1;
            while (j >= 0 && xs[j] > v) { xs[j + 1] = xs[j]; j--; }
            xs[j + 1] = v;
        }
        for (int i = 0; i + 1 < k; i += 2) {
            int x0 = (int)ceilf(xs[i] - 0.5f), x1 = (int)floorf(xs[i + 1] - 0.5f);
            if (x0 < 0) x0 = 0;
            if (x1 >= g->w) x1 = g->w - 1;
            uint16_t *row = g->fb + y * g->pitch;
            if (a >= 255) for (int x = x0; x <= x1; x++) row[x] = c;
            else for (int x = x0; x <= x1; x++) row[x] = gsgfx_blend(row[x], c, a);
        }
    }
}

void line_a(gsgfx *g, float x0, float y0, float x1, float y1, uint16_t c, int a)
{
    float dx = x1 - x0, dy = y1 - y0;
    int n = (int)(fmaxf(fabsf(dx), fabsf(dy))) + 1;
    if (n > 2000) return;
    for (int i = 0; i <= n; i++) {
        float t = (float)i / n;
        gsgfx_pixel_a(g, (int)floorf(x0 + dx * t), (int)floorf(y0 + dy * t), c, a);
    }
}

static void line_add(gsgfx *g, float x0, float y0, float x1, float y1, uint16_t c)
{
    float dx = x1 - x0, dy = y1 - y0;
    int n = (int)(fmaxf(fabsf(dx), fabsf(dy))) + 1;
    if (n > 2000) return;
    for (int i = 0; i <= n; i++) {
        float t = (float)i / n;
        gsgfx_pixel_add(g, (int)floorf(x0 + dx * t), (int)floorf(y0 + dy * t), c);
    }
}

static void arc_a(gsgfx *g, float cx, float cy, float r, float a0, float a1, uint16_t c, int a)
{
    int n = (int)(fabsf(a1 - a0) * r) + 4;
    if (n > 800) n = 800;
    for (int i = 0; i <= n; i++) {
        float t = a0 + (a1 - a0) * i / n;
        gsgfx_pixel_a(g, (int)floorf(cx + cosf(t) * r), (int)floorf(cy + sinf(t) * r), c, a);
    }
}

static void square(gsgfx *g, float x, float y, int size, uint16_t c, int a)
{
    gsgfx_rect(g, (int)floorf(x) - size / 2, (int)floorf(y) - size / 2, size, size, c, a);
}

#include "font57.inc"

int pf_width(const char *str, int scale)
{
    int n = (int)strlen(str);
    return n ? (n * 6 - 1) * scale : 0;
}

void pf_text(gsgfx *g, int x, int y, int scale, uint16_t c, const char *str)
{
    for (; *str; str++, x += 6 * scale) {
        int ch = (unsigned char)*str;
        if (ch < 32 || ch > 127) continue;
        const uint8_t *rows = FONT57[ch - 32];
        for (int r = 0; r < 7; r++)
            for (int b = 0; b < 5; b++)
                if (rows[r] & (0x10 >> b)) gsgfx_rect(g, x + b * scale, y + r * scale, scale, scale, c, 255);
    }
}

void text_shadow(gsgfx *g, int x, int y, int scale, uint16_t c, const char *str)
{
    pf_text(g, x + scale, y + scale, scale, gsg_rgb(0, 0, 0), str);
    pf_text(g, x, y, scale, c, str);
}

void text_center(gsgfx *g, int y, int scale, uint16_t c, const char *str)
{
    text_shadow(g, (g->w - pf_width(str, scale)) / 2, y, scale, c, str);
}

/* Transform local points by scale, rotation and position into world space. */
static void xform(const float *src, int n, float sx, float sy, float ang, float px, float py, float *dst)
{
    float c = cosf(ang), s = sinf(ang);
    for (int i = 0; i < n; i++) {
        float x = src[i * 2] * sx, y = src[i * 2 + 1] * sy;
        dst[i * 2] = px + x * c - y * s;
        dst[i * 2 + 1] = py + x * s + y * c;
    }
}

static void outline(gsgfx *g, const float *xy, int n, uint16_t c, int a)
{
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        line_a(g, xy[i * 2], xy[i * 2 + 1], xy[j * 2], xy[j * 2 + 1], c, a);
    }
}

static void lpt(float lx, float ly, float sc, float ang, float px, float py, float *ox, float *oy)
{
    float c = cosf(ang), s = sinf(ang);
    *ox = px + (lx * c - ly * s) * sc;
    *oy = py + (lx * s + ly * c) * sc;
}

/* ---- backdrop ------------------------------------------------------------------ */
void draw_backdrop(apo_state *s, gsgfx *g, int biome, float cam_x, float cam_y)
{
    const apo_biome *b = &APO_BIOMES[biome % APO_BIOME_COUNT];
    uint16_t top = rgb565(b->top), bot = rgb565(b->bottom);
    for (int y = 0; y < APO_H; y++) {
        uint16_t c = mix565(top, bot, (float)y / APO_H);
        uint16_t *row = g->fb + y * g->pitch;
        for (int x = 0; x < APO_W; x++) row[x] = c;
    }
    float t = s->elapsed;
    float beat = 0.5f + 0.5f * sinf(t * PI_F);  /* the 120 bpm loop, one pulse per beat */
    uint16_t cloud = rgb565(b->cloud);
    /* Soft nebula: large dim discs give every locale its own air. */
    for (int i = 0; i < 6; i++) {
        uint32_t h = (uint32_t)biome * 977u + (uint32_t)i * 131u;
        float x = fmodf(hashf(h) * 600.f - cam_x * 0.06f + t * 2.f, 600.f) - 60.f;
        float y = hashf(h + 7) * 300.f - 15.f - cam_y * 0.06f;
        int r = 30 + (int)(hashf(h + 3) * 60);
        /* Concentric layers fade the cloud out toward its rim. */
        for (int k = 4; k >= 1; k--) gsgfx_disc(g, (int)x, (int)y, r * k / 4, cloud, 9);
    }
    for (int li = 0; li < b->nlayers; li++) {
        const apo_layer *L = &b->layers[li];
        uint16_t c = rgb565(L->color);
        float par = L->depth;
        int n = L->count;
        for (int i = 0; i < n; i++) {
            uint32_t h = (uint32_t)biome * 7919u + (uint32_t)li * 104729u + (uint32_t)i * 2654435761u;
            float bx = hashf(h) * (APO_W + 40), by = hashf(h + 1) * (APO_H + 40);
            float drift = t * (4.f + 10.f * par);
            float x = fmodf(bx - cam_x * par * 0.25f - drift + 4000.f, (float)(APO_W + 40)) - 20.f;
            float y = fmodf(by - cam_y * par * 0.25f + 4000.f, (float)(APO_H + 40)) - 20.f;
            float sz = L->size * (0.6f + 0.8f * hashf(h + 2));
            int a = (int)(L->alpha * (0.75f + 0.25f * beat));
            switch (L->kind) {
            case L_DOT:
                if (sz >= 1.5f) gsgfx_rect(g, (int)x, (int)y, 2, 2, c, a);
                else gsgfx_pixel_a(g, (int)x, (int)y, c, a);
                break;
            case L_ROCK: case L_SHARD: {
                float pts[16];
                int m = L->kind == L_ROCK ? 7 : 3;
                float rot = hashf(h + 5) * TAU_F + t * 0.1f * (hashf(h + 6) - 0.5f);
                for (int k = 0; k < m; k++) {
                    float ang = rot + TAU_F * k / m, rr = sz * (0.65f + 0.35f * hashf(h + 10 + k));
                    if (L->kind == L_SHARD && k == 0) rr *= 1.8f;
                    pts[k * 2] = x + cosf(ang) * rr;
                    pts[k * 2 + 1] = y + sinf(ang) * rr;
                }
                poly_fill(g, pts, m, c, a);
                outline(g, pts, m, mul565(c, 1.4f, 1.4f, 1.4f), a / 2);
                break;
            }
            case L_DUST: case L_GLOW: {
                /* Soft puffs: stacked discs fade toward the rim instead of reading as coins. */
                int rr = (int)(sz * (L->kind == L_GLOW ? 3.f : 2.f)) + 1;
                int aa = a / 6 + 3;
                for (int k = 3; k >= 1; k--) gsgfx_disc(g, (int)x, (int)y, rr * k / 3, c, aa);
                break;
            }
            case L_BUBBLE:
                gsgfx_circle(g, (int)x, (int)(fmodf(y - t * 12.f * par + 4000.f, APO_H + 40.f) - 20), (int)sz + 1, c);
                break;
            case L_BAND: {
                float yy = (float)i / n * APO_H + sinf(t * 0.2f + i) * 4.f - cam_y * par * 0.1f;
                gsgfx_rect(g, 0, (int)yy, APO_W, (int)(sz * 0.5f) + 1, c, a / 3);
                break;
            }
            case L_STREAK:
                line_a(g, x, y, x + sz * 2.f, y, c, a);
                break;
            case L_RIDGE: {
                if (i > 0) break;
                float base = APO_H - sz;
                for (int xx = 0; xx < APO_W; xx += 2) {
                    float hgt = sz * (0.6f + 0.4f * sinf((xx + cam_x * par) * 0.03f + biome) * sinf((xx + cam_x * par) * 0.011f));
                    gsgfx_rect(g, xx, (int)(base + sz - hgt), 2, (int)hgt + 1, c, L->alpha);
                }
                break;
            }
            case L_PLANET:
                if (i > 0) break;
                {
                    int r = sz < 4 ? 3 : (int)sz;
                    int px = 340 - (int)(cam_x * 0.03f), py = 80 - (int)(cam_y * 0.03f);
                    gsgfx_disc(g, px, py, r, c, 255);
                    gsgfx_disc(g, px - r / 4, py - r / 4, r * 3 / 4, mul565(c, 1.3f, 1.3f, 1.3f), 60);
                    if (sz < 4) gsgfx_glow(g, px, py, 10, gsg_rgb(90, 140, 255));
                }
                break;
            case L_RING:
                if (i > 2) break;
                arc_a(g, 340 - cam_x * 0.03f, 80 - cam_y * 0.03f, sz * (1.4f + 0.35f * i), 0, TAU_F, c, a / 2);
                break;
            }
        }
    }
}

/* ---- hulls ---------------------------------------------------------------------- */
void draw_player_ship(gsgfx *g, float px, float py, float angle, int level, float s, float flash, int thrust, float t)
{
    int tier = player_tier(level);
    float hue = fmodf(0.44f + level * 0.014f, 1.f);
    uint16_t dark = hsv565(hue, 0.58f, 0.50f), mid = hsv565(hue, 0.5f, 0.72f), edge = hsv565(hue, 0.32f, 0.98f);
    if (flash > 0) {
        mid = mix565(mid, gsg_rgb(255, 128, 115), fminf(1, flash * 2));
        edge = mix565(edge, gsg_rgb(255, 255, 255), fminf(1, flash * 2));
    }
    float fx = cosf(angle), fy = sinf(angle);
    float eng[8];
    int ne = player_engines(tier, eng);
    if (thrust) {
        float flick = 0.7f + 0.3f * sinf(t * 34.f);
        for (int i = 0; i < ne; i++) {
            float ax, ay;
            lpt(eng[i * 2], eng[i * 2 + 1], s, angle, px, py, &ax, &ay);
            float flame = (6.f + fabsf(eng[i * 2 + 1]) * 0.35f) * s * flick;
            float tri[6] = {ax - fy * 2.2f * s, ay + fx * 2.2f * s, ax + fy * 2.2f * s, ay - fx * 2.2f * s, ax - fx * flame, ay - fy * flame};
            poly_fill(g, tri, 3, gsg_rgb(90, 217, 255), 190);
            line_add(g, ax, ay, ax - fx * flame * 1.5f, ay - fy * flame * 1.5f, gsg_rgb(120, 130, 140));
        }
    }
    float panels[8 * 16], w[32];
    int counts[8];
    int np = player_panels(tier, panels, counts);
    uint16_t pc = mul565(dark, 1.15f, 1.15f, 1.2f);
    for (int i = 0; i < np; i++) {
        xform(panels + i * 16, counts[i], s, s, angle, px, py, w);
        poly_fill(g, w, counts[i], pc, 245);
        outline(g, w, counts[i], mid, 180);
    }
    float body[32];
    int nb = player_hull_points(tier, body);
    xform(body, nb, s, s, angle, px, py, w);
    poly_fill(g, w, nb, dark, 255);
    outline(g, w, nb, mid, 255);
    float lines[64];
    int nl = player_detail_lines(tier, lines);
    for (int i = 0; i < nl; i++) {
        float ax, ay, bx, by;
        lpt(lines[i * 4], lines[i * 4 + 1], s, angle, px, py, &ax, &ay);
        lpt(lines[i * 4 + 2], lines[i * 4 + 3], s, angle, px, py, &bx, &by);
        line_a(g, ax, ay, bx, by, edge, 255);
    }
    float ca, cb, cx, cy, nx, ny;
    player_canopy(tier, &ca, &cb);
    lpt(ca, 0, s, angle, px, py, &cx, &cy);
    lpt(cb, 0, s, angle, px, py, &nx, &ny);
    line_a(g, cx, cy, nx, ny, edge, 255);
    square(g, cx, cy, 2, gsg_rgb(255, 242, 178), 242);
    if (tier >= 3) {
        for (int side = -1; side <= 1; side += 2) {
            float mx, my;
            lpt(2.f + tier * 0.3f, 4.f * side + side * tier * 0.4f, s, angle, px, py, &mx, &my);
            gsgfx_disc(g, (int)mx, (int)my, 1, gsg_rgb(158, 173, 194), 255);
        }
    }
}

static void draw_enemy(gsgfx *g, const apo_enemy *e)
{
    uint16_t base = hsv565(e->hue, e->sat, e->kind == EK_DRONE ? 0.98f : e->bri);
    if (e->flash > 0) base = mix565(base, gsg_rgb(255, 255, 255), e->flash);
    if (e->frozen > 0) base = mix565(base, gsg_rgb(56, 158, 255), 0.94f);
    if (e->stun > 0) base = mix565(base, gsg_rgb(205, 158, 255), 0.5f);
    uint16_t shell = mul565(base, 0.34f, 0.30f, 0.44f);
    uint16_t plate = mul565(base, 0.55f, 0.5f, 0.62f);
    uint16_t inner = mul565(base, 0.78f, 0.72f, 0.82f);
    float ang = e->facing + sinf(e->age * 2.f + e->phase) * 0.07f;
    float r = e->radius;
    float pan[8 * 16], w[32];
    int counts[8];
    int np = enemy_panels(e->kind, pan, counts);
    for (int i = 0; i < np; i++) {
        xform(pan + i * 16, counts[i], r * e->hull_len, r * e->hull_wid * e->wing_span, ang, e->x, e->y, w);
        poly_fill(g, w, counts[i], plate, 242);
        outline(g, w, counts[i], base, 255);
    }
    float fit[16], fit2[16];
    int nf = fitting_shape(e->wing_style, fit);
    for (int i = 0; i < nf; i++) { fit2[i * 2] = fit[(nf - 1 - i) * 2]; fit2[i * 2 + 1] = -fit[(nf - 1 - i) * 2 + 1]; }
    xform(fit, nf, r * e->hull_len, r * e->hull_wid * e->wing_span, ang, e->x, e->y, w);
    poly_fill(g, w, nf, plate, 242);
    outline(g, w, nf, base, 200);
    xform(fit2, nf, r * e->hull_len, r * e->hull_wid * e->wing_span, ang, e->x, e->y, w);
    poly_fill(g, w, nf, plate, 242);
    outline(g, w, nf, base, 200);
    float body[24];
    int nb = enemy_hull_shape(e->kind, e->sides, e->phase, body);
    xform(body, nb, r * e->hull_len, r * e->hull_wid, ang, e->x, e->y, w);
    poly_fill(g, w, nb, shell, 242);
    float core[24];
    xform(body, nb, r * e->hull_len * 0.56f, r * e->hull_wid * 0.56f, ang, e->x, e->y, core);
    poly_fill(g, core, nb, inner, 242);
    outline(g, w, nb, base, 255);
    float trim[24];
    int nt = enemy_trim(e->kind, trim);
    for (int i = 0; i < nt; i++) {
        float ax, ay, bx, by;
        lpt(trim[i * 4] * e->hull_len, trim[i * 4 + 1] * e->hull_wid, r, ang, e->x, e->y, &ax, &ay);
        lpt(trim[i * 4 + 2] * e->hull_len, trim[i * 4 + 3] * e->hull_wid, r, ang, e->x, e->y, &bx, &by);
        line_a(g, ax, ay, bx, by, base, 255);
    }
    if (e->hull_tier >= 1)
        for (int sd = -1; sd <= 1; sd += 2) {
            float ax, ay, bx, by;
            lpt(-1.f, 0.35f * sd, r, ang, e->x, e->y, &ax, &ay);
            lpt(-1.5f, 0.62f * sd, r, ang, e->x, e->y, &bx, &by);
            line_a(g, ax, ay, bx, by, base, 255);
        }
    if (e->hull_tier >= 2)
        for (int sd = -1; sd <= 1; sd += 2) {
            float ax, ay, bx, by;
            lpt(0.95f, 0.5f * sd, r, ang, e->x, e->y, &ax, &ay);
            lpt(1.35f, 0.78f * sd, r, ang, e->x, e->y, &bx, &by);
            line_a(g, ax, ay, bx, by, base, 255);
        }
    uint16_t accent = mix565(hsv565(e->accent_hue, 0.55f, 1.f), gsg_rgb(255, 255, 255), 0.25f);
    if (e->flash > 0) accent = mix565(accent, gsg_rgb(255, 255, 255), e->flash);
    float ax, ay, bx, by;
    switch (e->paint_style) {
    case 0:
        lpt(0.55f * e->hull_len, 0, r, ang, e->x, e->y, &ax, &ay);
        lpt(-0.72f * e->hull_len, 0, r, ang, e->x, e->y, &bx, &by);
        line_a(g, ax, ay, bx, by, accent, 255);
        break;
    case 1:
        for (int sd = -1; sd <= 1; sd += 2) {
            lpt(0.45f * e->hull_len, 0.28f * e->hull_wid * sd, r, ang, e->x, e->y, &ax, &ay);
            lpt(-0.55f * e->hull_len, 0.42f * e->hull_wid * sd, r, ang, e->x, e->y, &bx, &by);
            line_a(g, ax, ay, bx, by, accent, 255);
        }
        break;
    case 2:
        lpt(-0.15f * e->hull_len, -0.55f * e->hull_wid, r, ang, e->x, e->y, &ax, &ay);
        lpt(-0.15f * e->hull_len, 0.55f * e->hull_wid, r, ang, e->x, e->y, &bx, &by);
        line_a(g, ax, ay, bx, by, accent, 255);
        break;
    case 3:
        for (int sd = -1; sd <= 1; sd += 2) {
            lpt(0, 0.47f * e->hull_wid * sd, r, ang, e->x, e->y, &ax, &ay);
            square(g, ax, ay, 2, accent, 255);
        }
        break;
    default: break;
    }
    lpt(0.28f * e->hull_len, 0, r, ang, e->x, e->y, &ax, &ay);
    square(g, ax, ay, 2, mix565(base, gsg_rgb(255, 255, 255), 0.6f), 255);
    if (e->kind == EK_ORBITER || e->kind == EK_DISC) arc_a(g, e->x, e->y, r * 1.28f, e->rot, e->rot + TAU_F, base, 140);
    if (e->kind == EK_LINKER) arc_a(g, e->x, e->y, r * 1.3f, e->rot, e->rot + 1.6f, gsg_rgb(255, 242, 255), 230);
    if (e->kind == EK_BROOD)
        for (int i = 0; i < 4; i++) {
            float a = e->rot * 0.6f + TAU_F * i / 4.f;
            square(g, e->x + cosf(a) * r * 1.18f, e->y + sinf(a) * r * 1.18f, 2, mix565(base, gsg_rgb(255, 204, 128), 0.55f), 255);
        }
    if (e->kind == EK_MINER) arc_a(g, e->x, e->y, r * 1.32f, e->rot, e->rot + 2.2f, gsg_rgb(255, 204, 115), 178);
    if (e->frozen > 0) {
        poly_fill(g, w, nb, gsg_rgb(56, 173, 255), 80);
        arc_a(g, e->x, e->y, r * 1.18f, e->age * 0.45f, e->age * 0.45f + 4.8f, gsg_rgb(163, 224, 255), 216);
    }
    if (e->dot_t > 0) gsgfx_pixel_add(g, (int)(e->x + sinf(e->age * 9) * r * 0.5f), (int)(e->y + cosf(e->age * 7) * r * 0.5f), gsg_rgb(140, 255, 70));
    if (e->max_hp > 30.f && e->hp < e->max_hp) {
        float bw = r * 1.6f;
        gsgfx_rect(g, (int)(e->x - bw * 0.5f), (int)(e->y - r - 5), (int)bw, 1, gsg_rgb(64, 13, 26), 230);
        gsgfx_rect(g, (int)(e->x - bw * 0.5f), (int)(e->y - r - 5), (int)(bw * clampf(e->hp / e->max_hp, 0, 1)), 1, gsg_rgb(255, 115, 89), 242);
    }
}

static void draw_shot(gsgfx *g, const apo_shot *b, int hostile)
{
    float sp = sqrtf(b->vx * b->vx + b->vy * b->vy);
    float ux = sp > 0 ? b->vx / sp : 1, uy = sp > 0 ? b->vy / sp : 0;
    int r = (int)(b->radius + 0.5f);
    switch (b->kind) {
    case WK_LASER: case WK_RAIL: case WK_ION: case WK_FLECHETTE: {
        float len = b->kind == WK_RAIL ? 14.f : 7.f;
        line_add(g, b->x - ux * len, b->y - uy * len, b->x, b->y, b->color);
        gsgfx_pixel(g, (int)b->x, (int)b->y, gsg_rgb(255, 255, 255));
        break;
    }
    case WK_ORB: case WK_TORPEDO: case WK_BOMB: case WK_STICKY: case WK_GRENADE: case WK_BARREL: case WK_NAPALM: case WK_ACID: case WK_GLOB: case WK_SQUID:
        gsgfx_glow(g, (int)b->x, (int)b->y, r + 3, mul565(b->color, 0.5f, 0.5f, 0.5f));
        gsgfx_disc(g, (int)b->x, (int)b->y, r, b->color, 230);
        gsgfx_disc(g, (int)b->x, (int)b->y, r / 2, gsg_rgb(255, 255, 255), 200);
        if (b->kind == WK_BOMB && b->fuse > 0 && ((int)(b->fuse * 12) & 1)) gsgfx_circle(g, (int)b->x, (int)b->y, r + 3, gsg_rgb(255, 80, 60));
        break;
    case WK_WAVE:
        arc_a(g, b->x, b->y, b->radius, atan2f(uy, ux) - 1.1f, atan2f(uy, ux) + 1.1f, b->color, (int)(255 * clampf(b->life / b->max_life, 0.2f, 1)));
        break;
    case WK_FLAME:
        gsgfx_disc(g, (int)b->x, (int)b->y, r, mix565(gsg_rgb(255, 240, 160), b->color, 1.f - b->life / b->max_life), 160);
        break;
    case WK_MISSILE:
        line_a(g, b->x - ux * 4, b->y - uy * 4, b->x, b->y, hostile ? b->color : gsg_rgb(230, 230, 230), 255);
        gsgfx_pixel(g, (int)b->x, (int)b->y, b->color);
        gsgfx_pixel_add(g, (int)(b->x - ux * 5), (int)(b->y - uy * 5), gsg_rgb(255, 160, 60));
        break;
    case WK_SAW: {
        float a = b->life * 20.f;
        for (int k = 0; k < 3; k++) line_add(g, b->x, b->y, b->x + cosf(a + k * 2.09f) * (r + 1), b->y + sinf(a + k * 2.09f) * (r + 1), b->color);
        break;
    }
    default:
        if (hostile) {
            gsgfx_disc(g, (int)b->x, (int)b->y, r, b->color, 255);
            gsgfx_pixel(g, (int)b->x, (int)b->y, gsg_rgb(255, 240, 240));
        } else {
            line_add(g, b->x - ux * 3, b->y - uy * 3, b->x, b->y, b->color);
            gsgfx_rect(g, (int)b->x - (r > 1), (int)b->y - (r > 1), r > 1 ? 2 : 1, r > 1 ? 2 : 1, b->color, 255);
        }
        break;
    }
}

static void draw_pickup(gsgfx *g, const apo_pickup *k, float t)
{
    float blink = (k->age > 11.f && ((int)(t * 10) & 1)) ? 0.4f : 1.f;
    int a = (int)(255 * blink);
    int x = (int)k->x, y = (int)k->y;
    switch (k->kind) {
    case PK_NANITE: case PK_SUPER: {
        int r = k->kind == PK_SUPER ? 2 : 1;
        uint16_t c = gsg_rgb(255, 64, 64);
        gsgfx_glow(g, x, y, 4 + r, gsg_rgb(90, 10, 10));
        gsgfx_rect(g, x - r - 1, y, 2 * r + 3, 1 + (r > 1), c, a);
        gsgfx_rect(g, x, y - r - 1, 1 + (r > 1), 2 * r + 3, c, a);
        break;
    }
    case PK_SHIELD:
        gsgfx_glow(g, x, y, 5, gsg_rgb(50, 30, 90));
        gsgfx_rect(g, x - 1, y - 1, 3, 3, gsg_rgb(170, 130, 255), a);
        break;
    case PK_WARD:
        gsgfx_glow(g, x, y, 8, gsg_rgb(60, 30, 100));
        gsgfx_disc(g, x, y, 3, gsg_rgb(190, 120, 255), a);
        arc_a(g, k->x, k->y, 5 + 2 * sinf(k->age * 4), 0, TAU_F, gsg_rgb(220, 190, 255), a / 2);
        break;
    case PK_GOLD:
        gsgfx_glow(g, x, y, 5, gsg_rgb(80, 60, 10));
        gsgfx_rect(g, x - 1 + (int)(sinf(k->spin) * 0.6f), y - 1, 1 + (int)(fabsf(cosf(k->spin)) * 2.f + 0.5f), 3, gsg_rgb(255, 220, 100), a);
        break;
    default:
        gsgfx_glow(g, x, y, 4, gsg_rgb(20, 60, 80));
        gsgfx_rect(g, x - 1, y - 1, 3, 3, gsg_rgb(120, 230, 255), a);
        break;
    }
}

void draw_world(apo_state *s, gsgfx *g)
{
    apo_player *p = &s->p;
    for (int i = 0; i < MAX_BLASTS; i++) {
        apo_blast *b = &s->blasts[i];
        if (!b->alive) continue;
        float k = b->t / b->max;
        arc_a(g, b->x, b->y, b->r * (0.3f + 0.7f * k), 0, TAU_F, b->color, (int)(255 * (1 - k)));
        if (k < 0.3f) gsgfx_glow(g, (int)b->x, (int)b->y, (int)(b->r * 0.6f), mul565(b->color, 0.4f, 0.4f, 0.4f));
    }
    for (int i = 0; i < MAX_PICKUPS; i++)
        if (s->pickups[i].alive) draw_pickup(g, &s->pickups[i], s->elapsed);
    for (int i = 0; i < MAX_ENEMIES; i++)
        if (s->enemies[i].alive) draw_enemy(g, &s->enemies[i]);
    for (int i = 0; i < MAX_EBEAMS; i++) {
        apo_ebeam *b = &s->ebeams[i];
        if (!b->alive) continue;
        if (!b->fired) {
            int a = (int)(60 + 120 * (b->t / EB_TELEGRAPH_F));
            line_a(g, b->x, b->y, b->x + b->dx * b->len, b->y + b->dy * b->len, gsg_rgb(255, 120, 90), ((int)(b->t * 20) & 1) ? a : a / 2);
        } else {
            for (int w = -2; w <= 2; w++)
                line_add(g, b->x - b->dy * w, b->y + b->dx * w, b->x + b->dx * b->len - b->dy * w, b->y + b->dy * b->len + b->dx * w,
                         w == 0 ? gsg_rgb(255, 240, 200) : gsg_rgb(160, 60, 40));
        }
    }
    if (p->beaming) {
        int hw = (int)(p->beam_w * 0.5f + 0.5f);
        float dx = p->beam_x1 - p->beam_x0, dy = p->beam_y1 - p->beam_y0, l = sqrtf(dx * dx + dy * dy);
        dx /= l; dy /= l;
        for (int w = -hw; w <= hw; w++)
            line_add(g, p->beam_x0 - dy * w, p->beam_y0 + dx * w, p->beam_x1 - dy * w, p->beam_y1 + dx * w,
                     w == 0 ? gsg_rgb(255, 255, 255) : mul565((uint16_t)p->beam_color, 0.6f, 0.6f, 0.6f));
    }
    if (p->cone_len > 0) {
        float tri[6] = {p->x, p->y,
                        p->x + cosf(p->angle - p->cone_half) * p->cone_len, p->y + sinf(p->angle - p->cone_half) * p->cone_len,
                        p->x + cosf(p->angle + p->cone_half) * p->cone_len, p->y + sinf(p->angle + p->cone_half) * p->cone_len};
        poly_fill(g, tri, 3, gsg_rgb(255, 72, 66), 90);
        line_a(g, tri[0], tri[1], tri[2], tri[3], gsg_rgb(255, 170, 150), 200);
        line_a(g, tri[0], tri[1], tri[4], tri[5], gsg_rgb(255, 170, 150), 200);
    }
    for (int i = 0; i < MAX_PBULLETS; i++)
        if (s->pshots[i].alive) draw_shot(g, &s->pshots[i], 0);
    for (int i = 0; i < MAX_EBULLETS; i++)
        if (s->eshots[i].alive) draw_shot(g, &s->eshots[i], 1);
    if (p->alive && !(p->invuln > 0 && ((int)(p->invuln * 15) & 1))) {
        float sc = player_scale(p);
        draw_player_ship(g, p->x, p->y, p->angle, p->ship_level, sc, p->hit_flash, p->thrusting, p->time_alive);
        float ss = sc / 0.8f;
        if (p->shield_active && (p->energy > 0 || p->overshield > 0)) {
            float r = 9.5f * ss + 2.5f * sinf(p->time_alive * 9.f);
            int a = (int)(255 * (0.45f + 0.25f * sinf(p->time_alive * 12.f)));
            arc_a(g, p->x, p->y, r, p->angle - 2.2f, p->angle + 2.2f, gsg_rgb(115, 242, 255), a);
        }
        float rr = 12.f * ss + 2.f;
        if (p->overshield > 0) {
            float frac = clampf(p->overshield / 44.f, 0, 1);
            arc_a(g, p->x, p->y, rr, 0, TAU_F, gsg_rgb(158, 128, 242), (int)(255 * (0.2f + 0.2f * frac)));
            arc_a(g, p->x, p->y, rr, -PI_F * 0.5f, -PI_F * 0.5f + TAU_F * frac, gsg_rgb(204, 189, 250), (int)(255 * (0.55f + 0.25f * frac)));
        }
        for (int i = 0; i < 4; i++) {
            float life = p->shield_marks[i][1] / 0.42f;
            if (life <= 0) continue;
            float half = 0.35f + 0.55f * (1 - life), a = p->shield_marks[i][0];
            arc_a(g, p->x, p->y, rr, a - half, a + half, gsg_rgb(255, 255, 255), (int)(255 * (0.3f + 0.65f * life)));
            if (life > 0.45f) arc_a(g, p->x, p->y, rr + 1, a - half, a + half, gsg_rgb(255, 255, 255), (int)(200 * life));
        }
        if (p->charge > 0.01f) {
            float cr = 10.5f * ss + 5.f;
            arc_a(g, p->x, p->y, cr, 0, TAU_F, gsg_rgb(128, 115, 102), 70);
            arc_a(g, p->x, p->y, cr, -PI_F * 0.5f, -PI_F * 0.5f + TAU_F * p->charge, gsg_rgb(255, 242, 153), (int)(255 * (0.35f + 0.5f * p->charge)));
        }
    }
    for (int i = 0; i < MAX_PARTS; i++) {
        apo_part *q = &s->parts[i];
        if (q->life <= 0) continue;
        uint16_t c = gsgfx_scale(q->color, (int)(256 * clampf(q->life / q->max, 0, 1)));
        if (q->size > 1) {
            gsgfx_pixel_add(g, (int)q->x, (int)q->y, c);
            gsgfx_pixel_add(g, (int)q->x + 1, (int)q->y, c);
            gsgfx_pixel_add(g, (int)q->x, (int)q->y + 1, c);
            gsgfx_pixel_add(g, (int)q->x + 1, (int)q->y + 1, c);
        } else gsgfx_pixel_add(g, (int)q->x, (int)q->y, c);
    }
    if (s->warp_t > 0) {
        /* Hyperspace streaks radiate from the ship while the locale changes. */
        float k = 1.f - fabsf((float)s->warp_t / 45.f - 1.f);
        uint16_t c = rgb565(APO_BIOMES[s->biome].accent);
        for (int i = 0; i < 140; i++) {
            float a = TAU_F * (float)((i * 2654435761u) & 0xFFFF) / 65536.f;
            float r0 = 20.f + (float)((i * 40503u) % 300) * k, len = 10.f + 70.f * k;
            line_add(g, p->x + cosf(a) * r0, p->y + sinf(a) * r0, p->x + cosf(a) * (r0 + len), p->y + sinf(a) * (r0 + len), gsgfx_scale(c, (int)(256 * k)));
        }
        if (s->warp_t > 35 && s->warp_t < 55) gsgfx_rect(g, 0, 0, APO_W, APO_H, gsg_rgb(255, 255, 255), (int)(200 * (1.f - fabsf((float)s->warp_t - 45.f) / 10.f)));
    }
}

/* ---- HUD -------------------------------------------------------------------------- */
static void bar(gsgfx *g, int x, int y, int w, int h, float frac, uint16_t c, uint16_t back)
{
    gsgfx_rect(g, x - 1, y - 1, w + 2, h + 2, gsg_rgb(0, 0, 0), 160);
    gsgfx_rect(g, x, y, w, h, back, 200);
    gsgfx_rect(g, x, y, (int)(w * clampf(frac, 0, 1)), h, c, 255);
}

void draw_hud(apo_state *s, gsgfx *g)
{
    apo_player *p = &s->p;
    char buf[64];
    uint16_t white = gsg_rgb(230, 240, 255), dim = gsg_rgb(140, 160, 190);
    uint16_t accent = rgb565(APO_BIOMES[s->biome].accent);
    /* Bars, top left, labelled as in the original: hull, energy, overshield, evolution. */
    int blink = p->hull < p->hull_max * 0.3f && ((int)(s->elapsed * 6) & 1);
    text_shadow(g, 5, 4, 1, dim, "HULL");
    bar(g, 30, 5, 64, 4, p->hull / fmaxf(p->hull_max, 1), blink ? gsg_rgb(255, 255, 255) : gsg_rgb(235, 90, 90), gsg_rgb(60, 20, 24));
    text_shadow(g, 5, 12, 1, dim, "NRG");
    bar(g, 30, 13, 64, 4, p->energy / fmaxf(p->energy_max, 1), gsg_rgb(90, 225, 245), gsg_rgb(15, 40, 60));
    text_shadow(g, 5, 20, 1, dim, "SHD");
    bar(g, 30, 21, 64, 4, p->overshield / 44.f, gsg_rgb(170, 140, 255), gsg_rgb(30, 22, 60));
    text_shadow(g, 5, 28, 1, dim, "EVO");
    bar(g, 30, 29, 64, 4, ech_progress(p->kills), accent, gsg_rgb(22, 26, 40));
    if (p->shield_active) text_shadow(g, 98, 12, 1, gsg_rgb(120, 240, 255), "SHIELD");
    if (p->coins > 0) {
        snprintf(buf, sizeof buf, "$%d", p->coins);
        text_shadow(g, 5, 37, 1, gsg_rgb(255, 220, 100), buf);
    }
    /* Kill count, top centre, pops when it changes. */
    snprintf(buf, sizeof buf, "%d", p->kills);
    int sc = s->kills_popped > 6 ? 4 : 3;
    text_center(g, 2, sc, s->kills_popped ? gsg_rgb(255, 255, 255) : white, buf);
    text_center(g, 2 + 7 * sc + 2, 1, dim, "KILLS");
    /* Echelon and its name, top right. */
    snprintf(buf, sizeof buf, "ECHELON %d %s", p->echelon, APO_TITLES[imin(p->echelon, MAX_ECHELON)]);
    text_shadow(g, APO_W - 5 - pf_width(buf, 1), 4, 1, accent, buf);
    if (p->ship_level < p->echelon) {
        snprintf(buf, sizeof buf, "HULL GEN %d", player_tier(p->ship_level) + 1);
        text_shadow(g, APO_W - 5 - pf_width(buf, 1), 13, 1, gsg_rgb(255, 170, 120), buf);
    }
    /* Guns, bottom left, by the GameStation Go button that fires them. */
    const apo_weapon *w0 = &APO_WEAPONS[p->weapon[0]];
    snprintf(buf, sizeof buf, "Y %s", w0->name);
    text_shadow(g, 5, APO_H - 20, 1, white, buf);
    int slots = weapon_slots_for(p->ship_level);
    if (slots > 1) {
        snprintf(buf, sizeof buf, "X %s", APO_WEAPONS[p->weapon[1]].name);
        text_shadow(g, 5, APO_H - 11, 1, white, buf);
    }
    if (p->charge > 0.01f) {
        snprintf(buf, sizeof buf, "CHARGE %d%%", (int)(p->charge * 100));
        text_shadow(g, 5, APO_H - 29, 1, gsg_rgb(255, 242, 153), buf);
    }
    snprintf(buf, sizeof buf, "%d/%d WEAPONS", slots, APO_WEAPON_COUNT);
    text_shadow(g, APO_W - 5 - pf_width(buf, 1), APO_H - 11, 1, dim, buf);
    if (p->practice) text_shadow(g, APO_W - 5 - pf_width("PRACTICE", 1), APO_H - 20, 1, gsg_rgb(255, 200, 120), "PRACTICE");
    /* Rung banner: the locale and the new title, after each jump. */
    if (s->banner_t > 0 && s->warp_t == 0) {
        int a = s->banner_t > 150 ? (180 - s->banner_t) * 8 : s->banner_t < 40 ? s->banner_t * 6 : 255;
        if (a > 255) a = 255;
        uint16_t c1 = gsgfx_scale(accent, a + 1), c2 = gsgfx_scale(white, a + 1);
        snprintf(buf, sizeof buf, "ECHELON %d", p->echelon);
        text_center(g, 70, 1, c2, buf);
        text_center(g, 82, 2, c1, APO_TITLES[imin(p->echelon, MAX_ECHELON)]);
        text_center(g, 104, 1, gsgfx_scale(dim, a + 1), APO_BIOMES[s->biome].name);
    }
    if (s->flash > 0) gsgfx_rect(g, 0, 0, APO_W, APO_H, gsg_rgb(220, 255, 250), (int)(s->flash * 60));
}
