/* lumen.c - "Lumen", a demo game built for GameStation Go's odd controls.
 *
 * Guard a light core from inbound shards.
 *   Paddle (or L1/R1)                    rotates a shield arc around core
 *   Trackball or D-pad                   aims a reticle anywhere on screen
 *   A or B                               fires a pulse that bursts at reticle
 *   Keypad 1-9                           spends full charge on a nova in matching screen sector
 *   Start                                start / pause      Select  control test overlay
 *
 * Everything mutable lives in `state`, so gsgsim can rewind, replay and
 * hot-reload this cart without losing a run.
 */
#include <gsg/gfx.h>
#include <math.h>
#include <string.h>

#define MAX_SHARDS 96
#define MAX_PARTS 384
#define MAX_PULSES 6
#define MAX_VOICES 6
#define MAX_STARS 140
#define PI_F 3.14159265f
#define CORE_X (GSG_SCREEN_W / 2)
#define CORE_Y (GSG_SCREEN_H / 2)
#define CORE_R 26.f
#define SHIELD_R 74.f
#define SHIELD_HALF (PI_F * 0.30f)

enum { MODE_TITLE, MODE_PLAY, MODE_PAUSE, MODE_OVER };

typedef struct { float x, y, vx, vy, spin, rot; int alive, size; } shard;
typedef struct { float x, y, vx, vy; int life, max; uint16_t color; } particle;
typedef struct { float x, y, tx, ty, t; int alive; } pulse;
typedef struct { float freq, slide; int len, age, wave; float vol; uint32_t phase; } voice;
typedef struct { float x, y, z; } star;

typedef struct state {
    uint32_t rng;
    int32_t mode;
    int32_t score, best, wave, health, combo;
    float charge;              /* 0..1, nova ready at 1 */
    float shield_offset;       /* added to paddle angle */
    float shield_angle;
    float aim_x, aim_y;
    int32_t aim_hold;          /* frames D-pad has been held, for acceleration */
    int32_t spawn_timer, wave_left, flash, shake, nova_sector, nova_t;
    int32_t show_test;
    shard shards[MAX_SHARDS];
    particle parts[MAX_PARTS];
    pulse pulses[MAX_PULSES];
    voice voices[MAX_VOICES];
    star stars[MAX_STARS];
} state;

/* ---- helpers ------------------------------------------------------------ */
static uint32_t rnd(state *s)
{
    s->rng = s->rng * 1664525u + 1013904223u;
    return s->rng >> 8;
}
static float frand(state *s, float lo, float hi) { return lo + (hi - lo) * (float)(rnd(s) & 0xFFFF) / 65535.f; }

static float wrap_angle(float a)
{
    while (a > PI_F) a -= 2 * PI_F;
    while (a < -PI_F) a += 2 * PI_F;
    return a;
}

static void sfx(state *s, float freq, float slide, int len, int wave, float vol)
{
    int best = 0;
    for (int i = 0; i < MAX_VOICES; i++)
        if (s->voices[i].age >= s->voices[i].len) { best = i; break; }
        else if (s->voices[i].age > s->voices[best].age) best = i;
    voice *v = &s->voices[best];
    v->freq = freq; v->slide = slide; v->len = len; v->age = 0; v->wave = wave; v->vol = vol; v->phase = 0;
}

static void burst(state *s, float x, float y, int n, uint16_t color, float speed)
{
    for (int i = 0; i < MAX_PARTS && n > 0; i++) {
        particle *p = &s->parts[i];
        if (p->life > 0) continue;
        float a = frand(s, 0, 2 * PI_F), v = frand(s, 0.3f, 1.f) * speed;
        p->x = x; p->y = y; p->vx = cosf(a) * v; p->vy = sinf(a) * v;
        p->max = p->life = 20 + (int)(rnd(s) % 30);
        p->color = color;
        n--;
    }
}

static void spawn_shard(state *s)
{
    for (int i = 0; i < MAX_SHARDS; i++) {
        shard *h = &s->shards[i];
        if (h->alive) continue;
        float a = frand(s, 0, 2 * PI_F), dist = 640.f;
        h->x = CORE_X + cosf(a) * dist;
        h->y = CORE_Y + sinf(a) * dist * 0.7f;
        float speed = 0.9f + s->wave * 0.12f + frand(s, 0, 0.6f);
        float aim = atan2f(CORE_Y - h->y, CORE_X - h->x) + frand(s, -0.12f, 0.12f);
        h->vx = cosf(aim) * speed;
        h->vy = sinf(aim) * speed;
        h->size = 7 + (int)(rnd(s) % 8);
        h->spin = frand(s, -0.08f, 0.08f);
        h->rot = 0;
        h->alive = 1;
        return;
    }
}

static void start_game(state *s)
{
    uint32_t seed = s->rng, best = (uint32_t)s->best;
    star stars[MAX_STARS];
    memcpy(stars, s->stars, sizeof stars);
    memset(s, 0, sizeof *s);
    memcpy(s->stars, stars, sizeof stars);
    s->rng = seed;
    s->best = (int32_t)best;
    s->mode = MODE_PLAY;
    s->health = 5;
    s->wave = 1;
    s->wave_left = 12;
    s->aim_x = CORE_X + 160;
    s->aim_y = CORE_Y;
    s->nova_sector = -1;
    sfx(s, 220, 4, 30, 0, 0.5f);
}

static void lights(const gsg_host *h, const state *s)
{
    int playing = s->mode == MODE_PLAY;
    h->led_set(GSG_LED_PADDLE, playing ? 255 : 60);
    h->led_set(GSG_LED_TRACKBALL, playing ? 255 : 60);
    h->led_set(GSG_LED_ABXY, playing ? 200 : 60);
    h->led_set(GSG_LED_KEYPAD, s->charge >= 1.f ? 255 : 20);
    h->led_set(GSG_LED_START_SELECT, playing ? 40 : 255);
    h->led_set(GSG_LED_DPAD, 80);
    h->led_set(GSG_LED_SHOULDERS, 80);
    h->led_set(GSG_LED_COIN, 0);
}

static void watches(const gsg_host *h)
{
    GSG_WATCH(h, state, mode, GSG_WATCH_I32);
    GSG_WATCH(h, state, score, GSG_WATCH_I32);
    GSG_WATCH(h, state, wave, GSG_WATCH_I32);
    GSG_WATCH(h, state, health, GSG_WATCH_I32);
    GSG_WATCH(h, state, charge, GSG_WATCH_F32);
    GSG_WATCH(h, state, shield_angle, GSG_WATCH_F32);
    GSG_WATCH(h, state, aim_x, GSG_WATCH_F32);
    GSG_WATCH(h, state, aim_y, GSG_WATCH_F32);
    GSG_WATCH(h, state, rng, GSG_WATCH_HEX32);
}

/* ---- lifecycle ------------------------------------------------------------ */
static void init(const gsg_host *h, void *mem)
{
    state *s = (state *)mem;
    s->rng = 0x1234567u;
    for (int i = 0; i < MAX_STARS; i++) {
        s->stars[i].x = frand(s, 0, GSG_SCREEN_W);
        s->stars[i].y = frand(s, 0, GSG_SCREEN_H);
        s->stars[i].z = frand(s, 0.2f, 1.f);
    }
    s->mode = MODE_TITLE;
    s->nova_sector = -1;
    watches(h);
    lights(h, s);
    h->log("Lumen: paddle or L1/R1 shields, trackball or D-pad aims, A fires, keypad novas");
}

static void reload(const gsg_host *h, void *mem)
{
    watches(h);
    lights(h, (state *)mem);
}

/* ---- simulation ----------------------------------------------------------- */
static void update(const gsg_host *h, state *s, const gsg_input *in)
{
    if (in->pressed & GSG_BTN_SELECT) s->show_test = !s->show_test;
    for (int i = 0; i < MAX_STARS; i++) {
        s->stars[i].x -= s->stars[i].z * 0.35f;
        if (s->stars[i].x < 0) s->stars[i].x += GSG_SCREEN_W;
    }
    for (int i = 0; i < MAX_PARTS; i++) {
        particle *p = &s->parts[i];
        if (p->life <= 0) continue;
        p->x += p->vx; p->y += p->vy; p->vx *= 0.96f; p->vy *= 0.96f; p->life--;
    }
    if (s->flash > 0) s->flash--;
    if (s->shake > 0) s->shake--;

    if (s->mode == MODE_TITLE || s->mode == MODE_OVER) {
        if (in->pressed & (GSG_BTN_START | GSG_BTN_A)) start_game(s);
        rnd(s);   /* stir seed with player timing */
        return;
    }
    if (in->pressed & GSG_BTN_START) {
        s->mode = s->mode == MODE_PAUSE ? MODE_PLAY : MODE_PAUSE;
        return;
    }
    if (s->mode == MODE_PAUSE) return;

    /* Shield: spinner position as an angle (it wraps, so it turns forever); shoulders nudge an offset. */
    if (in->held & GSG_BTN_L1) s->shield_offset -= 0.07f;
    if (in->held & GSG_BTN_R1) s->shield_offset += 0.07f;
    s->shield_angle = wrap_angle((float)in->paddle / 32768.f * PI_F + s->shield_offset);

    /* Aim: trackball moves the reticle directly; D-pad steers it in eight
     * directions, starting slow for precision and speeding up while held. */
    s->aim_x += in->trackball_dx * 1.2f;
    s->aim_y += in->trackball_dy * 1.2f;
    {
        int dx = ((in->held & GSG_BTN_RIGHT) != 0) - ((in->held & GSG_BTN_LEFT) != 0);
        int dy = ((in->held & GSG_BTN_DOWN) != 0) - ((in->held & GSG_BTN_UP) != 0);
        if (dx || dy) {
            float speed = 4.f + (s->aim_hold < 20 ? (float)s->aim_hold : 20.f) * 0.4f;   /* 4..12 px/frame */
            if (dx && dy) speed *= 0.7071f;
            s->aim_x += dx * speed;
            s->aim_y += dy * speed;
            s->aim_hold++;
        } else {
            s->aim_hold = 0;
        }
    }
    if (s->aim_x < 8) s->aim_x = 8;
    if (s->aim_x > GSG_SCREEN_W - 8) s->aim_x = GSG_SCREEN_W - 8;
    if (s->aim_y < 8) s->aim_y = 8;
    if (s->aim_y > GSG_SCREEN_H - 8) s->aim_y = GSG_SCREEN_H - 8;

    if (in->pressed & (GSG_BTN_A | GSG_BTN_B)) {
        for (int i = 0; i < MAX_PULSES; i++)
            if (!s->pulses[i].alive) {
                pulse *p = &s->pulses[i];
                p->alive = 1; p->t = 0; p->x = CORE_X; p->y = CORE_Y; p->tx = s->aim_x; p->ty = s->aim_y;
                sfx(s, 900, -18, 10, 1, 0.35f);
                break;
            }
    }

    /* Nova: keypad 1-9 maps to a 3x3 grid, 1 top-left like a phone keypad. */
    if (s->charge >= 1.f) {
        for (int k = 1; k <= 9; k++)
            if (in->keys_pressed & GSG_KEY(k)) {
                s->nova_sector = k - 1;
                s->nova_t = 0;
                s->charge = 0;
                s->flash = 10;
                s->shake = 12;
                sfx(s, 120, -1.5f, 50, 2, 0.8f);
                h->marker("nova");
                break;
            }
    }
    if (s->nova_sector >= 0) {
        float cw = GSG_SCREEN_W / 3.f, ch = GSG_SCREEN_H / 3.f;
        float x0 = (s->nova_sector % 3) * cw, y0 = (s->nova_sector / 3) * ch;
        for (int i = 0; i < MAX_SHARDS; i++) {
            shard *sh = &s->shards[i];
            if (sh->alive && sh->x >= x0 && sh->x < x0 + cw && sh->y >= y0 && sh->y < y0 + ch) {
                sh->alive = 0;
                s->score += 25;
                burst(s, sh->x, sh->y, 14, gsg_rgb(255, 240, 160), 5);
            }
        }
        if (++s->nova_t > 24) s->nova_sector = -1;
    }

    /* Pulses travel then burst */
    for (int i = 0; i < MAX_PULSES; i++) {
        pulse *p = &s->pulses[i];
        if (!p->alive) continue;
        p->t += 0.09f;
        p->x = CORE_X + (p->tx - CORE_X) * p->t;
        p->y = CORE_Y + (p->ty - CORE_Y) * p->t;
        if (p->t >= 1.f) {
            p->alive = 0;
            burst(s, p->tx, p->ty, 24, gsg_rgb(120, 220, 255), 4);
            sfx(s, 300, -6, 14, 2, 0.4f);
            int kills = 0;
            for (int j = 0; j < MAX_SHARDS; j++) {
                shard *sh = &s->shards[j];
                float dx = sh->x - p->tx, dy = sh->y - p->ty;
                if (sh->alive && dx * dx + dy * dy < 56 * 56) {
                    sh->alive = 0;
                    kills++;
                    burst(s, sh->x, sh->y, 10, gsg_rgb(255, 120, 200), 3);
                }
            }
            if (kills) {
                s->combo = kills > 1 ? s->combo + kills : 0;
                s->score += kills * 10 * (kills > 1 ? kills : 1);
                s->charge += 0.08f * kills;
                if (s->charge > 1.f) s->charge = 1.f;
            }
        }
    }

    /* Waves */
    if (s->wave_left > 0 && --s->spawn_timer <= 0) {
        spawn_shard(s);
        s->wave_left--;
        s->spawn_timer = 50 - s->wave * 3 < 14 ? 14 : 50 - s->wave * 3;
    }
    int alive = 0;

    /* Shards */
    for (int i = 0; i < MAX_SHARDS; i++) {
        shard *sh = &s->shards[i];
        if (!sh->alive) continue;
        alive++;
        sh->x += sh->vx; sh->y += sh->vy; sh->rot += sh->spin;
        float dx = sh->x - CORE_X, dy = sh->y - CORE_Y, d = sqrtf(dx * dx + dy * dy);
        if (d < SHIELD_R + sh->size && d > SHIELD_R - 10) {
            float diff = wrap_angle(atan2f(dy, dx) - s->shield_angle);
            if (fabsf(diff) < SHIELD_HALF) {
                sh->alive = 0;
                s->score += 5;
                s->charge += 0.05f;
                if (s->charge > 1.f) s->charge = 1.f;
                burst(s, sh->x, sh->y, 12, gsg_rgb(80, 230, 255), 3.5f);
                sfx(s, 640 + (rnd(s) % 200), 8, 6, 0, 0.3f);
                continue;
            }
        }
        if (d < CORE_R + sh->size) {
            sh->alive = 0;
            s->health--;
            s->flash = 8;
            s->shake = 14;
            burst(s, sh->x, sh->y, 30, gsg_rgb(255, 80, 60), 5);
            sfx(s, 160, -2, 26, 2, 0.7f);
            if (s->health <= 0) {
                s->mode = MODE_OVER;
                if (s->score > s->best) s->best = s->score;
                burst(s, CORE_X, CORE_Y, 120, gsg_rgb(255, 200, 120), 7);
                h->marker("game over");
            }
        }
    }
    if (s->wave_left == 0 && alive == 0) {
        s->wave++;
        s->wave_left = 10 + s->wave * 4;
        s->spawn_timer = 90;
        sfx(s, 440, 6, 40, 0, 0.4f);
        h->log("wave %d", s->wave);
    }
}

/* ---- rendering ------------------------------------------------------------ */
static void draw_shard(gsgfx *g, const shard *sh, int ox, int oy)
{
    float px[4], py[4];
    for (int k = 0; k < 4; k++) {
        float a = sh->rot + k * PI_F / 2, r = sh->size * (k % 2 ? 0.6f : 1.f);
        px[k] = sh->x + cosf(a) * r + ox;
        py[k] = sh->y + sinf(a) * r + oy;
    }
    gsgfx_glow(g, (int)sh->x + ox, (int)sh->y + oy, sh->size * 3, gsg_rgb(120, 30, 70));
    for (int k = 0; k < 4; k++)
        gsgfx_line(g, (int)px[k], (int)py[k], (int)px[(k + 1) % 4], (int)py[(k + 1) % 4], gsg_rgb(255, 120, 200), 1);
}

static void draw_test_overlay(gsgfx *g, const gsg_input *in)
{
    gsgfx_rect(g, 24, 120, 330, 330, gsg_rgb(0, 0, 0), 200);
    gsgfx_frame(g, 24, 120, 330, 330, gsg_rgb(80, 220, 255));
    gsgfx_text(g, 40, 134, 2, gsg_rgb(80, 220, 255), "CONTROL TEST");
    static const char *n[GSG_BTN_COUNT] = {"UP", "DOWN", "LEFT", "RIGHT", "A", "B", "X", "Y",
                                           "L1", "R1", "L2", "R2", "SELECT", "START", "HOME", "COIN"};
    for (int i = 0; i < GSG_BTN_COUNT; i++) {
        int on = (in->held >> i) & 1;
        int x = 40 + (i % 2) * 150, y = 166 + (i / 2) * 22;
        gsgfx_rect(g, x, y, 12, 12, on ? gsg_rgb(80, 255, 140) : gsg_rgb(50, 55, 65), 255);
        gsgfx_text(g, x + 20, y + 2, 1, gsg_rgb(220, 220, 230), n[i]);
    }
    gsgfx_textf(g, 40, 352, 1, gsg_rgb(220, 220, 230), "KEYPAD %03X  BALL %+d %+d", in->keys_held,
                in->trackball_dx, in->trackball_dy);
    gsgfx_textf(g, 40, 368, 1, gsg_rgb(220, 220, 230), "PADDLE %+6d  DELTA %+d", in->paddle, in->paddle_delta);
    int px = 40 + (int)((in->paddle + 32768) * 290L / 65535);
    gsgfx_rect(g, 40, 388, 290, 6, gsg_rgb(50, 55, 65), 255);
    gsgfx_rect(g, px - 3, 384, 6, 14, gsg_rgb(80, 220, 255), 255);
    gsgfx_text(g, 40, 420, 1, gsg_rgb(140, 150, 170), "SELECT closes");
}

static void render(const gsg_host *h, const state *s, const gsg_input *in)
{
    gsgfx g = gsgfx_from_host(h);
    int ox = 0, oy = 0;
    if (s->shake > 0) {
        ox = (int)((s->rng >> 3) % 9) - 4;
        oy = (int)((s->rng >> 7) % 9) - 4;
    }
    /* background gradient */
    for (int y = 0; y < GSG_SCREEN_H; y++) {
        uint16_t c = gsg_rgb((uint8_t)(6 + y / 40), (uint8_t)(8 + y / 30), (uint8_t)(20 + y / 16));
        gsgfx_rect(&g, 0, y, GSG_SCREEN_W, 1, c, 255);
    }
    for (int i = 0; i < MAX_STARS; i++) {
        uint8_t b = (uint8_t)(70 + s->stars[i].z * 150);
        gsgfx_pixel(&g, (int)s->stars[i].x, (int)s->stars[i].y, gsg_rgb(b, b, (uint8_t)(b + 30 > 255 ? 255 : b + 30)));
    }
    if (s->nova_sector >= 0) {
        int cw = GSG_SCREEN_W / 3, ch = GSG_SCREEN_H / 3;
        int a = 200 - s->nova_t * 8;
        gsgfx_rect(&g, (s->nova_sector % 3) * cw, (s->nova_sector / 3) * ch, cw, ch, gsg_rgb(255, 230, 150), a < 0 ? 0 : a);
    }

    /* core */
    float pulse_k = 0.5f + 0.5f * sinf((float)in->frame * 0.08f);
    gsgfx_glow(&g, CORE_X + ox, CORE_Y + oy, (int)(110 + 20 * pulse_k), gsg_rgb(30, 90, 140));
    gsgfx_disc(&g, CORE_X + ox, CORE_Y + oy, (int)CORE_R, gsg_rgb(200, 245, 255), 255);
    for (int i = 0; i < s->health; i++) {
        float a = -PI_F / 2 + i * 2 * PI_F / 5;
        gsgfx_disc(&g, CORE_X + ox + (int)(cosf(a) * 12), CORE_Y + oy + (int)(sinf(a) * 12), 3, gsg_rgb(40, 120, 180), 255);
    }

    if (s->mode != MODE_TITLE) {
        /* shield arc */
        for (int k = -24; k <= 24; k++) {
            float a = s->shield_angle + SHIELD_HALF * k / 24.f;
            int x = CORE_X + ox + (int)(cosf(a) * SHIELD_R), y = CORE_Y + oy + (int)(sinf(a) * SHIELD_R);
            gsgfx_glow(&g, x, y, 10, gsg_rgb(20, 70, 110));
            gsgfx_disc(&g, x, y, 3, gsg_rgb(140, 240, 255), 255);
        }
        for (int i = 0; i < MAX_SHARDS; i++)
            if (s->shards[i].alive) draw_shard(&g, &s->shards[i], ox, oy);
        for (int i = 0; i < MAX_PULSES; i++)
            if (s->pulses[i].alive) {
                gsgfx_line(&g, CORE_X + ox, CORE_Y + oy, (int)s->pulses[i].x + ox, (int)s->pulses[i].y + oy,
                           gsg_rgb(40, 110, 160), 1);
                gsgfx_glow(&g, (int)s->pulses[i].x + ox, (int)s->pulses[i].y + oy, 18, gsg_rgb(120, 220, 255));
            }
        /* reticle */
        int ax = (int)s->aim_x, ay = (int)s->aim_y;
        gsgfx_circle(&g, ax, ay, 14, gsg_rgb(120, 220, 255));
        gsgfx_rect(&g, ax - 22, ay, 10, 1, gsg_rgb(120, 220, 255), 255);
        gsgfx_rect(&g, ax + 13, ay, 10, 1, gsg_rgb(120, 220, 255), 255);
        gsgfx_rect(&g, ax, ay - 22, 1, 10, gsg_rgb(120, 220, 255), 255);
        gsgfx_rect(&g, ax, ay + 13, 1, 10, gsg_rgb(120, 220, 255), 255);
    }
    for (int i = 0; i < MAX_PARTS; i++) {
        const particle *p = &s->parts[i];
        if (p->life <= 0) continue;
        uint16_t c = gsgfx_scale(p->color, 256 * p->life / p->max);
        gsgfx_pixel_add(&g, (int)p->x + ox, (int)p->y + oy, c);
        gsgfx_pixel_add(&g, (int)p->x + ox + 1, (int)p->y + oy, c);
        gsgfx_pixel_add(&g, (int)p->x + ox, (int)p->y + oy + 1, c);
    }
    if (s->flash > 0) gsgfx_rect(&g, 0, 0, GSG_SCREEN_W, GSG_SCREEN_H, gsg_rgb(255, 255, 255), s->flash * 12);

    /* HUD */
    if (s->mode != MODE_TITLE) {
    gsgfx_textf(&g, 24, 20, 3, gsg_rgb(230, 240, 255), "%06d", s->score);
    gsgfx_textf(&g, 24, 52, 2, gsg_rgb(120, 140, 170), "WAVE %d   BEST %06d", s->wave, s->best);
    gsgfx_rect(&g, GSG_SCREEN_W - 244, 24, 220, 14, gsg_rgb(30, 36, 50), 255);
    gsgfx_rect(&g, GSG_SCREEN_W - 244, 24, (int)(220 * s->charge), 14,
               s->charge >= 1.f ? gsg_rgb(255, 230, 120) : gsg_rgb(80, 180, 255), 255);
    gsgfx_text(&g, GSG_SCREEN_W - 244, 46, 1, gsg_rgb(140, 150, 170),
               s->charge >= 1.f ? "NOVA READY - KEYPAD 1-9" : "CHARGE");
    }

    if (s->mode == MODE_TITLE) {
        const char *t = "LUMEN";
        gsgfx_text(&g, CORE_X - gsgfx_text_width(t, 10) / 2, 120, 10, gsg_rgb(200, 240, 255), t);
        const char *l1 = "PADDLE OR L1 R1 TURNS SHIELD   TRACKBALL OR D-PAD AIMS";
        const char *l1b = "A FIRES   KEYPAD 1-9 NOVAS";
        gsgfx_text(&g, CORE_X - gsgfx_text_width(l1, 2) / 2, 412, 2, gsg_rgb(140, 170, 210), l1);
        gsgfx_text(&g, CORE_X - gsgfx_text_width(l1b, 2) / 2, 440, 2, gsg_rgb(140, 170, 210), l1b);
        if ((in->frame / 30) % 2) {
            const char *l2 = "PRESS START";
            gsgfx_text(&g, CORE_X - gsgfx_text_width(l2, 3) / 2, 480, 3, gsg_rgb(255, 230, 140), l2);
        }
    } else if (s->mode == MODE_PAUSE) {
        gsgfx_text(&g, CORE_X - gsgfx_text_width("PAUSED", 5) / 2, 160, 5, gsg_rgb(255, 230, 140), "PAUSED");
    } else if (s->mode == MODE_OVER) {
        gsgfx_text(&g, CORE_X - gsgfx_text_width("CORE LOST", 6) / 2, 140, 6, gsg_rgb(255, 120, 100), "CORE LOST");
        gsgfx_textf(&g, CORE_X - 200, 430, 2, gsg_rgb(200, 210, 230), "SCORE %06d  -  START TO RETRY", s->score);
    }
    if (s->show_test) draw_test_overlay(&g, in);
}

static void mix_audio(const gsg_host *h, state *s)
{
    int16_t buf[GSG_AUDIO_FRAMES_PER_TICK * 2];
    for (int i = 0; i < GSG_AUDIO_FRAMES_PER_TICK; i++) {
        float acc = 0;
        for (int v = 0; v < MAX_VOICES; v++) {
            voice *vo = &s->voices[v];
            if (vo->age >= vo->len) continue;
            float env = 1.f - (float)vo->age / vo->len;
            float f = vo->freq + vo->slide * vo->age;
            if (f < 30) f = 30;
            vo->phase += (uint32_t)(f * 65536.f / GSG_AUDIO_RATE);
            float smp;
            if (vo->wave == 0) smp = (vo->phase & 0x8000) ? 1.f : -1.f;                 /* square */
            else if (vo->wave == 1) smp = ((vo->phase & 0xFFFF) / 32768.f) - 1.f;      /* saw */
            else { s->rng = s->rng * 1103515245u + 12345u; smp = ((s->rng >> 16) & 0xFFFF) / 32768.f - 1.f; } /* noise */
            acc += smp * env * vo->vol;
        }
        int16_t out = (int16_t)(acc * 5000.f);
        buf[i * 2] = buf[i * 2 + 1] = out;
    }
    /* advance voice ages once per tick (lengths are in frames) */
    for (int v = 0; v < MAX_VOICES; v++)
        if (s->voices[v].age < s->voices[v].len) s->voices[v].age++;
    h->audio_push(buf, GSG_AUDIO_FRAMES_PER_TICK);
}

static void frame(const gsg_host *h, void *mem, const gsg_input *in)
{
    state *s = (state *)mem;
    int prev_mode = s->mode;
    update(h, s, in);
    if (s->mode != prev_mode || (in->frame % 15) == 0) lights(h, s);
    render(h, s, in);
    mix_audio(h, s);
}

static const gsg_cart cart = {
    GSG_API_VERSION, "Lumen", "AGSGE", sizeof(state), init, reload, frame, NULL,
};

GSG_EXPORT const gsg_cart *gsg_cart_entry(void) { return &cart; }
