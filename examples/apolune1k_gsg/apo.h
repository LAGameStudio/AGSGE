/*
 * apo.h - shared declarations for Apolune 1K GSG.
 *
 * Apolune 1K GSG is a single-player GameStation Go cart adapted from Apolune 1K,
 * a procedural evolutionary shoot-em-up. The playfield keeps the original's
 * 480x270 design resolution; main.c scales it 2x onto the 1024x600 screen.
 *
 * Every mutable byte lives in `apo_state`, which the host owns, so gsgsim can
 * rewind, replay and hot-reload a run. No globals, no pointers in state.
 */
#ifndef APOLUNE_GSG_H
#define APOLUNE_GSG_H

#include <gsg/gfx.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#define APO_W 480
#define APO_H 270
#define APO_SCALE 2
#define APO_OX ((GSG_SCREEN_W - APO_W * APO_SCALE) / 2)
#define APO_OY ((GSG_SCREEN_H - APO_H * APO_SCALE) / 2)
#define APO_DT (1.0f / 60.0f)
#define PI_F 3.14159265f
#define TAU_F 6.28318531f

#define MAX_ENEMIES 46
#define MAX_PBULLETS 360
#define MAX_EBULLETS 220
#define MAX_EBEAMS 12
#define MAX_PICKUPS 24
#define MAX_PARTS 420
#define MAX_BLASTS 16
#define MAX_VOICES 10
#define BOARD_SIZE 10

#define MAX_ECHELON 100
#define PEAK 20
#define EB_TELEGRAPH_F 0.55f

/* ---- static data -------------------------------------------------------- */
typedef struct { uint8_t r, g, b; } rgb8;

enum { L_DOT, L_ROCK, L_SHARD, L_DUST, L_BAND, L_RIDGE, L_RING, L_PLANET, L_GLOW, L_BUBBLE, L_STREAK };
typedef struct { int kind, count; float depth, size; rgb8 color; int alpha; } apo_layer;
typedef struct {
    const char *name;
    rgb8 top, bottom, star, cloud, accent;
    int nlayers;
    apo_layer layers[5];
} apo_biome;

enum {
    WK_BOLT, WK_LASER, WK_MISSILE, WK_FLAK, WK_RAIL, WK_ORB, WK_SAW, WK_CONE, WK_BOMB, WK_ION, WK_WAVE,
    WK_CRYO, WK_GRAPPLE, WK_FLECHETTE, WK_PUSH, WK_ACID, WK_STICKY, WK_SHARD, WK_FLAME, WK_SMART, WK_GLOB,
    WK_TORPEDO, WK_NAPALM, WK_GRENADE, WK_BARREL, WK_PD, WK_BEAM, WK_SQUID
};
typedef struct {
    const char *name;
    int kind;
    rgb8 color;
    int req;
    float cost, cd, speed, dmg;
    int count;
    float spread;
    int pierce;
    float homing, life, radius;
    int semi;
    float offset;
    int swarm, charge;
    float fuse, blast, blast_dmg, stun, cone, arm, grow, push, yank;
    float beam_dps, beam_cost, beam_range, beam_width;
    float cone_half, cone_growth, cone_dps, cone_cost;
    float dot_dps, dot_time, chain, heat, freeze, slow;
    int bounce, through;
    float zap;
} apo_weapon;

enum {
    EK_DRIFTER, EK_SHOOTER, EK_CHASER, EK_WEAVER, EK_SPLITTER, EK_TANK, EK_ORBITER, EK_LANCER, EK_BROOD,
    EK_LINKER, EK_MINER, EK_DRONE, EK_SCOUT, EK_CORSAIR, EK_MANTA, EK_PRONG, EK_SKIFF, EK_FRIGATE,
    EK_RAMMER, EK_DISC, EK_COUNT
};
enum {
    EW_BOLT, EW_TWIN, EW_FAN3, EW_FAN5, EW_SPIRAL, EW_HOMING, EW_STORM, EW_RING5, EW_RING8, EW_LANCE,
    EW_ORB3, EW_ORB5, EW_SEEK, EW_BEAM
};
enum { PK_ENERGY, PK_NANITE, PK_SHIELD, PK_SUPER, PK_WARD, PK_GOLD };
enum { MODE_TITLE, MODE_PLAY, MODE_PAUSE, MODE_DEAD, MODE_INITIALS, MODE_BOARD };

/* ---- live entities ------------------------------------------------------ */
typedef struct {
    float x, y, vx, vy;
    float hp, max_hp, radius, speed;
    float fire_cd, fire_rate, bullet_speed, bullet_dmg, cadence;
    float flash, age, phase, rot, spin, facing, orbit_dir, wobble;
    float hue, sat, bri, accent_hue, hull_len, hull_wid, wing_span;
    float frozen, slow_t, stun, push_t, dot_dps, dot_t, heat;
    float brood_cd, brood_every;
    int16_t kind, weapon, sides, hull_tier, wing_style, paint_style, engine_style;
    int16_t split_into, brood_count, big, score, hits_on_player, alive;
} apo_enemy;

typedef struct {
    float x, y, vx, vy, dmg, life, max_life, radius, homing;
    float fuse, blast, blast_dmg, grow, push, yank, freeze, slow, dot_dps, dot_time, stun;
    int16_t kind, pierce, bounce, through, alive, last_hit;
    uint16_t color;
} apo_shot;

typedef struct { float x, y, dx, dy, t, dmg, len; int16_t alive, fired; } apo_ebeam;
typedef struct { float x, y, vx, vy, age, spin; int16_t kind, alive, vacuum; } apo_pickup;
typedef struct { float x, y, vx, vy, life, max; uint16_t color; uint8_t size, add; } apo_part;
typedef struct { float x, y, r, t, max; uint16_t color; int16_t alive; } apo_blast;
typedef struct { float freq, slide, vol; int32_t len, age, wave; uint32_t phase; } apo_voice;
typedef struct { char init[4]; int32_t score, kills, echelon; } apo_entry;

typedef struct {
    float x, y, vx, vy, angle;
    float hull, hull_max, energy, energy_max, overshield, shield_broken;
    float cd[2], charge, hit_flash, invuln, time_alive, paddle_debt;
    float tap_t[4];
    float beam_x0, beam_y0, beam_x1, beam_y1, beam_w;
    float cone_len, cone_half;
    float shield_marks[4][2];
    int32_t echelon, ship_level, rebirth_debt, shells_lost, lost_hull_this_echelon;
    int32_t kills, score, coins, weapon[2], charge_slot, alive, shield_active, thrusting;
    int32_t beaming, beam_color, coning, practice;
} apo_player;

typedef struct apo_state {
    uint32_t magic;
    uint32_t rng;
    int32_t mode, mode_t, title_biome, attract;
    int32_t biome, warp_t, flash_t, shake_t, banner_t, dead_t, menu_sel;
    int32_t practice_echelon, practice_digits, board_new_rank;
    int32_t initials_pos;
    char initials[4];
    float elapsed, aggression, spawn_timer, shake, flash;
    float kill_times[16];
    int32_t kill_head;
    int32_t kills_popped;
    float autopilot_turn;
    apo_player p;
    apo_enemy enemies[MAX_ENEMIES];
    apo_shot pshots[MAX_PBULLETS];
    apo_shot eshots[MAX_EBULLETS];
    apo_ebeam ebeams[MAX_EBEAMS];
    apo_pickup pickups[MAX_PICKUPS];
    apo_part parts[MAX_PARTS];
    apo_blast blasts[MAX_BLASTS];
    int32_t part_head;
    apo_voice voices[MAX_VOICES];
    uint32_t music_pos;
    float music_level[9], music_target[9];
    int32_t board_loaded;
    apo_entry board[BOARD_SIZE];
    uint16_t screen[APO_W * APO_H];
} apo_state;

/* ---- small shared helpers ---------------------------------------------------- */
static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline float lenf(float x, float y) { return sqrtf(x * x + y * y); }
static inline float wrapf(float a) { while (a > PI_F) a -= TAU_F; while (a < -PI_F) a += TAU_F; return a; }
static inline float lerp_angle(float a, float b, float t) { return a + wrapf(b - a) * t; }
static inline uint16_t c8(rgb8 c) { return gsg_rgb(c.r, c.g, c.b); }
static inline uint32_t hash32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}
static inline float hashf(uint32_t x) { return (float)(hash32(x) & 0xFFFFFF) / 16777215.f; }

/* ---- data.c -------------------------------------------------------------- */
extern const apo_biome APO_BIOMES[];
extern const int APO_BIOME_COUNT;
extern const apo_weapon APO_WEAPONS[];
extern const int APO_WEAPON_COUNT;
extern const char *const APO_TITLES[];
extern const char *const APO_KIND_NAMES[];

int ech_threshold(int n);
int ech_for_kills(int kills);
float ech_progress(int kills);
int ech_late(int e);
float ech_turn_speed(int e);
float ech_accel(int e);
float ech_max_speed(int e);
float ech_hull_max(int e);
float ech_energy_max(int e);
float ech_energy_regen(int e);
float ech_armor(int e);
float ech_shield_soak(int e);
float ech_score_mult(int e);
int weapon_slots_for(int echelon);
int enemy_weapon_for(int e, int kind);
float enemy_cadence_for(int w);
int enemy_cap_at(int level);
int spawn_wave(int e);
int kind_pool(int e, int *out);

/* Shapes, in units of the hull radius (enemies) or pixels (player). */
int enemy_hull_shape(int kind, int sides, float phase, float *xy);
int enemy_panels(int kind, float *xy, int *counts);
int enemy_trim(int kind, float *lines);
int fitting_shape(int style, float *xy);
int player_hull_points(int tier, float *xy);
int player_panels(int tier, float *xy, int *counts);
int player_detail_lines(int tier, float *lines);
int player_engines(int tier, float *xy);
void player_canopy(int tier, float *a, float *b);

/* ---- sim.c --------------------------------------------------------------- */
uint32_t apo_rand(apo_state *s);
float apo_frand(apo_state *s, float lo, float hi);
void sim_reset(apo_state *s, int start_echelon);
void sim_step(apo_state *s, const gsg_input *in, const gsg_host *host);
void sim_burst(apo_state *s, float x, float y, uint16_t c, int n, float speed, float life, int size);
int player_tier(int level);
float player_scale(const apo_player *p);
void player_apply_echelon(apo_state *s, int e);

/* ---- draw.c -------------------------------------------------------------- */
uint16_t hsv565(float h, float s, float v);
uint16_t rgb565(rgb8 c);
uint16_t mix565(uint16_t a, uint16_t b, float t);
void draw_backdrop(apo_state *s, gsgfx *g, int biome, float cam_x, float cam_y);
void draw_world(apo_state *s, gsgfx *g);
void draw_hud(apo_state *s, gsgfx *g);
void draw_player_ship(gsgfx *g, float x, float y, float angle, int level, float scale, float flash, int thrust, float t);
void poly_fill(gsgfx *g, const float *xy, int n, uint16_t c, int a);
void line_a(gsgfx *g, float x0, float y0, float x1, float y1, uint16_t c, int a);
void text_center(gsgfx *g, int y, int scale, uint16_t c, const char *str);
int pf_width(const char *str, int scale);
void pf_text(gsgfx *g, int x, int y, int scale, uint16_t c, const char *str);
void text_shadow(gsgfx *g, int x, int y, int scale, uint16_t c, const char *str);

/* ---- audio.c ------------------------------------------------------------- */
enum { SFX_SHOT, SFX_SHOT_ALT, SFX_SHOT_HEAVY, SFX_HIT, SFX_EXPLODE, SFX_EXPLODE_BIG, SFX_PICKUP, SFX_COIN,
       SFX_SHIELD, SFX_ECHELON, SFX_HURT, SFX_SWITCH, SFX_CHARGE, SFX_BEAM, SFX_JUMP, SFX_REBIRTH, SFX_DIE,
       SFX_MENU, SFX_WAVE };
void sfx(apo_state *s, int id, float pitch);
void audio_tick(apo_state *s, const gsg_host *host);

#endif
