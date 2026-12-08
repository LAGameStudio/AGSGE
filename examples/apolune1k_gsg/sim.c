/*
 * sim.c - the playfield: ship, swarm, fire, drops and the echelon climb.
 *
 * Ported from Apolune 1K's World.gd, Player.gd, Enemy.gd and Pickup.gd at the
 * original 480x270 arena size. Everything steps at a fixed 1/60 s.
 */
#include "apo.h"

#define W ((float)APO_W)
#define H ((float)APO_H)
#define WRAP_MARGIN 10.f
#define OVERSHIELD_MAX 44.f
#define CHARGE_TIME 0.9f
#define CHARGE_MIN 0.15f
#define EB_TELEGRAPH 0.55f
#define EB_BURN 0.30f
#define DROP_CHANCE 0.28f
#define DROP_CHANCE_HURT 0.45f
#define NANITE_SHARE 0.28f
#define NANITE_SHARE_HURT 0.45f
#define NANITE_HIT_CHANCE 0.60f
#define SHIELD_SHARE 0.17f
#define GOLD_CHANCE 0.45f
#define WARD_CHANCE 0.10f
#define PULL_RADIUS 34.f
#define REBIRTH_INVULN 2.f
#define REBIRTH_CLEAR 76.f
#define JUMP_MIN_ECHELON 10
#define JUMP_REVERSE_ECHELON 14
#define JUMP_STRAFE_ECHELON 20
#define JUMP_TAP_WINDOW 0.28f
#define WARP_FRAMES 90


uint32_t apo_rand(apo_state *s)
{
    uint32_t x = s->rng ? s->rng : 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    s->rng = x;
    return x;
}
float apo_frand(apo_state *s, float lo, float hi) { return lo + (hi - lo) * (float)(apo_rand(s) >> 8) / 16777215.f; }
static int irand(apo_state *s, int lo, int hi) { return lo + (int)(apo_rand(s) % (uint32_t)(hi - lo + 1)); }

int player_tier(int level) { return imin(imax(level / 3, 0), 6); }
float player_scale(const apo_player *p)
{
    float s = 1.f + fminf(0.9f, p->ship_level * 0.055f);
    return s * 0.8f;
}

/* ---- effects --------------------------------------------------------------- */
static void part(apo_state *s, float x, float y, float vx, float vy, float life, uint16_t c, int size, int add)
{
    apo_part *p = &s->parts[s->part_head];
    s->part_head = (s->part_head + 1) % MAX_PARTS;
    p->x = x; p->y = y; p->vx = vx; p->vy = vy; p->life = p->max = life; p->color = c;
    p->size = (uint8_t)size; p->add = (uint8_t)add;
}

void sim_burst(apo_state *s, float x, float y, uint16_t c, int n, float speed, float life, int size)
{
    for (int i = 0; i < n; i++) {
        float a = apo_frand(s, 0, TAU_F), v = apo_frand(s, 0.3f, 1.f) * speed;
        part(s, x, y, cosf(a) * v, sinf(a) * v, life * apo_frand(s, 0.6f, 1.f), c, size, 1);
    }
}

static void blast_ring(apo_state *s, float x, float y, float r, uint16_t c, float life)
{
    for (int i = 0; i < MAX_BLASTS; i++)
        if (!s->blasts[i].alive) {
            apo_blast *b = &s->blasts[i];
            b->x = x; b->y = y; b->r = r; b->t = 0; b->max = life; b->color = c; b->alive = 1;
            return;
        }
}

/* ---- player ---------------------------------------------------------------- */
/* A smaller hull carries fewer guns: keep both triggers on guns it still has,
 * and never on the same one. */
static void clamp_weapons(apo_player *p)
{
    int n = weapon_slots_for(p->ship_level);
    if (p->weapon[0] >= n) p->weapon[0] = n - 1;
    if (p->weapon[1] >= n) p->weapon[1] = n - 1;
    if (n > 1 && p->weapon[0] == p->weapon[1]) p->weapon[1] = p->weapon[0] > 0 ? p->weapon[0] - 1 : 1;
}

void player_apply_echelon(apo_state *s, int new_e)
{
    apo_player *p = &s->p;
    int had = weapon_slots_for(p->ship_level);
    if (new_e > p->echelon && p->lost_hull_this_echelon) {
        p->rebirth_debt = imax(0, p->rebirth_debt - 3);
        p->lost_hull_this_echelon = 0;
    }
    p->echelon = new_e;
    int lvl = imax(0, imin(MAX_ECHELON, p->echelon - p->rebirth_debt));
    int climbed = lvl > p->ship_level;
    p->ship_level = lvl;
    float nh = ech_hull_max(lvl), ne = ech_energy_max(lvl);
    p->energy += fmaxf(0, ne - p->energy_max);
    p->hull_max = nh;
    p->energy_max = ne;
    if (climbed) p->hull = p->hull_max;
    p->hull = fminf(p->hull, p->hull_max);
    p->energy = fminf(p->energy, p->energy_max);
    int unlocked = weapon_slots_for(lvl);
    if (unlocked > had) {
        /* Newest gun goes straight into the hands: odd-numbered guns to the
         * primary trigger, even-numbered ones to the secondary. */
        int i = unlocked - 1;
        p->weapon[(i + 1) % 2 == 1 ? 0 : 1] = i;
    }
    clamp_weapons(p);
}

static void cycle_weapon(apo_state *s, int slot, int step)
{
    apo_player *p = &s->p;
    int n = weapon_slots_for(p->ship_level);
    if (n <= 1) return;
    int next = p->weapon[slot];
    for (int i = 0; i < n; i++) {
        next = (next + step + n) % n;
        if (next != p->weapon[1 - slot]) break;
    }
    p->weapon[slot] = next;
    sfx(s, SFX_SWITCH, slot ? 0.82f : 1.f);
}

void sim_reset(apo_state *s, int start_e)
{
    apo_player *p = &s->p;
    memset(p, 0, sizeof *p);
    memset(s->enemies, 0, sizeof s->enemies);
    memset(s->pshots, 0, sizeof s->pshots);
    memset(s->eshots, 0, sizeof s->eshots);
    memset(s->ebeams, 0, sizeof s->ebeams);
    memset(s->pickups, 0, sizeof s->pickups);
    memset(s->blasts, 0, sizeof s->blasts);
    memset(s->kill_times, 0, sizeof s->kill_times);
    p->x = 240; p->y = 140; p->angle = -PI_F * 0.5f;
    p->alive = 1;
    p->hull_max = p->hull = ech_hull_max(0);
    p->energy_max = p->energy = ech_energy_max(0);
    p->charge_slot = -1;
    for (int i = 0; i < 4; i++) p->tap_t[i] = -10.f;
    s->elapsed = 0; s->aggression = 0; s->spawn_timer = 1.2f; s->shake = 0; s->flash = 0;
    s->warp_t = 0; s->banner_t = 180;
    if (start_e > 0) {
        p->practice = 1;
        p->kills = ech_threshold(start_e);
        for (int e = 1; e <= start_e; e++) player_apply_echelon(s, e);
        s->aggression = fminf(1.f, p->kills / 700.f);
    }
    s->biome = p->echelon % APO_BIOME_COUNT;
}

/* Verbs, merged from GameStation Go controls or from the attract autopilot. */
typedef struct {
    float turn, thrust, brake;
    int fire[2], fire_just[2], shield, sw_just[2], tap[4];
    float paddle_turn;
} verbs;

static void read_verbs(apo_state *s, const gsg_input *in, verbs *v)
{
    memset(v, 0, sizeof *v);
    uint32_t h = in->held, pr = in->pressed;
    if (h & GSG_BTN_LEFT) v->turn -= 1.f;
    if (h & GSG_BTN_RIGHT) v->turn += 1.f;
    /* Trackball spins the ship like an arcade spinner. */
    v->turn += clampf(in->trackball_dx / 6.f, -1.f, 1.f);
    v->turn = clampf(v->turn, -1.f, 1.f);
    v->thrust = (h & GSG_BTN_UP) ? 1.f : 0.f;
    v->brake = (h & GSG_BTN_DOWN) ? 1.f : 0.f;
    if (in->trackball_dy < -3) v->thrust = 1.f;
    /* Buttons by position, as on the original's pad: the left face button
     * (GSG Y) is the primary trigger, the top one (GSG X) the secondary, and
     * the bottom and right ones (GSG B, A) hold the shield. */
    v->fire[0] = (h & GSG_BTN_Y) != 0;
    v->fire_just[0] = (pr & GSG_BTN_Y) != 0;
    v->fire[1] = (h & GSG_BTN_X) != 0;
    v->fire_just[1] = (pr & GSG_BTN_X) != 0;
    v->shield = (h & (GSG_BTN_A | GSG_BTN_B)) != 0;
    v->sw_just[0] = (pr & GSG_BTN_R1) != 0;
    v->sw_just[1] = (pr & GSG_BTN_L1) != 0;
    v->tap[0] = (pr & GSG_BTN_UP) != 0;
    v->tap[1] = (pr & GSG_BTN_DOWN) != 0;
    v->tap[2] = (pr & GSG_BTN_LEFT) != 0;
    v->tap[3] = (pr & GSG_BTN_RIGHT) != 0;
    /* Paddle: one full sweep of the knob is two turns of the hull. The ship
     * still turns at its own rate, so a flick is spent over a few frames. */
    v->paddle_turn = (float)in->paddle_delta * (TAU_F * 2.f / 65536.f);
    /* Keypad picks a gun outright: 1-9 then 0 are the first ten unlocked
     * guns for the primary trigger; star and pound step the secondary. */
    int n = weapon_slots_for(s->p.ship_level);
    for (int k = 0; k <= 9; k++)
        if (in->keys_pressed & GSG_KEY(k)) {
            int idx = k == 0 ? 9 : k - 1;
            if (idx < n && idx != s->p.weapon[1]) { s->p.weapon[0] = idx; sfx(s, SFX_SWITCH, 1.1f); }
        }
    if (in->keys_pressed & GSG_KEY_STAR) cycle_weapon(s, 1, -1);
    if (in->keys_pressed & GSG_KEY_POUND) cycle_weapon(s, 1, 1);
}

static int nearest_enemy(apo_state *s, float x, float y, float reach)
{
    int best = -1;
    float bd = reach * reach;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        apo_enemy *e = &s->enemies[i];
        if (!e->alive) continue;
        float dx = e->x - x, dy = e->y - y, d = dx * dx + dy * dy;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

/* Attract mode: a pilot that circles, faces the nearest hull and fires. */
static void autopilot(apo_state *s, verbs *v)
{
    memset(v, 0, sizeof *v);
    apo_player *p = &s->p;
    int t = nearest_enemy(s, p->x, p->y, 400.f);
    float want = p->angle;
    float dist = 999.f;
    if (t >= 0) {
        apo_enemy *e = &s->enemies[t];
        want = atan2f(e->y - p->y, e->x - p->x);
        dist = lenf(e->x - p->x, e->y - p->y);
    }
    float d = wrapf(want - p->angle);
    v->turn = clampf(d * 3.f, -1.f, 1.f);
    v->thrust = (dist > 110.f && fabsf(d) < 0.6f) ? 1.f : 0.f;
    v->brake = dist < 45.f ? 1.f : 0.f;
    v->fire[0] = v->fire_just[0] = fabsf(d) < 0.35f && t >= 0 && (int)(s->elapsed * 8) % 2 == 0;
    v->fire[1] = fabsf(d) < 0.5f && t >= 0;
    v->shield = p->hull < p->hull_max * 0.4f;
}

static void begin_jump(apo_state *s, int mode)
{
    apo_player *p = &s->p;
    if (p->echelon < JUMP_MIN_ECHELON) return;
    if (mode == 1 && p->echelon < JUMP_REVERSE_ECHELON) return;
    if (mode >= 2 && p->echelon < JUMP_STRAFE_ECHELON) return;
    float scale = powf(1.2f, (float)imax(0, imin(p->echelon, PEAK) - JUMP_MIN_ECHELON));
    float cost = p->energy_max * 0.10f * scale * (mode == 1 ? 0.5f : mode >= 2 ? 0.25f : 1.f);
    if (p->energy < cost) return;
    float len = 27.f * scale * (mode == 1 ? 0.5f : mode >= 2 ? 0.25f : 1.f);
    float a = p->angle + (mode == 1 ? PI_F : mode == 2 ? -PI_F * 0.5f : mode == 3 ? PI_F * 0.5f : 0);
    float dx = cosf(a), dy = sinf(a);
    p->energy -= cost;
    /* Walk the corridor: everything along it dies, and the trail glows. */
    int steps = (int)(len / 3.f) + 1;
    for (int k = 0; k <= steps; k++) {
        float x = p->x + dx * len * k / steps, y = p->y + dy * len * k / steps;
        part(s, x, y, 0, 0, 0.5f, gsg_rgb(120, 230, 255), 2, 1);
        for (int i = 0; i < MAX_ENEMIES; i++) {
            apo_enemy *e = &s->enemies[i];
            if (e->alive && lenf(e->x - x, e->y - y) < e->radius + 8.f) e->hp = -1.f, e->flash = 1.f;
        }
    }
    p->x += dx * len; p->y += dy * len;
    sfx(s, SFX_JUMP, 1.f);
    s->shake = fmaxf(s->shake, 2.f);
}

static void step_player(apo_state *s, const verbs *v)
{
    apo_player *p = &s->p;
    if (!p->alive) return;
    float dt = APO_DT;
    p->time_alive += dt;
    p->hit_flash = fmaxf(0, p->hit_flash - dt * 4.f);
    p->invuln = fmaxf(0, p->invuln - dt);
    p->shield_broken = fmaxf(0, p->shield_broken - dt);
    for (int i = 0; i < 4; i++) p->shield_marks[i][1] = fmaxf(0, p->shield_marks[i][1] - dt);
    int e = p->ship_level;
    float ts = ech_turn_speed(e);
    p->angle += v->turn * ts * dt;
    p->paddle_debt += v->paddle_turn;
    float step = clampf(p->paddle_debt, -ts * 1.6f * dt, ts * 1.6f * dt);
    p->angle += step;
    p->paddle_debt -= step;
    p->angle = wrapf(p->angle);
    float fx = cosf(p->angle), fy = sinf(p->angle);
    p->thrusting = v->thrust > 0.05f;
    float acc = ech_accel(e);
    p->vx += fx * acc * v->thrust * dt - fx * acc * 0.72f * v->brake * dt;
    p->vy += fy * acc * v->thrust * dt - fy * acc * 0.72f * v->brake * dt;
    float damp = expf(-0.95f * dt);
    p->vx *= damp; p->vy *= damp;
    float sp = lenf(p->vx, p->vy), mv = ech_max_speed(e);
    if (sp > mv) { p->vx *= mv / sp; p->vy *= mv / sp; }
    p->x += p->vx * dt; p->y += p->vy * dt;
    if (p->x < -WRAP_MARGIN) p->x = W + WRAP_MARGIN; else if (p->x > W + WRAP_MARGIN) p->x = -WRAP_MARGIN;
    if (p->y < -WRAP_MARGIN) p->y = H + WRAP_MARGIN; else if (p->y > H + WRAP_MARGIN) p->y = -WRAP_MARGIN;
    if (p->thrusting && ((int)(p->time_alive * 60) & 1)) {
        float ss = player_scale(p);
        part(s, p->x - fx * 9 * ss, p->y - fy * 9 * ss, -fx * 40 + apo_frand(s, -10, 10), -fy * 40 + apo_frand(s, -10, 10),
             0.25f, gsg_rgb(90, 200, 255), 1, 1);
    }
    p->cd[0] = fmaxf(0, p->cd[0] - dt);
    p->cd[1] = fmaxf(0, p->cd[1] - dt);
    int charged = p->overshield > 0;
    int want = charged || (v->shield && p->shield_broken <= 0);
    if (want && (charged || p->energy > 3.f)) {
        if (!p->shield_active) sfx(s, SFX_SHIELD, 1.f);
        p->shield_active = 1;
    } else p->shield_active = 0;
    float regen = ech_energy_regen(e) * ((p->shield_active && !charged) ? 0.30f : 1.f);
    p->energy = fminf(p->energy_max, p->energy + regen * dt);
    /* Double taps jump: thrust forward, brake reverse, turns strafe. */
    for (int k = 0; k < 4; k++)
        if (v->tap[k]) {
            if (p->time_alive - p->tap_t[k] <= JUMP_TAP_WINDOW) { p->tap_t[k] = -10.f; begin_jump(s, k); }
            else p->tap_t[k] = p->time_alive;
        }
    if (v->sw_just[0]) cycle_weapon(s, 0, 1);
    if (v->sw_just[1]) cycle_weapon(s, 1, 1);
}

/* ---- player fire ------------------------------------------------------------ */
static apo_shot *new_pshot(apo_state *s)
{
    for (int i = 0; i < MAX_PBULLETS; i++)
        if (!s->pshots[i].alive) { memset(&s->pshots[i], 0, sizeof(apo_shot)); s->pshots[i].alive = 1; s->pshots[i].last_hit = -1; return &s->pshots[i]; }
    return NULL;
}

static void fire_weapon(apo_state *s, const apo_weapon *w, int slot, float charge)
{
    apo_player *p = &s->p;
    float boost = 1.f + 2.2f * charge;
    int count = w->count;
    if (w->swarm) count = imax(count, imin(p->echelon, 100));
    if (charge > 0) count = (int)lroundf(count * (1.f + charge));
    float fan = w->spread;
    if (w->swarm && count > w->count) fan = fmaxf(fan, fminf(1.3f, 0.05f * count));
    float fx = cosf(p->angle), fy = sinf(p->angle), sc = player_scale(p) / 0.8f;
    int centred = w->kind == WK_SAW;
    for (int i = 0; i < count; i++) {
        float a;
        if (count <= 1) a = 0;
        else if (fan >= TAU_F - 0.05f) a = TAU_F * i / count;
        else if (w->offset != 0) a = w->offset * (i % 2 == 0 ? 1.f : -1.f);
        else a = ((float)i / (count - 1) - 0.5f) * fan;
        apo_shot *b = new_pshot(s);
        if (!b) break;
        float dx = cosf(p->angle + a), dy = sinf(p->angle + a);
        float xoff = a * 7.f * sc;
        b->x = centred ? p->x : p->x + fx * 8 * sc - fy * xoff;
        b->y = centred ? p->y : p->y + fy * 8 * sc + fx * xoff;
        b->vx = dx * w->speed + (centred ? 0 : p->vx * 0.35f);
        b->vy = dy * w->speed + (centred ? 0 : p->vy * 0.35f);
        b->dmg = w->dmg * boost;
        b->kind = (int16_t)w->kind;
        b->color = c8(w->color);
        b->life = b->max_life = w->life;
        b->radius = w->radius;
        b->pierce = (int16_t)(w->pierce + (int)(4.f * charge));
        b->homing = w->homing;
        b->fuse = w->fuse;
        b->blast = w->blast;
        b->blast_dmg = w->blast_dmg * boost;
        b->grow = w->grow;
        b->push = w->push;
        b->yank = w->yank;
        b->freeze = w->freeze;
        b->slow = w->slow;
        b->dot_dps = w->dot_dps * boost;
        b->dot_time = w->dot_time;
        b->stun = w->stun;
        b->bounce = (int16_t)w->bounce;
        b->through = (int16_t)w->through;
        if (w->kind == WK_BARREL) { b->blast = w->blast; b->blast_dmg = w->blast_dmg; }
        if (w->kind == WK_STICKY || w->kind == WK_NAPALM || w->kind == WK_GRENADE || w->kind == WK_ACID)
            if (b->blast <= 0) b->blast = 18.f, b->blast_dmg = w->dmg * 0.5f;
        if (w->kind == WK_SMART || w->kind == WK_SQUID) b->homing = fmaxf(b->homing, 3.f);
    }
    int heavy = w->cost >= 14.f || charge > 0;
    switch (w->kind) {
    case WK_ORB: case WK_RAIL: case WK_BOMB: case WK_NAPALM: case WK_BARREL: case WK_TORPEDO:
        sfx(s, SFX_SHOT_HEAVY, slot ? 0.9f : 1.f); break;
    case WK_WAVE: sfx(s, SFX_WAVE, 1.f); break;
    case WK_LASER: case WK_MISSILE: case WK_CRYO: case WK_SHARD:
        sfx(s, SFX_SHOT_ALT, slot ? 0.9f : 1.15f); break;
    default: sfx(s, SFX_SHOT, (slot ? 0.9f : 1.f) * (w->kind == WK_FLAME ? 0.6f : 1.f)); break;
    }
    if (heavy || w->kind == WK_RAIL) s->shake = fmaxf(s->shake, 0.8f);
}

static void hit_enemy(apo_state *s, int i, float dmg, uint16_t c, int fx);

/* Held beams (ion beam, point defence) and the annihilator's wedge burn
 * everything under them each frame they are held. */
static void fire_beam(apo_state *s, const apo_weapon *w, int auto_aim)
{
    apo_player *p = &s->p;
    float dt = APO_DT;
    float cost = w->beam_cost * dt;
    if (p->energy < cost) return;
    float a = p->angle;
    if (auto_aim) {
        int t = nearest_enemy(s, p->x, p->y, w->beam_range);
        if (t < 0) return;
        a = atan2f(s->enemies[t].y - p->y, s->enemies[t].x - p->x);
    }
    p->energy -= cost;
    float dx = cosf(a), dy = sinf(a), sc = player_scale(p) / 0.8f;
    float x0 = p->x + dx * 8 * sc, y0 = p->y + dy * 8 * sc;
    float len = w->beam_range;
    p->beaming = 1;
    p->beam_x0 = x0; p->beam_y0 = y0; p->beam_x1 = x0 + dx * len; p->beam_y1 = y0 + dy * len;
    p->beam_w = w->beam_width;
    p->beam_color = c8(w->color);
    for (int i = 0; i < MAX_ENEMIES; i++) {
        apo_enemy *e = &s->enemies[i];
        if (!e->alive) continue;
        float rx = e->x - x0, ry = e->y - y0, t = rx * dx + ry * dy;
        if (t < 0 || t > len) continue;
        float perp = fabsf(rx * dy - ry * dx);
        if (perp <= e->radius + w->beam_width) {
            hit_enemy(s, i, w->beam_dps * dt, p->beam_color, 0);
            if ((apo_rand(s) & 7) == 0) part(s, e->x, e->y, apo_frand(s, -30, 30), apo_frand(s, -30, 30), 0.2f, p->beam_color, 1, 1);
        }
    }
}

static void fire_cone(apo_state *s, const apo_weapon *w, int held)
{
    apo_player *p = &s->p;
    float dt = APO_DT;
    if (!held) { p->cone_len = 0; return; }
    float cost = w->cone_cost * dt;
    if (p->energy < cost) { p->cone_len = 0; return; }
    p->energy -= cost;
    p->cone_len = fminf(260.f, p->cone_len + w->cone_growth * dt);
    p->cone_half = w->cone_half;
    p->coning = 1;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        apo_enemy *e = &s->enemies[i];
        if (!e->alive) continue;
        float rx = e->x - p->x, ry = e->y - p->y, d = lenf(rx, ry);
        if (d > p->cone_len + e->radius) continue;
        float da = fabsf(wrapf(atan2f(ry, rx) - p->angle));
        if (da <= w->cone_half + e->radius / fmaxf(d, 1.f)) hit_enemy(s, i, w->cone_dps * dt, c8(w->color), 0);
    }
}

static void fire_slot(apo_state *s, int slot, const verbs *v)
{
    apo_player *p = &s->p;
    if (slot == 1 && weapon_slots_for(p->ship_level) <= 1) return;
    const apo_weapon *w = &APO_WEAPONS[p->weapon[slot]];
    int held = v->fire[slot];
    if (w->kind == WK_BEAM) { if (held) fire_beam(s, w, 0); return; }
    if (w->kind == WK_PD) { if (held && p->energy > p->energy_max * 0.2f) fire_beam(s, w, 1); return; }
    if (w->kind == WK_CONE) { fire_cone(s, w, held); return; }
    if (w->charge) {
        if (held && p->cd[slot] <= 0 && (p->charge_slot == -1 || p->charge_slot == slot)) {
            if (p->charge_slot != slot) { p->charge_slot = slot; p->charge = 0; sfx(s, SFX_CHARGE, 1.f); }
            p->charge = fminf(1.f, p->charge + APO_DT / CHARGE_TIME);
            return;
        }
        if (p->charge_slot != slot) return;
        float c = p->charge;
        p->charge = 0; p->charge_slot = -1;
        if (c < CHARGE_MIN) return;
        float cost = w->cost * (0.7f + 0.9f * c);
        if (p->energy < cost) return;
        p->energy -= cost;
        p->cd[slot] = w->cd;
        fire_weapon(s, w, slot, c);
        return;
    }
    if (held && p->cd[slot] <= 0 && (!w->semi || v->fire_just[slot]) && p->energy >= w->cost) {
        p->energy -= w->cost;
        p->cd[slot] = w->cd;
        fire_weapon(s, w, slot, 0);
    }
}

/* ---- enemies ---------------------------------------------------------------- */
static void configure_enemy(apo_state *s, apo_enemy *e, int kind, float x, float y, int echelon)
{
    memset(e, 0, sizeof *e);
    e->alive = 1;
    e->kind = (int16_t)kind;
    e->x = x; e->y = y;
    e->rot = apo_frand(s, 0, TAU_F);
    e->facing = e->rot;
    e->hull_tier = (int16_t)imin(echelon / 5, 3);
    e->phase = apo_frand(s, 0, TAU_F);
    e->sides = (int16_t)irand(s, 3, 7);
    e->hue = fmodf(0.52f + apo_frand(s, 0, 1) * 0.34f + echelon * 0.021f, 1.f);
    e->spin = apo_frand(s, -2.2f, 2.2f);
    e->orbit_dir = (apo_rand(s) & 1) ? 1.f : -1.f;
    float peak = (float)imin(echelon, PEAK), late = (float)ech_late(echelon);
    float scale = 1.f + 0.035f * peak + 0.006f * late;
    static const struct { float hp, r, sp; int score; float fr; } T[EK_COUNT] = {
        [EK_DRIFTER] = {8, 6, 34, 10, 3.4f},   [EK_SHOOTER] = {12, 7, 40, 20, 1.9f},
        [EK_CHASER] = {10, 6.5f, 58, 20, 3.f}, [EK_WEAVER] = {12, 7, 52, 25, 2.6f},
        [EK_SPLITTER] = {16, 8, 36, 30, 3.2f}, [EK_TANK] = {40, 10, 26, 60, 1.5f},
        [EK_ORBITER] = {14, 6.5f, 70, 25, 2.4f}, [EK_LANCER] = {16, 6.5f, 64, 35, 2.6f},
        [EK_BROOD] = {30, 11, 22, 80, 2.4f},   [EK_LINKER] = {22, 8.5f, 30, 45, 2.8f},
        [EK_MINER] = {34, 9.5f, 24, 70, 2.6f}, [EK_DRONE] = {6, 4.5f, 30, 5, 3.4f},
        [EK_SCOUT] = {9, 6, 60, 20, 3.f},      [EK_CORSAIR] = {12, 7, 47, 25, 2.3f},
        [EK_MANTA] = {14, 7, 48, 30, 2.7f},    [EK_PRONG] = {17, 7, 56, 35, 2.7f},
        [EK_SKIFF] = {16, 7.5f, 42, 35, 2.5f}, [EK_FRIGATE] = {32, 9.5f, 27, 65, 2.1f},
        [EK_RAMMER] = {18, 7, 66, 40, 3.f},    [EK_DISC] = {18, 7.5f, 50, 40, 2.8f},
    };
    e->hp = T[kind].hp; e->radius = T[kind].r; e->speed = T[kind].sp;
    e->score = (int16_t)T[kind].score; e->fire_rate = T[kind].fr;
    if (kind == EK_TANK || kind == EK_BROOD || kind == EK_MINER) e->sides = 6;
    if (kind == EK_LINKER) e->sides = 4;
    if (kind == EK_LANCER) e->spin *= 1.6f;
    e->big = e->radius >= 9.5f;
    e->max_hp = e->hp = e->hp * (1.f + 0.14f * peak + 0.03f * late);
    e->radius *= scale;
    e->speed *= scale;
    e->bullet_speed = 105.f + 6.f * peak + 1.f * late;
    float opening = clampf(0.55f + 0.057f * fminf((float)echelon, 8.f), 0.55f, 1.f);
    e->bullet_dmg = (6.f + 1.3f * peak * clampf(peak / 6.f, 0.62f, 1.f)) * opening + 1.7f * late;
    e->fire_rate *= 1.f - 0.005f * (float)imax(echelon - 50, 0);
    e->fire_cd = apo_frand(s, 0.4f, e->fire_rate);
    e->wobble = apo_frand(s, 0.6f, 1.8f);
    e->weapon = (int16_t)enemy_weapon_for(echelon, kind);
    e->cadence = enemy_cadence_for(e->weapon);
    if (kind == EK_SPLITTER) e->split_into = echelon >= 16 ? 3 : 2;
    if (kind == EK_BROOD) {
        e->brood_count = (int16_t)(2 + echelon / 8);
        e->brood_every = fmaxf(2.2f, 4.4f - echelon * 0.08f);
        e->brood_cd = apo_frand(s, 1.4f, 2.6f);
    }
    e->hull_len = apo_frand(s, 0.78f, 1.22f);
    e->hull_wid = apo_frand(s, 0.78f, 1.22f);
    e->wing_style = (int16_t)irand(s, 0, 5);
    e->wing_span = apo_frand(s, 0.72f, 1.22f);
    e->paint_style = (int16_t)irand(s, 0, 4);
    e->engine_style = (int16_t)irand(s, 0, 2);
    e->sat = apo_frand(s, 0.42f, 0.78f);
    e->bri = apo_frand(s, 0.72f, 0.98f);
    e->accent_hue = fmodf(e->hue + apo_frand(s, 0.10f, 0.40f), 1.f);
}

static int free_enemy(apo_state *s)
{
    for (int i = 0; i < MAX_ENEMIES; i++)
        if (!s->enemies[i].alive) return i;
    return -1;
}
static int enemy_count(apo_state *s)
{
    int n = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) n += s->enemies[i].alive;
    return n;
}

static void spawn_enemy(apo_state *s)
{
    int slot = free_enemy(s);
    if (slot < 0) return;
    int pool[48];
    int n = kind_pool(s->p.echelon, pool);
    int kind = pool[apo_rand(s) % (uint32_t)n];
    float x, y;
    switch (apo_rand(s) % 4) {
    case 0: x = apo_frand(s, 0, W); y = -12; break;
    case 1: x = W + 12; y = apo_frand(s, 0, H); break;
    case 2: x = apo_frand(s, 0, W); y = H + 12; break;
    default: x = -12; y = apo_frand(s, 0, H); break;
    }
    if (lenf(x - s->p.x, y - s->p.y) < 60.f) { x = W - x; y = H - y; }
    apo_enemy *e = &s->enemies[slot];
    configure_enemy(s, e, kind, x, y, s->p.echelon);
    e->speed *= 1.f + s->aggression * 0.22f;
    e->hp *= 1.f + s->aggression * 0.35f;
    e->max_hp = e->hp;
}

static void director(apo_state *s)
{
    s->spawn_timer -= APO_DT;
    int cap = enemy_cap_at(s->p.echelon), alive = enemy_count(s);
    if (s->spawn_timer <= 0 && alive < cap) {
        int e = imin(s->p.echelon, PEAK);
        s->spawn_timer = fmaxf(0.34f, 1.45f - 0.05f * e - 0.40f * s->aggression);
        int group = spawn_wave(e);
        if (apo_frand(s, 0, 1) < 0.30f + s->aggression * 0.3f) group++;
        for (int i = 0; i < group && enemy_count(s) < cap; i++) spawn_enemy(s);
    } else if (alive >= cap) s->spawn_timer = fmaxf(s->spawn_timer, 0.22f);
}

static void enemy_shot(apo_state *s, apo_enemy *src, float x, float y, float vx, float vy, float dmg,
                       int kind, uint16_t c, float life, float r, float homing)
{
    (void)src;
    for (int i = 0; i < MAX_EBULLETS; i++)
        if (!s->eshots[i].alive) {
            apo_shot *b = &s->eshots[i];
            memset(b, 0, sizeof *b);
            b->alive = 1; b->x = x; b->y = y; b->vx = vx; b->vy = vy; b->dmg = dmg; b->kind = (int16_t)kind;
            b->color = c; b->life = b->max_life = life; b->radius = r; b->homing = homing; b->last_hit = -1;
            return;
        }
}

static void rot2(float *x, float *y, float a)
{
    float c = cosf(a), sn = sinf(a), nx = *x * c - *y * sn, ny = *x * sn + *y * c;
    *x = nx; *y = ny;
}

static void enemy_fire(apo_state *s, apo_enemy *e)
{
    apo_player *p = &s->p;
    float dx = p->x - e->x, dy = p->y - e->y, d = fmaxf(1.f, lenf(dx, dy));
    dx /= d; dy /= d;
    float spd = e->bullet_speed, dmg = e->bullet_dmg;
    uint16_t rose = gsg_rgb(255, 107, 128), warm = gsg_rgb(255, 128, 102), lilac = gsg_rgb(242, 184, 255);
    uint16_t orange = gsg_rgb(255, 158, 77);
    float vx, vy;
#define SHOT(ang, mul, dm, kind, col, life, rad, hom) do { vx = dx; vy = dy; rot2(&vx, &vy, (ang)); \
        enemy_shot(s, e, e->x, e->y, vx * spd * (mul), vy * spd * (mul), (dm), (kind), (col), (life), (rad), (hom)); } while (0)
    switch (e->weapon) {
    case EW_FAN3: for (int k = 0; k < 3; k++) SHOT((k - 1) * 0.19f, 1, dmg, WK_BOLT, rose, 3.4f, 2, 0); break;
    case EW_FAN5: for (int k = 0; k < 5; k++) SHOT((k - 2) * 0.16f, 1, dmg, WK_BOLT, rose, 3.4f, 2, 0); break;
    case EW_TWIN:
        enemy_shot(s, e, e->x - dy * 4, e->y + dx * 4, dx * spd, dy * spd, dmg, WK_BOLT, rose, 3.4f, 2, 0);
        enemy_shot(s, e, e->x + dy * 4, e->y - dx * 4, dx * spd, dy * spd, dmg, WK_BOLT, rose, 3.4f, 2, 0);
        break;
    case EW_SPIRAL: {
        float sw = sinf(e->age * 2.4f + e->phase) * 0.9f;
        for (int k = 0; k < 2; k++) SHOT(sw + k * PI_F, 1, dmg, WK_BOLT, gsg_rgb(209, 148, 255), 3.6f, 2, 0);
        break;
    }
    case EW_HOMING: SHOT(0, 0.8f, dmg * 0.9f, WK_MISSILE, orange, 4.8f, 2.2f, 1.6f); break;
    case EW_STORM: for (int k = 0; k < 3; k++) SHOT((k - 1) * 0.3f, 0.85f, dmg * 0.85f, WK_MISSILE, orange, 4.8f, 2.2f, 1.5f); break;
    case EW_RING5: case EW_RING8: {
        int n = e->weapon == EW_RING5 ? 5 : 8;
        for (int k = 0; k < n; k++) {
            float a = TAU_F * k / n + e->phase;
            enemy_shot(s, e, e->x, e->y, cosf(a) * spd * 0.8f, sinf(a) * spd * 0.8f, dmg * 0.9f, WK_BOLT, lilac, 3.8f, 2, 0);
        }
        break;
    }
    case EW_LANCE: SHOT(0, 1.9f, dmg * 1.35f, WK_LASER, gsg_rgb(255, 217, 128), 2.6f, 1.6f, 0); break;
    case EW_ORB3: case EW_ORB5: {
        int n = e->weapon == EW_ORB3 ? 3 : 5;
        for (int k = 0; k < n; k++) SHOT(((float)k - (n - 1) * 0.5f) * 0.22f, 0.72f, dmg, WK_ORB, warm, 3.4f, 2.6f, 0);
        break;
    }
    case EW_SEEK: for (int k = 0; k < 2; k++) SHOT(((float)k - 0.5f) * 0.55f, 0.72f, dmg * 0.85f, WK_MISSILE, gsg_rgb(255, 140, 64), 5.2f, 2.2f, 4.6f); break;
    case EW_BEAM:
        for (int i = 0; i < MAX_EBEAMS; i++)
            if (!s->ebeams[i].alive) {
                apo_ebeam *b = &s->ebeams[i];
                b->alive = 1; b->x = e->x; b->y = e->y; b->dx = dx; b->dy = dy; b->t = 0; b->dmg = dmg * 1.5f; b->len = 250; b->fired = 0;
                break;
            }
        break;
    default: SHOT(0, 1, dmg, WK_BOLT, rose, 3.4f, 2, 0); break;
    }
#undef SHOT
}

static void launch_brood(apo_state *s, apo_enemy *e)
{
    int ei = (int)(e - s->enemies);
    float px = e->x, py = e->y, hue = e->hue;
    int cap = enemy_cap_at(s->p.echelon) + 6;
    for (int k = 0; k < e->brood_count && enemy_count(s) < cap; k++) {
        int slot = free_enemy(s);
        if (slot < 0) break;
        apo_enemy *d = &s->enemies[slot];
        configure_enemy(s, d, EK_DRONE, px, py, s->p.echelon);
        float a = apo_frand(s, 0, TAU_F);
        d->vx = cosf(a) * 60; d->vy = sinf(a) * 60;
        d->hue = hue;
    }
    (void)ei;
}

static void step_enemy(apo_state *s, apo_enemy *e)
{
    float dt = APO_DT;
    apo_player *p = &s->p;
    e->age += dt;
    e->rot += e->spin * dt;
    e->flash = fmaxf(0, e->flash - dt * 5.f);
    e->slow_t = fmaxf(0, e->slow_t - dt);
    e->heat = fmaxf(0, e->heat - 0.55f * dt);
    if (e->dot_t > 0) { e->dot_t -= dt; e->hp -= e->dot_dps * dt; }
    if (e->stun > 0) { e->stun -= dt; float k = expf(-1.4f * dt); e->vx *= k; e->vy *= k; goto move; }
    if (e->frozen > 0) { e->frozen -= dt; e->vx = e->vy = 0; return; }
    if (e->push_t > 0) { e->push_t -= dt; float k = expf(-1.6f * dt); e->vx *= k; e->vy *= k; goto move; }
    {
        float tx = p->x - e->x, ty = p->y - e->y, dist = fmaxf(1.f, lenf(tx, ty));
        float dx = tx / dist, dy = ty / dist, ox = -dy, oy = dx; /* orthogonal */
        float wx = 0, wy = 0, rate = 0.6f, sp = e->speed;
        float a;
        switch (e->kind) {
        case EK_DRIFTER: case EK_DRONE:
            a = sinf(e->age * e->wobble + e->phase) * 0.5f; wx = dx; wy = dy; rot2(&wx, &wy, a);
            wx *= sp * 0.85f; wy *= sp * 0.85f; rate = 0.6f; break;
        case EK_SHOOTER: {
            float want = dist > 140 ? sp : dist < 90 ? -sp * 0.7f : 0, side = sinf(e->age * 0.8f + e->phase) * sp * 0.4f;
            wx = dx * want + ox * side; wy = dy * want + oy * side; rate = 1.4f; break;
        }
        case EK_CHASER: wx = dx * sp * 1.25f; wy = dy * sp * 1.25f; rate = 1.6f; break;
        case EK_WEAVER: a = sinf(e->age * e->wobble * 2.f) * 0.9f; wx = dx; wy = dy; rot2(&wx, &wy, a); wx *= sp; wy *= sp; rate = 1.2f; break;
        case EK_SPLITTER: wx = dx * sp * 0.8f; wy = dy * sp * 0.8f; rate = 0.8f; break;
        case EK_TANK: wx = dx * sp * 0.7f; wy = dy * sp * 0.7f; rate = 0.5f; break;
        case EK_ORBITER: wx = ox * e->orbit_dir * sp + dx * (dist - 95) * 0.9f; wy = oy * e->orbit_dir * sp + dy * (dist - 95) * 0.9f; rate = 1.1f; break;
        case EK_SCOUT: a = sinf(e->age * 3.f + e->phase) * 0.65f; wx = dx; wy = dy; rot2(&wx, &wy, a); wx *= sp; wy *= sp; rate = 1.5f; break;
        case EK_CORSAIR: {
            float k = dist > 100 ? 0.7f : -0.25f;
            wx = dx * sp * k + ox * e->orbit_dir * sp * 0.75f; wy = dy * sp * k + oy * e->orbit_dir * sp * 0.75f; rate = 1.1f; break;
        }
        case EK_MANTA: a = sinf(e->age * 1.2f + e->phase) * 0.65f; wx = dx; wy = dy; rot2(&wx, &wy, a); wx *= sp; wy *= sp; rate = 0.8f; break;
        case EK_PRONG: { float k = dist > 85 ? 1.1f : 0.45f; wx = dx * sp * k; wy = dy * sp * k; rate = 1.f; break; }
        case EK_SKIFF: {
            float k = dist > 120 ? 0.65f : -0.3f;
            wx = dx * sp * k + ox * e->orbit_dir * sp * 0.6f; wy = dy * sp * k + oy * e->orbit_dir * sp * 0.6f; rate = 1.f; break;
        }
        case EK_FRIGATE: {
            float side = sinf(e->age * 0.6f + e->phase) * sp * 0.25f;
            wx = dx * sp * 0.7f + ox * side; wy = dy * sp * 0.7f + oy * side; rate = 0.5f; break;
        }
        case EK_RAMMER: { float k = dist < 130 ? 1.35f : 0.8f; wx = dx * sp * k; wy = dy * sp * k; rate = 1.4f; break; }
        case EK_DISC: wx = ox * e->orbit_dir * sp + dx * (dist - 110) * 0.65f; wy = oy * e->orbit_dir * sp + dy * (dist - 110) * 0.65f; rate = 0.9f; break;
        case EK_MINER: case EK_LINKER: {
            float want = dist > 150 ? sp : dist < 95 ? -sp * 0.6f : 0;
            wx = dx * want + ox * e->orbit_dir * sp * 0.8f; wy = dy * want + oy * e->orbit_dir * sp * 0.8f; rate = 0.9f; break;
        }
        default: wx = dx * sp; wy = dy * sp; break;
        }
        if (!p->alive) { wx = 0; wy = -12; rate = 0.4f; }
        float k = fminf(1.f, dt * rate);
        e->vx += (wx - e->vx) * k;
        e->vy += (wy - e->vy) * k;
        if (e->slow_t > 0) {
            float v = lenf(e->vx, e->vy), lim = e->speed * 0.45f;
            if (v > lim) { e->vx *= lim / v; e->vy *= lim / v; }
        }
    }
move:
    e->x += e->vx * dt;
    e->y += e->vy * dt;
    if (e->vx * e->vx + e->vy * e->vy > 64.f) e->facing = lerp_angle(e->facing, atan2f(e->vy, e->vx), fminf(1.f, dt * 5.f));
    else if (p->alive) e->facing = lerp_angle(e->facing, atan2f(p->y - e->y, p->x - e->x), fminf(1.f, dt * 2.f));
    if (e->x < -18) e->x = 498; else if (e->x > 498) e->x = -18;
    if (e->y < -18) e->y = 288; else if (e->y > 288) e->y = -18;
}

/* ---- drops ------------------------------------------------------------------ */
static void spawn_pickup(apo_state *s, int kind, float x, float y, float speed_lo, float speed_hi)
{
    for (int i = 0; i < MAX_PICKUPS; i++)
        if (!s->pickups[i].alive) {
            apo_pickup *k = &s->pickups[i];
            float a = apo_frand(s, 0, TAU_F), v = apo_frand(s, speed_lo, speed_hi);
            memset(k, 0, sizeof *k);
            k->alive = 1; k->kind = (int16_t)kind; k->x = x; k->y = y; k->vx = cosf(a) * v; k->vy = sinf(a) * v;
            k->spin = apo_frand(s, 0, TAU_F);
            return;
        }
}

static int hull_hurt(apo_state *s) { return s->p.hull < s->p.hull_max * 0.5f; }

static void maybe_drop(apo_state *s, apo_enemy *e)
{
    int kind = PK_NANITE;
    if (!e->hits_on_player || apo_frand(s, 0, 1) >= NANITE_HIT_CHANCE) {
        if (apo_frand(s, 0, 1) > (hull_hurt(s) ? DROP_CHANCE_HURT : DROP_CHANCE)) goto extras;
        float roll = apo_frand(s, 0, 1), nan = hull_hurt(s) ? NANITE_SHARE_HURT : NANITE_SHARE;
        kind = roll < nan ? PK_NANITE : roll < nan + SHIELD_SHARE ? PK_SHIELD : PK_ENERGY;
    }
    spawn_pickup(s, kind, e->x, e->y, 16, 44);
extras:
    for (int k = 0; k < imin(imax(0, e->hits_on_player - 1), 4); k++) spawn_pickup(s, PK_NANITE, e->x, e->y, 16, 44);
    if (e->big) {
        if (apo_frand(s, 0, 1) < GOLD_CHANCE) spawn_pickup(s, PK_GOLD, e->x, e->y, 12, 36);
        if (apo_frand(s, 0, 1) < WARD_CHANCE) spawn_pickup(s, PK_WARD, e->x, e->y, 10, 24);
    }
    /* From echelon 4, a ship running on empty is propped up with energy. */
    apo_player *p = &s->p;
    float ratio = clampf(p->energy / fmaxf(p->energy_max, 1), 0, 1);
    if (p->echelon >= 4 && ratio < 0.25f) {
        float chance = 0.5f + 0.5f * (1.f - ratio / 0.25f);
        if (apo_frand(s, 0, 1) < chance) {
            int most = imax(1, (int)lroundf(1.f + 4.f * (1.f - ratio / 0.25f)));
            int n = irand(s, 1, most);
            for (int k = 0; k < n; k++) spawn_pickup(s, PK_ENERGY, e->x, e->y, 16, 40);
        }
    }
    /* A nearly dead pilot still killing fast can shake loose a super nanite. */
    int recent = 0;
    for (int k = 0; k < 16; k++) recent += s->kill_times[k] > 0 && s->elapsed - s->kill_times[k] <= 5.f;
    if (p->hull < p->hull_max * 0.15f && recent > 5 && apo_frand(s, 0, 1) < 0.25f) {
        spawn_pickup(s, PK_SUPER, e->x, e->y, 12, 30);
        sfx(s, SFX_SHIELD, 1.25f);
    }
}

static void collect(apo_state *s, apo_pickup *k)
{
    apo_player *p = &s->p;
    static const int score_of[] = {5, 8, 8, 25, 20, 0};
    switch (k->kind) {
    case PK_NANITE: p->hull = fminf(p->hull_max, p->hull + 16.f); sfx(s, SFX_PICKUP, 0.86f); break;
    case PK_SHIELD: p->overshield = fminf(OVERSHIELD_MAX, p->overshield + 22.f); p->shield_broken = 0; sfx(s, SFX_PICKUP, 1.24f); break;
    case PK_SUPER: p->hull = p->hull_max; sfx(s, SFX_SHIELD, 1.05f); break;
    case PK_WARD: p->overshield = OVERSHIELD_MAX; p->shield_broken = 0; sfx(s, SFX_SHIELD, 0.92f); break;
    case PK_GOLD:
        p->coins++;
        p->score += (int)(25.f * ech_score_mult(p->echelon));
        sfx(s, SFX_COIN, 1.f);
        break;
    default: p->energy = fminf(p->energy_max, p->energy + p->energy_max * 0.25f); sfx(s, SFX_PICKUP, 1.f); break;
    }
    p->score += score_of[k->kind];
    static const rgb8 cols[] = {{120, 230, 255}, {255, 70, 70}, {170, 130, 255}, {255, 90, 90}, {190, 120, 255}, {255, 220, 100}};
    sim_burst(s, k->x, k->y, c8(cols[k->kind]), 6, 60, 0.3f, 1);
}

static void step_pickups(apo_state *s)
{
    apo_player *p = &s->p;
    float dt = APO_DT;
    for (int i = 0; i < MAX_PICKUPS; i++) {
        apo_pickup *k = &s->pickups[i];
        if (!k->alive) continue;
        k->age += dt;
        k->spin += dt * 2.f;
        float dx = p->x - k->x, dy = p->y - k->y, d = lenf(dx, dy);
        if (p->alive && (d < PULL_RADIUS || k->vacuum)) {
            float pull = k->vacuum ? 320.f : 180.f + 260.f * (1.f - d / PULL_RADIUS);
            k->vx += dx / fmaxf(d, 1) * pull * dt * 4.f;
            k->vy += dy / fmaxf(d, 1) * pull * dt * 4.f;
            float v = lenf(k->vx, k->vy), lim = pull + lenf(p->vx, p->vy);
            if (v > lim) { k->vx *= lim / v; k->vy *= lim / v; }
        } else {
            float damp = expf(-1.8f * dt);
            k->vx *= damp; k->vy *= damp;
        }
        k->x += k->vx * dt; k->y += k->vy * dt;
        if (p->alive && d < 6.f + 4.f * player_scale(p)) { collect(s, k); k->alive = 0; continue; }
        if (!k->vacuum && k->age > 14.f) k->alive = 0;
    }
}

/* ---- kills and the climb ------------------------------------------------------ */
static void begin_warp(apo_state *s)
{
    s->warp_t = WARP_FRAMES;
    for (int i = 0; i < MAX_EBULLETS; i++) s->eshots[i].alive = 0;
    for (int i = 0; i < MAX_EBEAMS; i++) s->ebeams[i].alive = 0;
}

static void kill_enemy(apo_state *s, int i)
{
    apo_enemy *e = &s->enemies[i];
    apo_player *p = &s->p;
    if (!e->alive) return;
    e->alive = 0;
    p->kills++;
    s->kills_popped = 12;
    p->score += (int)((float)e->score * ech_score_mult(p->echelon));
    s->aggression = fminf(1.f, p->kills / 700.f);
    s->kill_times[s->kill_head] = s->elapsed;
    s->kill_head = (s->kill_head + 1) % 16;
    uint16_t c = hsv565(e->hue, 0.5f, 1.f);
    sim_burst(s, e->x, e->y, c, e->big ? 24 : 8, e->big ? 120.f : 70.f, e->big ? 0.6f : 0.35f, e->big ? 2 : 1);
    if (e->big) blast_ring(s, e->x, e->y, e->radius * 2.4f, hsv565(e->hue, 0.55f, 1.f), 0.6f);
    sfx(s, e->big ? SFX_EXPLODE_BIG : SFX_EXPLODE, apo_frand(s, 0.85f, 1.1f));
    s->shake = fmaxf(s->shake, e->big ? 1.8f : 0.35f);
    maybe_drop(s, e);
    if (e->split_into > 0) {
        apo_enemy parent = *e;
        int room = enemy_cap_at(p->echelon) - enemy_count(s) + 1;
        for (int k = 0; k < imin(parent.split_into, room); k++) {
            int slot = free_enemy(s);
            if (slot < 0) break;
            apo_enemy *c2 = &s->enemies[slot];
            configure_enemy(s, c2, EK_DRIFTER, parent.x + apo_frand(s, -5, 5), parent.y + apo_frand(s, -5, 5), p->echelon);
            c2->radius = fmaxf(3.5f, parent.radius * 0.55f);
            c2->max_hp = c2->hp = fmaxf(4.f, parent.max_hp * 0.28f);
            c2->speed *= 1.4f;
            c2->score = (int16_t)imax(5, parent.score / 4);
            c2->weapon = p->echelon >= 14 ? EW_FAN3 : EW_BOLT;
            c2->cadence = 1.2f;
            c2->hue = parent.hue;
        }
    }
    int ne = ech_for_kills(p->kills);
    if (ne != p->echelon) {
        player_apply_echelon(s, ne);
        s->flash = 1.f;
        s->shake = fmaxf(s->shake, 3.f);
        s->banner_t = 180;
        sim_burst(s, p->x, p->y, gsg_rgb(178, 255, 242), 18, 70, 0.7f, 2);
        sfx(s, SFX_ECHELON, 1.f);
        for (int k = 0; k < MAX_PICKUPS; k++) s->pickups[k].vacuum = 1;
        begin_warp(s);
    }
}

static void hit_enemy(apo_state *s, int i, float dmg, uint16_t c, int fx)
{
    apo_enemy *e = &s->enemies[i];
    if (!e->alive) return;
    e->hp -= dmg;
    e->flash = 1.f;
    if (fx) {
        float dx = e->x - s->p.x, dy = e->y - s->p.y, d = fmaxf(1.f, lenf(dx, dy));
        e->vx += dx / d * 6.f; e->vy += dy / d * 6.f;
        sim_burst(s, e->x, e->y, c, 3, 55, 0.25f, 1);
    }
    if (e->hp <= 0) kill_enemy(s, i);
    else if (fx) sfx(s, SFX_HIT, apo_frand(s, 0.9f, 1.15f));
}

static void area_blast(apo_state *s, float x, float y, float r, float dmg, uint16_t c)
{
    blast_ring(s, x, y, r, c, 0.45f);
    sim_burst(s, x, y, c, 14, r * 2.5f, 0.4f, 2);
    sfx(s, SFX_EXPLODE, 0.8f);
    for (int i = 0; i < MAX_ENEMIES; i++) {
        apo_enemy *e = &s->enemies[i];
        if (e->alive && lenf(e->x - x, e->y - y) <= r + e->radius) hit_enemy(s, i, dmg, c, 0);
    }
}

/* ---- the ship takes a hit ------------------------------------------------------ */
static void die_or_rebirth(apo_state *s)
{
    apo_player *p = &s->p;
    int tier = player_tier(p->ship_level);
    sim_burst(s, p->x, p->y, gsg_rgb(255, 210, 140), 40, 160, 1.0f, 2);
    blast_ring(s, p->x, p->y, 40, gsg_rgb(255, 230, 180), 1.1f);
    s->shake = fmaxf(s->shake, 5.f);
    if (tier > 0) {
        /* The hulls nest: the destroyed ship releases the intact hull inside it. */
        p->shells_lost++;
        p->lost_hull_this_echelon = 1;
        p->ship_level = tier * 3 - 1;
        p->rebirth_debt = imax(0, p->echelon - p->ship_level);
        p->hull_max = p->hull = ech_hull_max(p->ship_level);
        p->energy_max = p->energy = ech_energy_max(p->ship_level);
        p->overshield = OVERSHIELD_MAX;
        p->shield_active = 0; p->shield_broken = 0;
        p->charge = 0; p->charge_slot = -1;
        p->vx = p->vy = 0;
        p->alive = 1;
        p->invuln = REBIRTH_INVULN;
        clamp_weapons(p);
        for (int i = 0; i < MAX_ENEMIES; i++) {
            apo_enemy *e = &s->enemies[i];
            if (e->alive && lenf(e->x - p->x, e->y - p->y) < REBIRTH_CLEAR) kill_enemy(s, i);
        }
        for (int i = 0; i < MAX_EBULLETS; i++)
            if (s->eshots[i].alive && lenf(s->eshots[i].x - p->x, s->eshots[i].y - p->y) < REBIRTH_CLEAR) s->eshots[i].alive = 0;
        sfx(s, SFX_REBIRTH, 1.f);
        s->banner_t = 120;
        return;
    }
    p->shells_lost++;
    p->alive = 0;
    sfx(s, SFX_DIE, 1.f);
}

static void damage_player(apo_state *s, float amount, float fx, float fy)
{
    apo_player *p = &s->p;
    if (!p->alive || p->invuln > 0 || s->warp_t > 0) return;
    p->hit_flash = 0.35f;
    float a = atan2f(fy - p->y, fx - p->x);
    int slot = 0;
    for (int i = 0; i < 4; i++) if (p->shield_marks[i][1] < p->shield_marks[slot][1]) slot = i;
    if (p->overshield > 0) {
        float ab = fminf(p->overshield, amount);
        p->overshield -= ab; amount -= ab;
        p->shield_marks[slot][0] = a; p->shield_marks[slot][1] = 0.42f;
        if (amount <= 0.05f) return;
    }
    if (p->shield_active && p->energy > 0) {
        float ab = amount * ech_shield_soak(p->ship_level), cost = ab * 1.25f;
        if (cost > p->energy) { ab *= p->energy / fmaxf(cost, 0.001f); cost = p->energy; }
        p->energy = fmaxf(0, p->energy - cost);
        amount -= ab;
        p->shield_marks[slot][0] = a; p->shield_marks[slot][1] = 0.42f;
        if (p->energy <= 0) { p->shield_active = 0; p->shield_broken = 0.5f; }
    }
    if (amount <= 0.05f) return;
    amount *= 1.f - ech_armor(p->ship_level);
    p->hull -= amount;
    sfx(s, SFX_HURT, 1.f);
    s->shake = fmaxf(s->shake, 1.2f);
    if (p->hull <= 0) { p->hull = 0; die_or_rebirth(s); }
}

/* ---- projectiles ------------------------------------------------------------------- */
static int step_shot_motion(apo_state *s, apo_shot *b, int hostile)
{
    float dt = APO_DT;
    b->life -= dt;
    if (b->life <= 0) return 0;
    if (b->homing > 0) {
        float tx, ty;
        int ok = 0;
        if (hostile) { tx = s->p.x; ty = s->p.y; ok = s->p.alive; }
        else {
            int t = nearest_enemy(s, b->x, b->y, 240.f);
            if (t >= 0) { tx = s->enemies[t].x; ty = s->enemies[t].y; ok = 1; }
        }
        if (ok) {
            float sp = lenf(b->vx, b->vy), cur = atan2f(b->vy, b->vx), want = atan2f(ty - b->y, tx - b->x);
            float d = wrapf(want - cur), lim = b->homing * dt;
            cur += clampf(d, -lim, lim);
            b->vx = cosf(cur) * sp; b->vy = sinf(cur) * sp;
        }
    }
    if (b->grow > 0) b->radius += b->grow * dt;
    if (b->kind == WK_FLAME) { b->vx *= expf(-2.5f * dt); b->vy *= expf(-2.5f * dt); }
    b->x += b->vx * dt;
    b->y += b->vy * dt;
    if (b->kind == WK_MISSILE && ((apo_rand(s) & 3) == 0))
        part(s, b->x, b->y, -b->vx * 0.1f, -b->vy * 0.1f, 0.25f, gsg_rgb(255, 190, 110), 1, 1);
    return b->x > -30 && b->x < W + 30 && b->y > -30 && b->y < H + 30;
}

static void detonate(apo_state *s, apo_shot *b)
{
    if (b->blast > 0) area_blast(s, b->x, b->y, b->blast, b->blast_dmg > 0 ? b->blast_dmg : b->dmg, b->color);
    b->alive = 0;
}

static void step_pshots(apo_state *s)
{
    for (int i = 0; i < MAX_PBULLETS; i++) {
        apo_shot *b = &s->pshots[i];
        if (!b->alive) continue;
        if (b->fuse > 0) {
            b->fuse -= APO_DT;
            if (b->fuse <= 0) { detonate(s, b); continue; }
        }
        if (!step_shot_motion(s, b, 0)) {
            if (b->blast > 0 && b->life <= 0) detonate(s, b);
            else b->alive = 0;
            continue;
        }
        /* Player fire cancels missiles the swarm launched at it. */
        for (int k = 0; k < MAX_EBULLETS; k++) {
            apo_shot *m = &s->eshots[k];
            if (m->alive && m->kind == WK_MISSILE && lenf(m->x - b->x, m->y - b->y) < m->radius + b->radius + 1) {
                m->alive = 0;
                sim_burst(s, m->x, m->y, m->color, 4, 40, 0.2f, 1);
                if (!b->pierce && !b->through) { b->alive = 0; break; }
            }
        }
        if (!b->alive) continue;
        for (int j = 0; j < MAX_ENEMIES; j++) {
            apo_enemy *e = &s->enemies[j];
            if (!e->alive || j == b->last_hit) continue;
            float dx = e->x - b->x, dy = e->y - b->y;
            if (dx * dx + dy * dy > (e->radius + b->radius) * (e->radius + b->radius)) continue;
            b->last_hit = (int16_t)j;
            if (b->freeze > 0) e->frozen = fmaxf(e->frozen, b->freeze);
            if (b->slow > 0) e->slow_t = fmaxf(e->slow_t, b->slow);
            if (b->stun > 0) e->stun = fmaxf(e->stun, apo_frand(s, 3.f, 5.f));
            if (b->dot_dps > 0) { e->dot_dps = fmaxf(e->dot_dps, b->dot_dps); e->dot_t = fmaxf(e->dot_t, b->dot_time); }
            if (b->push > 0 || b->yank > 0) {
                float d = fmaxf(1.f, lenf(dx, dy)), k = b->push > 0 ? b->push : -b->yank;
                float ux = b->push > 0 ? dx / d : (s->p.x - e->x), uy = b->push > 0 ? dy / d : (s->p.y - e->y);
                if (b->yank > 0) { float l = fmaxf(1.f, lenf(ux, uy)); ux /= l; uy /= l; k = b->yank; }
                e->vx = ux * k; e->vy = uy * k; e->push_t = 0.35f;
            }
            hit_enemy(s, j, b->dmg, b->color, 1);
            if (b->blast > 0 && b->kind != WK_MISSILE) { detonate(s, b); break; }
            if (b->blast > 0) area_blast(s, b->x, b->y, b->blast, b->blast_dmg, b->color);
            if (b->bounce > 0) {
                b->bounce--;
                int t = -1; float bd = 130.f * 130.f;
                for (int q = 0; q < MAX_ENEMIES; q++) {
                    apo_enemy *o = &s->enemies[q];
                    if (!o->alive || q == j) continue;
                    float ex = o->x - b->x, ey = o->y - b->y;
                    if (ex * ex + ey * ey < bd) { bd = ex * ex + ey * ey; t = q; }
                }
                if (t >= 0) {
                    float sp = lenf(b->vx, b->vy), ex = s->enemies[t].x - b->x, ey = s->enemies[t].y - b->y, l = fmaxf(1, lenf(ex, ey));
                    b->vx = ex / l * sp; b->vy = ey / l * sp;
                    continue;
                }
            }
            if (b->through) continue;
            if (b->pierce > 0) { b->pierce--; continue; }
            b->alive = 0;
            break;
        }
    }
}

static void step_eshots(apo_state *s)
{
    apo_player *p = &s->p;
    for (int i = 0; i < MAX_EBULLETS; i++) {
        apo_shot *b = &s->eshots[i];
        if (!b->alive) continue;
        if (!step_shot_motion(s, b, 1)) { b->alive = 0; continue; }
        float hr = 4.f * player_scale(p) + b->radius;
        if (p->alive && lenf(b->x - p->x, b->y - p->y) < hr) {
            damage_player(s, b->dmg, b->x, b->y);
            sim_burst(s, b->x, b->y, b->color, 4, 50, 0.25f, 1);
            b->alive = 0;
        }
    }
    for (int i = 0; i < MAX_EBEAMS; i++) {
        apo_ebeam *b = &s->ebeams[i];
        if (!b->alive) continue;
        b->t += APO_DT;
        if (b->t >= EB_TELEGRAPH && !b->fired) {
            b->fired = 1;
            sfx(s, SFX_BEAM, 0.7f);
            float rx = p->x - b->x, ry = p->y - b->y, t = rx * b->dx + ry * b->dy;
            if (p->alive && t > 0 && t < b->len && fabsf(rx * b->dy - ry * b->dx) < 5.f + 3.f * player_scale(p))
                damage_player(s, b->dmg, p->x - b->dx * 4, p->y - b->dy * 4);
        }
        if (b->t >= EB_TELEGRAPH + EB_BURN) b->alive = 0;
    }
}

static void collide_player(apo_state *s)
{
    apo_player *p = &s->p;
    if (!p->alive) return;
    float pr = 5.f * player_scale(p);
    for (int i = 0; i < MAX_ENEMIES; i++) {
        apo_enemy *e = &s->enemies[i];
        if (!e->alive) continue;
        float dx = e->x - p->x, dy = e->y - p->y, d = lenf(dx, dy);
        if (d < e->radius + pr) {
            float dmg = e->bullet_dmg * (e->big ? 1.6f : 1.1f);
            e->hits_on_player++;
            damage_player(s, dmg, e->x, e->y);
            hit_enemy(s, i, 18.f + 4.f * p->ship_level, gsg_rgb(255, 255, 255), 1);
            if (e->alive) { e->vx = dx / fmaxf(d, 1) * 90; e->vy = dy / fmaxf(d, 1) * 90; e->push_t = 0.3f; }
            p->vx -= dx / fmaxf(d, 1) * 40; p->vy -= dy / fmaxf(d, 1) * 40;
        }
    }
}

/* ---- frame ------------------------------------------------------------------------- */
void sim_step(apo_state *s, const gsg_input *in, const gsg_host *host)
{
    (void)host;
    float dt = APO_DT;
    apo_player *p = &s->p;
    verbs v;
    if (s->attract) autopilot(s, &v);
    else read_verbs(s, in, &v);
    s->elapsed += dt;
    s->shake = fmaxf(0, s->shake - dt * 8.f);
    s->flash = fmaxf(0, s->flash - dt * 2.f);
    if (s->banner_t > 0) s->banner_t--;
    if (s->kills_popped > 0) s->kills_popped--;

    for (int i = 0; i < MAX_PARTS; i++) {
        apo_part *q = &s->parts[i];
        if (q->life <= 0) continue;
        q->life -= dt;
        q->x += q->vx * dt; q->y += q->vy * dt;
        float k = expf(-2.2f * dt);
        q->vx *= k; q->vy *= k;
    }
    for (int i = 0; i < MAX_BLASTS; i++)
        if (s->blasts[i].alive && (s->blasts[i].t += dt) >= s->blasts[i].max) s->blasts[i].alive = 0;

    if (s->warp_t > 0) {
        /* Hyperspace: the field is torn apart and the run drops into a new locale. */
        s->warp_t--;
        if (s->warp_t == WARP_FRAMES / 2) {
            s->biome = p->echelon % APO_BIOME_COUNT;
            for (int i = 0; i < MAX_ENEMIES; i++)
                if (s->enemies[i].alive) {
                    s->enemies[i].alive = 0;
                    sim_burst(s, s->enemies[i].x, s->enemies[i].y, hsv565(s->enemies[i].hue, 0.5f, 1), 4, 90, 0.3f, 1);
                }
            for (int i = 0; i < MAX_PBULLETS; i++) s->pshots[i].alive = 0;
            s->spawn_timer = 1.0f;
        }
        p->beaming = p->coning = 0;
        step_player(s, &v);
        step_pickups(s);
        return;
    }

    p->beaming = 0;
    p->coning = 0;
    step_player(s, &v);
    if (p->alive) { fire_slot(s, 0, &v); fire_slot(s, 1, &v); }
    if (!p->beaming && !p->coning) p->cone_len = 0;
    director(s);
    for (int i = 0; i < MAX_ENEMIES; i++) {
        apo_enemy *e = &s->enemies[i];
        if (!e->alive) continue;
        step_enemy(s, e);
        if (e->hp <= 0) { kill_enemy(s, i); continue; }
        if (e->frozen > 0 || e->stun > 0) continue;
        e->fire_cd -= dt;
        if (e->brood_count > 0 && p->alive) {
            e->brood_cd -= dt;
            if (e->brood_cd <= 0) { e->brood_cd = e->brood_every; launch_brood(s, e); }
        }
        float dx = e->x - p->x, dy = e->y - p->y;
        if (e->fire_cd <= 0 && p->alive && dx * dx + dy * dy < 240.f * 240.f) {
            enemy_fire(s, e);
            e->fire_cd = e->fire_rate * e->cadence * apo_frand(s, 0.75f, 1.3f);
        }
    }
    step_pshots(s);
    step_eshots(s);
    collide_player(s);
    step_pickups(s);
}

#undef W
#undef H
