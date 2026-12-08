/*
 * data.c - read-only tables for Apolune 1K GSG: the echelon ladder and its
 * stat curve, locales, the weapon pool, the swarm's genomes and every hull
 * silhouette. Numbers follow Apolune 1K's src/data and src/game scripts.
 */
#include "apo.h"

#include "biomes.inc"
#include "weapons.inc"

/* ---- echelon ladder ------------------------------------------------------ */
static const int MILESTONES[19] = {10, 30, 50, 100, 175, 300, 500, 725, 1000,
                                   1400, 1900, 2500, 3200, 4000, 5000, 6000, 7000, 8000, 10000};
#define BRIEF_TOP 10500
#define TAIL_GAP 160
#define TAIL_STEP 2

int ech_threshold(int n)
{
    if (n <= 0) return 0;
    if (n <= 19) return MILESTONES[n - 1];
    if (n == 20) return BRIEF_TOP;
    int m = n - 20;
    return BRIEF_TOP + TAIL_GAP * m + TAIL_STEP * (m - 1) * m / 2;
}

int ech_for_kills(int kills)
{
    int n = 0;
    while (n < MAX_ECHELON && ech_threshold(n + 1) <= kills) n++;
    return n;
}

float ech_progress(int kills)
{
    int n = ech_for_kills(kills);
    int lo = ech_threshold(n), hi = ech_threshold(n + 1);
    if (n >= MAX_ECHELON || hi <= lo) return 1.f;
    float t = (float)(kills - lo) / (float)(hi - lo);
    return t < 0 ? 0 : t > 1 ? 1 : t;
}


int ech_late(int e) { return imax(imin(e, MAX_ECHELON) - PEAK, 0); }
float ech_turn_speed(int e) { return 2.3f + 0.465f * imin(e, PEAK) + 0.015f * ech_late(e); }
float ech_accel(int e) { return fminf(230.f, 62.f + 9.f * imin(e, PEAK)) + 0.875f * ech_late(e); }

static const float ENGINE[7] = {1.0f, 1.2f, 1.5f, 1.6f, 2.0f, 2.1f, 2.2f};
float ech_max_speed(int e)
{
    if (e >= 21) return 110.f * ENGINE[6] + 6.f + 0.8125f * ech_late(e);
    int level = imax(e, 0);
    int tier = imin(level / 3, 6);
    return 110.f * ENGINE[tier] + 3.f * (float)(level % 3);
}
float ech_hull_max(int e) { return (float)(100 + 12 * imin(e, PEAK) + 4 * ech_late(e)); }
float ech_energy_max(int e) { return fminf(420.f, 100.f + 9.f * imin(e, PEAK) + 1.25f * ech_late(e)); }
float ech_energy_regen(int e)
{
    int tier = imin(imax(e, 0) / 3, 6);
    return fminf(60.f, 16.f + 1.05f * imin(e, PEAK) + 0.2f * ech_late(e) + (float)tier);
}
float ech_armor(int e) { return fminf(0.62f, 0.035f * imin(e, PEAK)) + 0.0009f * ech_late(e); }
float ech_shield_soak(int e) { return fminf(0.95f, 0.45f + 0.025f * imin(e, PEAK)) + 0.000375f * ech_late(e); }
float ech_score_mult(int e) { return 1.f + (float)imin(e, PEAK) * 0.35f; }

int weapon_slots_for(int echelon)
{
    int n = 0;
    for (int i = 0; i < APO_WEAPON_COUNT; i++)
        if (APO_WEAPONS[i].req <= echelon) n = i + 1;
    return n < 1 ? 1 : n;
}

const char *const APO_TITLES[MAX_ECHELON + 1] = {
    "SPORE", "SPRIG", "SHOOT", "TENDRIL", "CARAPACE", "SHELL",
    "BLOOM", "LATTICE", "CREST", "MANTLE", "SPIRE", "CHORUS",
    "HELIX", "CROWN", "AEGIS", "HALO", "NOVA", "PRAXIS", "APOLUNE",
    "SELENE", "PERIGEE", "APOGEE", "UMBRA", "PENUMBRA", "SPRING TIDE",
    "BRINE", "SALT", "CORAL", "REEF", "VENT",
    "SLAG", "FORGE", "BELLOWS", "ANVIL", "TEMPER", "ALLOY", "GIRDER",
    "TRUSS", "FOUNDRY", "MOLTEN", "CINDER",
    "ASH", "SOOT", "EMBER", "PYRE", "KILN", "GLASS", "PRISM", "SPECTRUM",
    "REFRACT",
    "HARMONIC", "CADENCE", "FUGUE", "LITANY", "REQUIEM", "ELEGY", "MANTRA",
    "ORACLE", "SIBYL", "PARABLE", "HYMN",
    "VIGIL", "PSALM", "ANTIPHON", "WAKE", "VESPER", "MATINS", "LAUDS",
    "NOCTURNE", "AURORA",
    "ZENITH", "NADIR", "MERIDIAN", "SOLSTICE", "EQUINOX", "ECLIPSE",
    "OCCULT", "TRANSIT", "PARALLAX", "EPICYCLE",
    "MAGNETAR", "PULSAR", "QUASAR", "HORIZON", "SINGULAR", "COLLAPSE",
    "DWARF", "GIANT", "SUPERNOVA", "REMNANT",
    "APHELION", "APOTHEOSIS", "EMPYREAN", "SERAPH", "THRONE", "JUDGEMENT",
    "OMEGA", "EVENTIDE", "TERMINUS", "APOLUNE 1K",
};

const char *const APO_KIND_NAMES[EK_COUNT] = {
    "DRIFTER", "SHOOTER", "CHASER", "WEAVER", "SPLITTER", "TANK", "ORBITER", "LANCER", "BROOD",
    "LINKER", "MINER", "DRONE", "SCOUT", "CORSAIR", "MANTA", "PRONG", "SKIFF", "FRIGATE", "RAMMER", "DISC"};

/* ---- swarm director ------------------------------------------------------ */
int enemy_cap_at(int level)
{
    int e = level < 0 ? 0 : level > PEAK ? PEAK : level;
    float share = powf((float)e / 20.f, 1.2f);
    return imin(MAX_ENEMIES, 2 + (int)lroundf(38.f * share));
}

int spawn_wave(int e)
{
    int c = imin(e, PEAK);
    return c < 6 ? 1 : 1 + c / 4;
}

int kind_pool(int e, int *out)
{
    int n = 0;
#define ADD(k) out[n++] = (k)
    ADD(EK_DRIFTER); ADD(EK_DRIFTER); ADD(EK_DRIFTER);
    if (e >= 1) ADD(EK_SHOOTER);
    if (e >= 2) { ADD(EK_CHASER); ADD(EK_DRIFTER); }
    if (e >= 4) { ADD(EK_WEAVER); ADD(EK_SHOOTER); }
    if (e >= 6) { ADD(EK_TANK); ADD(EK_ORBITER); }
    if (e >= 4) ADD(EK_MINER);
    if (e >= 9) ADD(EK_MINER);
    if (e >= 11) ADD(EK_SPLITTER);
    if (e >= 12) ADD(EK_BROOD);
    if (e >= 12) { ADD(EK_LINKER); ADD(EK_LINKER); }
    if (e >= 16) ADD(EK_LINKER);
    if (e >= 14) { ADD(EK_LANCER); ADD(EK_SHOOTER); }
    if (e >= 2) ADD(EK_SCOUT);
    if (e >= 3) ADD(EK_CORSAIR);
    if (e >= 5) ADD(EK_MANTA);
    if (e >= 7) ADD(EK_SKIFF);
    if (e >= 8) ADD(EK_PRONG);
    if (e >= 10) ADD(EK_FRIGATE);
    if (e >= 13) ADD(EK_RAMMER);
    if (e >= 15) ADD(EK_DISC);
#undef ADD
    return n;
}

int enemy_weapon_for(int e, int kind)
{
    switch (kind) {
    case EK_DRIFTER: return e < 6 ? EW_BOLT : EW_TWIN;
    case EK_SHOOTER:
        if (e >= 31) return EW_SEEK;
        if (e < 2) return EW_BOLT;
        if (e < 4) return EW_FAN3;
        if (e < 7) return EW_HOMING;
        if (e < 11) return EW_SPIRAL;
        if (e < 15) return EW_FAN5;
        return EW_STORM;
    case EK_CHASER: return e < 9 ? EW_BOLT : EW_FAN3;
    case EK_WEAVER:
        if (e >= 33) return EW_SEEK;
        if (e < 5) return EW_BOLT;
        if (e < 9) return EW_FAN3;
        if (e < 13) return EW_SPIRAL;
        return EW_RING5;
    case EK_SPLITTER: return e < 14 ? EW_FAN3 : EW_RING5;
    case EK_TANK: return e >= 38 ? EW_BEAM : e < 9 ? EW_ORB3 : EW_ORB5;
    case EK_ORBITER: return e < 7 ? EW_BOLT : EW_LANCE;
    case EK_LANCER: return e >= 34 ? EW_BEAM : e < 17 ? EW_LANCE : EW_STORM;
    case EK_BROOD: return e >= 18 ? EW_RING8 : e >= 16 ? EW_RING5 : EW_ORB3;
    case EK_LINKER: return e < 16 ? EW_SPIRAL : EW_RING5;
    case EK_MINER: return e < 10 ? EW_ORB3 : EW_RING5;
    case EK_SCOUT: return e < 8 ? EW_BOLT : EW_TWIN;
    case EK_CORSAIR: return e < 15 ? EW_FAN3 : EW_SPIRAL;
    case EK_MANTA: return e < 14 ? EW_TWIN : EW_FAN5;
    case EK_PRONG: return e < 34 ? EW_LANCE : EW_BEAM;
    case EK_SKIFF: return e < 18 ? EW_FAN3 : EW_SEEK;
    case EK_FRIGATE: return e < 20 ? EW_ORB3 : EW_ORB5;
    case EK_RAMMER: return e < 20 ? EW_BOLT : EW_LANCE;
    case EK_DISC: return e < 25 ? EW_RING5 : EW_RING8;
    default: return EW_BOLT;
    }
}

float enemy_cadence_for(int w)
{
    switch (w) {
    case EW_TWIN: return 1.15f;
    case EW_FAN5: return 1.2f;
    case EW_HOMING: return 1.45f;
    case EW_STORM: return 1.7f;
    case EW_SPIRAL: return 0.8f;
    case EW_RING5: return 1.5f;
    case EW_RING8: return 1.8f;
    case EW_LANCE: return 1.7f;
    case EW_ORB3: return 1.3f;
    case EW_ORB5: return 1.5f;
    case EW_SEEK: return 1.35f;
    case EW_BEAM: return 2.2f;
    default: return 1.f;
    }
}

/* ---- shapes -------------------------------------------------------------- */
static int copy_pts(float *dst, const float *src, int n)
{
    memcpy(dst, src, sizeof(float) * 2 * n);
    return n;
}
/* Append `pts` and its mirror (reversed so both wind the same way). */
static int mirrored(float *xy, int *counts, int idx, const float *pts, int n)
{
    float *a = xy + idx * 16, *b = xy + (idx + 1) * 16;
    for (int i = 0; i < n; i++) {
        a[i * 2] = pts[i * 2]; a[i * 2 + 1] = pts[i * 2 + 1];
        b[i * 2] = pts[(n - 1 - i) * 2]; b[i * 2 + 1] = -pts[(n - 1 - i) * 2 + 1];
    }
    counts[idx] = counts[idx + 1] = n;
    return idx + 2;
}

#define P(...) do { static const float pts_[] = {__VA_ARGS__}; return copy_pts(xy, pts_, (int)(sizeof pts_ / sizeof pts_[0]) / 2); } while (0)

int enemy_hull_shape(int kind, int sides, float phase, float *xy)
{
    switch (kind) {
    case EK_SHOOTER: P(1.45f,0, 0.75f,-0.45f, 0.35f,-1.f, -0.55f,-0.95f, -1.f,0, -0.55f,0.95f, 0.35f,1.f, 0.75f,0.45f);
    case EK_CHASER: P(1.6f,0, 0.45f,-0.5f, -0.35f,-0.9f, -1.05f,-0.55f, -1.05f,0.55f, -0.35f,0.9f, 0.45f,0.5f);
    case EK_WEAVER: P(1.3f,0, 0.45f,-0.35f, -0.45f,-0.5f, -1.f,0, -0.45f,0.5f, 0.45f,0.35f);
    case EK_SPLITTER: P(1.3f,0, 0.55f,-0.55f, 0,-1.f, -0.9f,-0.85f, -1.2f,0, -0.9f,0.85f, 0,1.f, 0.55f,0.55f);
    case EK_TANK: P(1.4f,0, 0.95f,-0.6f, 0.5f,-1.f, -0.7f,-1.f, -1.2f,-0.65f, -1.3f,0, -1.2f,0.65f, -0.7f,1.f, 0.5f,1.f, 0.95f,0.6f);
    case EK_LANCER: P(1.8f,0, 0.85f,-0.35f, 0.25f,-0.7f, -0.8f,-0.7f, -1.1f,0, -0.8f,0.7f, 0.25f,0.7f, 0.85f,0.35f);
    case EK_BROOD: P(1.25f,0, 0.9f,-0.7f, 0.2f,-1.05f, -0.8f,-0.95f, -1.15f,0, -0.8f,0.95f, 0.2f,1.05f, 0.9f,0.7f);
    case EK_LINKER: P(1.1f,0, 0.85f,-0.6f, 0.3f,-0.95f, -0.6f,-0.9f, -0.95f,0, -0.6f,0.9f, 0.3f,0.95f, 0.85f,0.6f);
    case EK_MINER: P(1.3f,0, 1.f,-0.6f, 0.6f,-0.95f, -0.8f,-0.9f, -1.15f,0, -0.8f,0.9f, 0.6f,0.95f, 1.f,0.6f);
    case EK_SCOUT: P(1.65f,0, 0.3f,-0.4f, -0.65f,-0.65f, -1.15f,-0.4f, -0.75f,0, -1.15f,0.4f, -0.65f,0.65f, 0.3f,0.4f);
    case EK_CORSAIR: P(0.85f,0, 1.25f,-0.42f, 0.8f,-0.9f, -0.95f,-0.85f, -1.2f,0, -0.95f,0.85f, 0.8f,0.9f, 1.25f,0.42f);
    case EK_MANTA: P(1.5f,0, 0.45f,-0.36f, -0.3f,-1.1f, -1.2f,-0.8f, -0.7f,0, -1.2f,0.8f, -0.3f,1.1f, 0.45f,0.36f);
    case EK_PRONG: P(0.55f,0, 1.5f,-0.42f, 1.1f,-0.65f, -0.65f,-0.75f, -1.25f,-0.4f, -1.05f,0, -1.25f,0.4f, -0.65f,0.75f, 1.1f,0.65f, 1.5f,0.42f);
    case EK_SKIFF: P(1.1f,-0.42f, 0.65f,-0.85f, -0.7f,-0.9f, -1.1f,-0.55f, -1.1f,0.55f, -0.7f,0.9f, 0.65f,0.85f, 1.1f,0.42f);
    case EK_FRIGATE: P(1.75f,0, 1.25f,-0.35f, 0.65f,-0.42f, 0.35f,-0.75f, -0.9f,-0.75f, -1.35f,-0.45f, -1.35f,0.45f, -0.9f,0.75f, 0.35f,0.75f, 0.65f,0.42f, 1.25f,0.35f);
    case EK_RAMMER: P(1.3f,-0.55f, 0.95f,-0.85f, 0,-0.75f, -0.55f,-0.38f, -1.25f,-0.3f, -1.25f,0.3f, -0.55f,0.38f, 0,0.75f, 0.95f,0.85f, 1.3f,0.55f);
    case EK_DISC: P(1.3f,0, 0.7f,-0.7f, 0,-1.05f, -0.75f,-0.7f, -1.05f,0, -0.75f,0.7f, 0,1.05f, 0.7f,0.7f);
    case EK_DRONE: P(1.5f,0, 0.55f,-0.95f, 0.35f,-0.35f, -0.6f,-0.95f, -0.35f,-0.25f, -1.05f,0, -0.35f,0.25f, -0.6f,0.95f, 0.35f,0.35f, 0.55f,0.95f);
    case EK_ORBITER:
        for (int i = 0; i < 10; i++) { float a = TAU_F * i / 10.f; xy[i * 2] = cosf(a); xy[i * 2 + 1] = sinf(a); }
        return 10;
    default: {
        int n = sides < 4 ? 4 : sides > 9 ? 9 : sides;
        for (int i = 0; i < n; i++) {
            float a = TAU_F * i / n, rr = 0.92f + 0.18f * sinf(phase + i * 1.7f);
            xy[i * 2] = cosf(a) * rr; xy[i * 2 + 1] = sinf(a) * rr;
        }
        return n;
    }
    }
}

/* Panels: up to 8 polygons of up to 8 points, stored 16 floats apart. */
#define PANEL(...) do { static const float pts_[] = {__VA_ARGS__}; idx = mirrored(xy, counts, idx, pts_, (int)(sizeof pts_ / sizeof pts_[0]) / 2); } while (0)
int enemy_panels(int kind, float *xy, int *counts)
{
    int idx = 0;
    switch (kind) {
    case EK_SHOOTER: PANEL(0.35f,-0.35f, 0.95f,-1.9f, -0.95f,-1.65f, -0.9f,-0.35f); break;
    case EK_CHASER: PANEL(-0.5f,-0.45f, -1.35f,-1.25f, -1.2f,-0.15f); break;
    case EK_WEAVER: PANEL(0.7f,-0.25f, 0.45f,-1.15f, -0.15f,-1.95f, -1.1f,-1.6f, -1.15f,-0.75f, -0.55f,-0.3f); break;
    case EK_SPLITTER: PANEL(0.15f,-0.35f, -0.1f,-1.25f, -0.85f,-1.f, -0.75f,-0.3f); break;
    case EK_TANK: PANEL(0.35f,-0.95f, 0.75f,-1.5f, -0.35f,-1.45f, -0.7f,-0.95f); break;
    case EK_LANCER: PANEL(0.35f,-0.6f, -0.55f,-1.5f, -1.15f,-1.15f, -0.95f,-0.6f); break;
    case EK_BROOD: PANEL(0.5f,-0.85f, 0.75f,-1.55f, -0.2f,-1.4f, -0.45f,-0.85f); break;
    case EK_MINER: PANEL(0.9f,-0.55f, 1.55f,-0.95f, 1.5f,-0.35f, 0.9f,-0.2f); break;
    case EK_LINKER: PANEL(0.55f,-0.75f, 1.35f,-1.25f, 1.5f,-0.55f, 0.6f,-0.4f); break;
    case EK_CORSAIR: PANEL(1.2f,-0.4f, 1.35f,-0.7f, -0.95f,-1.f, -1.25f,-0.55f); break;
    case EK_MANTA: PANEL(0.6f,-0.3f, -0.1f,-1.6f, -1.25f,-1.45f, -0.65f,-0.3f); break;
    case EK_FRIGATE: PANEL(0.55f,-0.55f, 0.4f,-1.05f, -0.9f,-1.f, -1.1f,-0.55f); break;
    case EK_DISC: PANEL(0,-0.7f, -0.7f,-1.1f, -1.25f,-0.7f, -0.7f,-0.25f); break;
    default: break;
    }
    return idx;
}

int fitting_shape(int style, float *xy)
{
    switch (style) {
    case 0: P(0.35f,-0.4f, -0.4f,-1.5f, -1.25f,-1.25f, -0.7f,-0.35f);
    case 1: P(0.15f,-0.5f, 0.55f,-1.25f, 1.25f,-1.35f, 0.55f,-0.65f);
    case 2: P(0.55f,-0.55f, 0.45f,-1.05f, -0.65f,-1.05f, -0.9f,-0.55f);
    case 3: P(0.2f,-0.45f, -0.25f,-0.9f, -1.45f,-0.85f, -1.2f,-0.35f);
    case 4: P(0.5f,-0.6f, 0.5f,-1.15f, -0.5f,-1.3f, -0.75f,-0.6f);
    default: P(0.2f,-0.4f, -0.25f,-1.55f, -0.55f,-0.75f, -0.8f,-0.4f);
    }
}

#define L(...) do { static const float l_[] = {__VA_ARGS__}; memcpy(lines, l_, sizeof l_); return (int)(sizeof l_ / sizeof l_[0]) / 4; } while (0)
int enemy_trim(int kind, float *lines)
{
    switch (kind) {
    case EK_DRONE: L(1.35f,-0.2f,1.85f,-0.6f, 1.35f,0.2f,1.85f,0.6f);
    case EK_SHOOTER: L(1.3f,-0.3f,1.95f,-0.85f, 1.3f,0.3f,1.95f,0.85f, 0.2f,-1.f,0.2f,-1.5f, 0.2f,1.f,0.2f,1.5f);
    case EK_LANCER: L(1.6f,0,2.1f,0, -0.2f,-0.7f,-0.2f,-1.3f, -0.2f,0.7f,-0.2f,1.3f);
    case EK_MINER: L(1.2f,-0.3f,1.75f,-0.3f, 1.2f,0.3f,1.75f,0.3f);
    case EK_LINKER: L(0.9f,-0.5f,1.5f,-0.9f, 0.9f,0.5f,1.5f,0.9f);
    case EK_TANK: L(0.9f,-0.4f,1.35f,-0.4f, 0.9f,0.4f,1.35f,0.4f);
    case EK_BROOD: L(1.f,0,1.45f,0);
    default: return 0;
    }
}

/* ---- player hulls: seven generations, three rungs each ------------------- */
int player_hull_points(int tier, float *xy)
{
    switch (tier) {
    case 0: P(13,0, 6,-2.4f, 1,-3.1f, -5,-2.6f, -8,-1.2f, -8,1.2f, -5,2.6f, 1,3.1f, 6,2.4f);
    case 1: P(14,0, 8,-1.8f, 4,-3.2f, -2,-3.6f, -7,-2.2f, -9,0, -7,2.2f, -2,3.6f, 4,3.2f, 8,1.8f);
    case 2: P(15,0, 9,-2.f, 4,-3.4f, -3,-3.6f, -8,-2.f, -10,0, -8,2.f, -3,3.6f, 4,3.4f, 9,2.f);
    case 3: P(15,0, 10,-2.8f, 5,-4.6f, -3,-4.6f, -9,-2.6f, -11,0, -9,2.6f, -3,4.6f, 5,4.6f, 10,2.8f);
    case 4: P(16,0, 11,-3.2f, 5,-5.6f, -4,-5.2f, -10,-3.f, -12,0, -10,3.f, -4,5.2f, 5,5.6f, 11,3.2f);
    case 5: P(17,0, 13,-2.4f, 9,-4.6f, 3,-6.2f, -5,-5.6f, -11,-3.4f, -13,0, -11,3.4f, -5,5.6f, 3,6.2f, 9,4.6f, 13,2.4f);
    default: P(18,0, 14,-3.f, 10,-5.2f, 3,-6.8f, -6,-6.2f, -12,-3.8f, -14,0, -12,3.8f, -6,6.2f, 3,6.8f, 10,5.2f, 14,3.f);
    }
}

int player_panels(int tier, float *xy, int *counts)
{
    int idx = 0;
    switch (tier) {
    case 0: break;
    case 1: PANEL(5,-2.4f, 2,-7.2f, -4.2f,-6.4f, -4.f,-2.8f); break;
    case 2: PANEL(4,-4.6f, 9,-6.2f, 10.5f,-4.8f, 5,-3.8f); PANEL(4,-3.2f, 1,-6.2f, -4,-5.4f, -4,-3.f); break;
    case 3: PANEL(5,-4.6f, 1,-8.8f, -5.6f,-7.8f, -5.f,-4.2f); PANEL(7,-4.2f, 11,-5.f, 11,-3.4f, 7,-3.f); break;
    case 4: PANEL(5,-5.4f, 1,-10.f, -6.6f,-8.8f, -6.2f,-4.8f); PANEL(0,-10.4f, 2.6f,-10.8f, 2.6f,-9.2f, 0,-9.4f); break;
    case 5: PANEL(5,-6.f, 1,-11.f, -7,-9.6f, -6.6f,-5.2f); PANEL(9,-5.f, 13,-6.f, 13,-4.4f, 9,-3.8f); break;
    default:
        PANEL(6,-6.6f, 1,-12.6f, -8,-11.f, -7.4f,-5.8f);
        PANEL(0,-12.4f, 3,-13.f, 3,-11.2f, 0,-11.6f);
        PANEL(15,-1.8f, 20,-1.4f, 20,-0.6f, 15,-0.5f);
        break;
    }
    return idx;
}

int player_detail_lines(int tier, float *lines)
{
    static const float t1[] = {2,-7.2f,-0.5f,-8.4f, 2,7.2f,-0.5f,8.4f};
    static const float t2[] = {3,-3.4f,6,-4.8f, 3,3.4f,6,4.8f, 10,-1.8f,13,-1.2f, 10,1.8f,13,1.2f};
    static const float t3[] = {-5,-4.8f,-9,-5.8f, -5,4.8f,-9,5.8f, 6,-1.f,6,1.f, -2,-1.2f,-2,1.2f};
    static const float t4[] = {-8,-5.4f,-12,-6.6f, -8,5.4f,-12,6.6f};
    static const float t5[] = {9,-6.2f,5,-7.6f, 9,6.2f,5,7.6f, 15,-1.f,19,-0.8f, 15,1.f,19,0.8f};
    int n = 0;
#define ADDL(arr) do { memcpy(lines + n * 4, arr, sizeof arr); n += (int)(sizeof arr / sizeof arr[0]) / 4; } while (0)
    if (tier >= 1) ADDL(t1);
    if (tier >= 2) ADDL(t2);
    if (tier >= 3) ADDL(t3);
    if (tier >= 4) ADDL(t4);
    if (tier >= 5) ADDL(t5);
#undef ADDL
    return n;
}

int player_engines(int tier, float *xy)
{
    switch (tier) {
    case 0: P(-8,0);
    case 1: P(-9,0);
    case 2: P(-10,-2.2f, -10,2.2f);
    case 3: P(-11,-2.8f, -11,2.8f);
    case 4: P(-12,0, -10,-3.4f, -10,3.4f);
    case 5: P(-13,-2.6f, -13,2.6f);
    default: P(-14,-3.4f, -14,0, -14,3.4f);
    }
}

void player_canopy(int tier, float *a, float *b)
{
    static const float spans[7][2] = {{2, 10}, {3, 11}, {4, 12}, {4, 12}, {5, 13}, {6, 14}, {7, 15}};
    int t = tier < 0 ? 0 : tier > 6 ? 6 : tier;
    *a = spans[t][0];
    *b = spans[t][1];
}
