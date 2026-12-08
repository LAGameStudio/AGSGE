/* mygame.c - starter cart. Rename freely; keep gsg_cart_entry exported.
 *
 * Rules that keep rewind, replay and hot reload working:
 *   - all mutable data lives in `game`, never in globals or statics
 *   - no pointers inside `game`; use indices
 *   - time comes from in->frame, randomness from game.rng
 */
#include <gsg/gfx.h>

#define MAX_DOTS 64

typedef struct {
    float x, y;
    int alive;
} dot;

typedef struct game {
    uint32_t rng;
    int32_t score;
    float player_x, player_y;
    dot dots[MAX_DOTS];
} game;

static uint32_t next_rand(game *g)
{
    g->rng = g->rng * 1664525u + 1013904223u;
    return g->rng >> 8;
}

static void watches(const gsg_host *h)
{
    GSG_WATCH(h, game, score, GSG_WATCH_I32);
    GSG_WATCH(h, game, player_x, GSG_WATCH_F32);
    GSG_WATCH(h, game, player_y, GSG_WATCH_F32);
}

static void init(const gsg_host *h, void *mem)
{
    game *g = (game *)mem;
    g->rng = 12345;
    g->player_x = GSG_SCREEN_W / 2;
    g->player_y = GSG_SCREEN_H / 2;
    for (int i = 0; i < MAX_DOTS; i++) {
        g->dots[i].x = (float)(next_rand(g) % GSG_SCREEN_W);
        g->dots[i].y = (float)(next_rand(g) % GSG_SCREEN_H);
        g->dots[i].alive = 1;
    }
    h->led_set(GSG_LED_DPAD, 255);
    h->led_set(GSG_LED_TRACKBALL, 255);
    watches(h);
}

static void reload(const gsg_host *h, void *mem)
{
    (void)mem;
    watches(h);   /* hot reload clears watches */
}

static void frame(const gsg_host *h, void *mem, const gsg_input *in)
{
    game *g = (game *)mem;

    /* Input: D-pad and trackball both move the player. */
    if (in->held & GSG_BTN_LEFT) g->player_x -= 5;
    if (in->held & GSG_BTN_RIGHT) g->player_x += 5;
    if (in->held & GSG_BTN_UP) g->player_y -= 5;
    if (in->held & GSG_BTN_DOWN) g->player_y += 5;
    g->player_x += in->trackball_dx;
    g->player_y += in->trackball_dy;

    /* Update: collect dots. */
    for (int i = 0; i < MAX_DOTS; i++) {
        dot *d = &g->dots[i];
        float dx = d->x - g->player_x, dy = d->y - g->player_y;
        if (d->alive && dx * dx + dy * dy < 24 * 24) {
            d->alive = 0;
            g->score++;
            h->log("collected dot %d, score %d", i, g->score);
        }
    }

    /* Draw: always draw a whole frame. */
    gsgfx fx = gsgfx_from_host(h);
    gsgfx_clear(&fx, gsg_rgb(8, 10, 24));
    for (int i = 0; i < MAX_DOTS; i++)
        if (g->dots[i].alive) gsgfx_disc(&fx, (int)g->dots[i].x, (int)g->dots[i].y, 5, gsg_rgb(255, 210, 80), 255);
    gsgfx_glow(&fx, (int)g->player_x, (int)g->player_y, 40, gsg_rgb(40, 120, 255));
    gsgfx_disc(&fx, (int)g->player_x, (int)g->player_y, 12, gsg_rgb(220, 240, 255), 255);
    gsgfx_textf(&fx, 20, 20, 3, gsg_rgb(255, 255, 255), "SCORE %d", g->score);
}

static const gsg_cart cart = {
    GSG_API_VERSION, "My Game", "me", sizeof(game), init, reload, frame, NULL,
};

GSG_EXPORT const gsg_cart *gsg_cart_entry(void) { return &cart; }
