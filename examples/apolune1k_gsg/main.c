/*
 * main.c - Apolune 1K GSG cart entry: title, run, pause, results, initials and
 * the local top-ten board, plus the 2x present onto the GameStation Go screen.
 *
 * Controls
 *   D-pad left/right, trackball x, paddle   turn
 *   D-pad up / down                         thrust / brake (double tap: jump, from echelon 10)
 *   Y / X                                   fire primary / secondary (left / top face button)
 *   B or A (hold)                           shield (bottom / right face button)
 *   R1 / L1                                 cycle primary / secondary gun
 *   Keypad 1-9, 0                           pick primary gun 1-10;  * and # step secondary
 *   Start                                   start, pause;  Select in pause ends the run
 */
#include "apo.h"
#include <stdio.h>

#define APO_MAGIC 0x41503147u /* "AP1G" */
#define BOARD_FILE "apolune1k_gsg_board.txt"
#define ATTRACT_ECHELON 6


static void board_path(const gsg_host *host, char *out, size_t n)
{
    const char *dir = host->data_dir ? host->data_dir : ".";
    snprintf(out, n, "%s/%s", dir, BOARD_FILE);
}

static void board_load(apo_state *s, const gsg_host *host)
{
    char path[512];
    board_path(host, path, sizeof path);
    memset(s->board, 0, sizeof s->board);
    FILE *f = fopen(path, "r");
    if (f) {
        for (int i = 0; i < BOARD_SIZE; i++) {
            char ini[8] = {0};
            int sc, k, e;
            if (fscanf(f, "%3s %d %d %d", ini, &sc, &k, &e) != 4) break;
            memcpy(s->board[i].init, ini, 3);
            s->board[i].score = sc; s->board[i].kills = k; s->board[i].echelon = e;
        }
        fclose(f);
    }
    s->board_loaded = 1;
}

static void board_save(apo_state *s, const gsg_host *host)
{
    char path[512];
    board_path(host, path, sizeof path);
    FILE *f = fopen(path, "w");
    if (!f) { host->log("could not write %s", path); return; }
    for (int i = 0; i < BOARD_SIZE; i++)
        if (s->board[i].score > 0)
            fprintf(f, "%s %d %d %d\n", s->board[i].init, s->board[i].score, s->board[i].kills, s->board[i].echelon);
    fclose(f);
}

static int board_rank(apo_state *s, int score)
{
    if (score <= 0) return -1;
    for (int i = 0; i < BOARD_SIZE; i++)
        if (score > s->board[i].score) return i;
    return -1;
}

static void start_attract(apo_state *s)
{
    s->attract = 1;
    sim_reset(s, ATTRACT_ECHELON);
    s->banner_t = 0;
}

static void enter_title(apo_state *s)
{
    s->mode = MODE_TITLE;
    s->mode_t = 0;
    s->practice_echelon = 0;
    s->practice_digits = 0;
    start_attract(s);
    s->title_biome = (int)(apo_rand(s) % (uint32_t)APO_BIOME_COUNT);
    s->biome = s->title_biome;
}

static void init(const gsg_host *host, void *mem)
{
    apo_state *s = (apo_state *)mem;
    s->magic = APO_MAGIC;
    s->rng = 0x1F2E3D4Cu;
    board_load(s, host);
    enter_title(s);
    host->log("Apolune 1K GSG: Y/X fire, B/A shield, D-pad or paddle to fly, Start to play");
    GSG_WATCH(host, apo_state, mode, GSG_WATCH_I32);
    host->watch("kills", GSG_WATCH_I32, offsetof(apo_state, p) + offsetof(apo_player, kills));
    host->watch("echelon", GSG_WATCH_I32, offsetof(apo_state, p) + offsetof(apo_player, echelon));
    host->watch("score", GSG_WATCH_I32, offsetof(apo_state, p) + offsetof(apo_player, score));
    host->watch("hull", GSG_WATCH_F32, offsetof(apo_state, p) + offsetof(apo_player, hull));
    host->watch("energy", GSG_WATCH_F32, offsetof(apo_state, p) + offsetof(apo_player, energy));
    GSG_WATCH(host, apo_state, rng, GSG_WATCH_HEX32);
}

static void reload(const gsg_host *host, void *mem)
{
    apo_state *s = (apo_state *)mem;
    if (s->magic != APO_MAGIC) init(host, mem);
}

/* ---- screens ------------------------------------------------------------------ */
static void draw_panel(gsgfx *g, int x, int y, int w, int h, uint16_t edge)
{
    gsgfx_rect(g, x, y, w, h, gsg_rgb(4, 6, 14), 215);
    gsgfx_frame(g, x, y, w, h, edge);
}

static void draw_title(apo_state *s, gsgfx *g)
{
    uint16_t accent = rgb565(APO_BIOMES[s->biome].accent);
    gsgfx_rect(g, 0, 0, APO_W, APO_H, gsg_rgb(0, 0, 0), 120);
    float t = s->elapsed;
    /* Logo, with the spore-to-summit ship drawn growing beside it. */
    int lvl = ((int)(t * 1.5f)) % 21;
    draw_player_ship(g, APO_W / 2, 58, -PI_F * 0.5f + sinf(t) * 0.2f, lvl, (1.f + fminf(0.9f, lvl * 0.055f)) * 1.6f, 0, 1, t);
    text_center(g, 86, 3, gsg_rgb(235, 245, 255), "APOLUNE 1K");
    text_center(g, 112, 2, accent, "GSG");
    text_center(g, 134, 1, gsg_rgb(150, 170, 200), "A PROCEDURAL EVOLUTIONARY SHOOT-EM-UP");
    if ((s->mode_t / 30) % 2 == 0) text_center(g, 158, 1, gsg_rgb(255, 255, 255), "PRESS START");
    char buf[64];
    if (s->practice_digits > 0) {
        snprintf(buf, sizeof buf, "PRACTICE FROM ECHELON %d", s->practice_echelon);
        text_center(g, 172, 1, gsg_rgb(255, 200, 120), buf);
    } else text_center(g, 172, 1, gsg_rgb(110, 125, 150), "KEYPAD: TYPE AN ECHELON TO PRACTICE");
    int y = 192;
    text_center(g, y, 1, gsg_rgb(170, 190, 215), "D-PAD/PADDLE FLY   Y X FIRE   B A SHIELD");
    text_center(g, y + 11, 1, gsg_rgb(170, 190, 215), "R1 L1 SWAP GUNS   KEYPAD PICKS A GUN");
    if (s->board[0].score > 0) {
        snprintf(buf, sizeof buf, "BEST %s %d", s->board[0].init, s->board[0].score);
        text_center(g, y + 30, 1, gsg_rgb(255, 220, 100), buf);
    }
    text_center(g, APO_H - 12, 1, gsg_rgb(90, 100, 120), "SELECT: LEADERBOARD");
}

static void draw_results(apo_state *s, gsgfx *g)
{
    apo_player *p = &s->p;
    char buf[64];
    int a = s->dead_t < 150 ? 0 : 255;
    if (!a) return;
    draw_panel(g, 110, 50, 260, 170, rgb565(APO_BIOMES[s->biome].accent));
    text_center(g, 62, 2, gsg_rgb(255, 120, 110), "SHIP LOST");
    snprintf(buf, sizeof buf, "SCORE   %d", p->score); text_shadow(g, 140, 92, 1, gsg_rgb(255, 255, 255), buf);
    snprintf(buf, sizeof buf, "KILLS   %d", p->kills); text_shadow(g, 140, 106, 1, gsg_rgb(220, 230, 250), buf);
    snprintf(buf, sizeof buf, "ECHELON %d %s", p->echelon, APO_TITLES[imin(p->echelon, MAX_ECHELON)]); text_shadow(g, 140, 120, 1, gsg_rgb(220, 230, 250), buf);
    snprintf(buf, sizeof buf, "HULLS   %d", p->shells_lost); text_shadow(g, 140, 134, 1, gsg_rgb(220, 230, 250), buf);
    snprintf(buf, sizeof buf, "COINS   %d", p->coins); text_shadow(g, 140, 148, 1, gsg_rgb(255, 220, 100), buf);
    snprintf(buf, sizeof buf, "TIME    %d:%02d", (int)p->time_alive / 60, (int)p->time_alive % 60); text_shadow(g, 140, 162, 1, gsg_rgb(220, 230, 250), buf);
    if (p->practice) text_center(g, 182, 1, gsg_rgb(150, 160, 180), "PRACTICE RUN: NOT RANKED");
    if ((s->mode_t / 30) % 2 == 0) text_center(g, 200, 1, gsg_rgb(255, 255, 255), "PRESS START");
}

static void draw_initials(apo_state *s, gsgfx *g)
{
    char buf[32];
    draw_panel(g, 120, 70, 240, 120, rgb565(APO_BIOMES[s->biome].accent));
    text_center(g, 82, 1, gsg_rgb(255, 220, 100), "NEW HIGH SCORE");
    snprintf(buf, sizeof buf, "RANK %d   %d", s->board_new_rank + 1, s->p.score);
    text_center(g, 96, 1, gsg_rgb(230, 240, 255), buf);
    for (int i = 0; i < 3; i++) {
        char c[2] = {s->initials[i], 0};
        int x = APO_W / 2 - 40 + i * 30;
        text_shadow(g, x, 120, 3, i == s->initials_pos ? gsg_rgb(255, 255, 255) : gsg_rgb(140, 160, 190), c);
        if (i == s->initials_pos && (s->mode_t / 15) % 2 == 0) gsgfx_rect(g, x, 146, 24, 2, gsg_rgb(255, 255, 255), 255);
    }
    text_center(g, 166, 1, gsg_rgb(150, 170, 200), "UP DOWN LETTER   Y CONFIRM");
}

static void draw_board(apo_state *s, gsgfx *g)
{
    char buf[64];
    gsgfx_rect(g, 0, 0, APO_W, APO_H, gsg_rgb(0, 0, 0), 140);
    draw_panel(g, 80, 24, 320, 222, rgb565(APO_BIOMES[s->biome].accent));
    text_center(g, 34, 2, gsg_rgb(235, 245, 255), "LEADERBOARD");
    text_shadow(g, 96, 58, 1, gsg_rgb(120, 140, 170), "RANK  NAME   SCORE   KILLS  ECH");
    for (int i = 0; i < BOARD_SIZE; i++) {
        apo_entry *e = &s->board[i];
        uint16_t c = i == s->board_new_rank ? gsg_rgb(255, 230, 120) : gsg_rgb(220, 230, 250);
        if (e->score > 0) snprintf(buf, sizeof buf, "%2d    %-3s %8d %7d %4d", i + 1, e->init, e->score, e->kills, e->echelon);
        else snprintf(buf, sizeof buf, "%2d    ---        -       -    -", i + 1);
        text_shadow(g, 96, 74 + i * 15, 1, c, buf);
    }
    text_center(g, 230, 1, gsg_rgb(130, 140, 160), "LOCAL   PRESS START");
}

/* ---- present: 480x270 doubled onto 1024x600, centred, with a lit frame ---------- */
static void present(apo_state *s, const gsg_host *host)
{
    uint16_t *fb = host->fb;
    int pitch = host->pitch;
    float sx = 0, sy = 0;
    if (s->shake > 0.05f) {
        sx = apo_frand(s, -s->shake, s->shake);
        sy = apo_frand(s, -s->shake, s->shake);
    }
    int ox = APO_OX + (int)sx * 2, oy = APO_OY + (int)sy * 2;
    for (int y = 0; y < GSG_SCREEN_H; y++) {
        uint16_t *row = fb + y * pitch;
        for (int x = 0; x < GSG_SCREEN_W; x++) row[x] = 0;
    }
    for (int y = 0; y < APO_H; y++) {
        int dy = oy + y * 2;
        if (dy < 0 || dy + 1 >= GSG_SCREEN_H) continue;
        const uint16_t *src = s->screen + y * APO_W;
        uint16_t *d0 = fb + dy * pitch, *d1 = d0 + pitch;
        for (int x = 0; x < APO_W; x++) {
            int dx = ox + x * 2;
            if (dx < 0 || dx + 1 >= GSG_SCREEN_W) continue;
            uint16_t c = src[x];
            d0[dx] = d0[dx + 1] = d1[dx] = d1[dx + 1] = c;
        }
    }
    uint16_t edge = gsgfx_scale(rgb565(APO_BIOMES[s->biome].accent), 70);
    gsgfx g = gsgfx_from_host(host);
    gsgfx_frame(&g, APO_OX - 3, APO_OY - 3, APO_W * 2 + 6, APO_H * 2 + 6, edge);
}

static void lights(apo_state *s, const gsg_host *host)
{
    apo_player *p = &s->p;
    int play = s->mode == MODE_PLAY;
    int pulse = 128 + (int)(127 * sinf(s->elapsed * 4.f));
    int hit = (int)(p->hit_flash * 600);
    int climb = (int)(s->flash * 255);
    int lo = p->alive && p->hull < p->hull_max * 0.3f;
    #define CL(v) ((uint8_t)((v) < 0 ? 0 : (v) > 255 ? 255 : (v)))
    host->led_set(GSG_LED_DPAD, CL(play ? 180 + climb : 40));
    host->led_set(GSG_LED_ABXY, CL(play ? (lo ? pulse : 180) + hit + climb : 60));
    host->led_set(GSG_LED_SHOULDERS, CL(play && weapon_slots_for(p->ship_level) > 1 ? 140 + climb : 0));
    host->led_set(GSG_LED_KEYPAD, CL(play && weapon_slots_for(p->ship_level) > 2 ? 90 + climb : (s->mode == MODE_TITLE ? 70 : 0)));
    host->led_set(GSG_LED_TRACKBALL, CL(play ? 70 + climb : 0));
    host->led_set(GSG_LED_PADDLE, CL(play ? 70 + climb : 0));
    host->led_set(GSG_LED_START_SELECT, CL(play ? 30 : pulse));
    host->led_set(GSG_LED_COIN, 0);
    #undef CL
}

static void frame(const gsg_host *host, void *mem, const gsg_input *in)
{
    apo_state *s = (apo_state *)mem;
    s->mode_t++;
    uint32_t pr = in->pressed;
    switch (s->mode) {
    case MODE_TITLE:
        sim_step(s, in, host);
        if (!s->p.alive || s->p.echelon > ATTRACT_ECHELON + 3) start_attract(s), s->biome = s->title_biome;
        for (int k = 0; k <= 9; k++)
            if (in->keys_pressed & GSG_KEY(k)) {
                if (s->practice_digits >= 2) s->practice_echelon = 0, s->practice_digits = 0;
                s->practice_echelon = s->practice_echelon * 10 + k;
                if (s->practice_echelon > MAX_ECHELON) s->practice_echelon = MAX_ECHELON;
                s->practice_digits++;
                sfx(s, SFX_MENU, 1.f + k * 0.05f);
            }
        if (in->keys_pressed & (GSG_KEY_STAR | GSG_KEY_POUND)) s->practice_echelon = 0, s->practice_digits = 0;
        if (pr & GSG_BTN_SELECT) { s->mode = MODE_BOARD; s->board_new_rank = -1; s->mode_t = 0; sfx(s, SFX_MENU, 1.f); }
        if (pr & (GSG_BTN_START | GSG_BTN_COIN)) {
            s->attract = 0;
            s->rng ^= (uint32_t)in->frame * 2654435761u;
            sim_reset(s, s->practice_echelon);
            s->mode = MODE_PLAY;
            s->mode_t = 0;
            sfx(s, SFX_ECHELON, 1.f);
        }
        break;
    case MODE_PLAY:
        if (pr & GSG_BTN_START) { s->mode = MODE_PAUSE; sfx(s, SFX_MENU, 0.8f); break; }
        sim_step(s, in, host);
        if (!s->p.alive) { s->mode = MODE_DEAD; s->dead_t = 0; s->mode_t = 0; }
        break;
    case MODE_PAUSE:
        if (pr & GSG_BTN_START) { s->mode = MODE_PLAY; sfx(s, SFX_MENU, 1.f); }
        if (pr & GSG_BTN_SELECT) { s->p.alive = 0; s->mode = MODE_DEAD; s->dead_t = 150; s->mode_t = 0; }
        break;
    case MODE_DEAD:
        s->dead_t++;
        sim_step(s, in, host);
        if (s->dead_t > 170 && (pr & (GSG_BTN_Y | GSG_BTN_X | GSG_BTN_A | GSG_BTN_B | GSG_BTN_START))) {
            int rank = s->p.practice ? -1 : board_rank(s, s->p.score);
            s->board_new_rank = rank;
            s->mode_t = 0;
            if (rank >= 0) {
                s->mode = MODE_INITIALS;
                memcpy(s->initials, "AAA", 4);
                s->initials_pos = 0;
            } else s->mode = MODE_BOARD;
            sfx(s, SFX_MENU, 1.f);
        }
        break;
    case MODE_INITIALS: {
        char *c = &s->initials[s->initials_pos];
        int step = 0;
        if (pr & GSG_BTN_UP) step = 1;
        if (pr & GSG_BTN_DOWN) step = -1;
        if (in->paddle_delta > 1500 || in->trackball_dy < -4) step = 1;
        if (in->paddle_delta < -1500 || in->trackball_dy > 4) step = -1;
        if (step) {
            int v = (*c - 'A' + step + 26) % 26;
            *c = (char)('A' + v);
            sfx(s, SFX_MENU, 1.2f);
        }
        if ((pr & GSG_BTN_LEFT) && s->initials_pos > 0) s->initials_pos--;
        if (pr & (GSG_BTN_RIGHT | GSG_BTN_Y | GSG_BTN_X | GSG_BTN_A | GSG_BTN_B | GSG_BTN_START)) {
            if (s->initials_pos < 2) s->initials_pos++, sfx(s, SFX_MENU, 1.f);
            else {
                int r = s->board_new_rank;
                memmove(&s->board[r + 1], &s->board[r], sizeof(apo_entry) * (BOARD_SIZE - 1 - r));
                memcpy(s->board[r].init, s->initials, 4);
                s->board[r].score = s->p.score;
                s->board[r].kills = s->p.kills;
                s->board[r].echelon = s->p.echelon;
                board_save(s, host);
                s->mode = MODE_BOARD;
                s->mode_t = 0;
                sfx(s, SFX_COIN, 1.f);
            }
        }
        break;
    }
    case MODE_BOARD:
        if (s->mode_t > 20 && (pr & (GSG_BTN_START | GSG_BTN_Y | GSG_BTN_X | GSG_BTN_A | GSG_BTN_B | GSG_BTN_SELECT))) { enter_title(s); sfx(s, SFX_MENU, 0.9f); }
        break;
    }

    gsgfx g = {s->screen, APO_W, APO_H, APO_W};
    float camx = s->p.x - APO_W / 2, camy = s->p.y - APO_H / 2;
    draw_backdrop(s, &g, s->biome, camx, camy);
    draw_world(s, &g);
    switch (s->mode) {
    case MODE_TITLE: draw_title(s, &g); break;
    case MODE_PLAY: draw_hud(s, &g); break;
    case MODE_PAUSE:
        draw_hud(s, &g);
        gsgfx_rect(&g, 0, 0, APO_W, APO_H, gsg_rgb(0, 0, 0), 120);
        text_center(&g, 110, 2, gsg_rgb(255, 255, 255), "PAUSED");
        text_center(&g, 140, 1, gsg_rgb(170, 190, 215), "START RESUME   SELECT END RUN");
        break;
    case MODE_DEAD: draw_hud(s, &g); draw_results(s, &g); break;
    case MODE_INITIALS: draw_initials(s, &g); break;
    case MODE_BOARD: draw_board(s, &g); break;
    }
    present(s, host);
    lights(s, host);
    audio_tick(s, host);
}

static const gsg_cart CART = {
    GSG_API_VERSION, "Apolune 1K GSG", "AGSGE", sizeof(apo_state), init, reload, frame, NULL,
};

GSG_EXPORT const gsg_cart *gsg_cart_entry(void) { return &CART; }
