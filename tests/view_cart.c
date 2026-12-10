/* view_cart.c - test cart for gsg_host::set_view: draws a 240x135 view with a
 * red top-left pixel block and a green bottom-right one. Host should show it at
 * 4x (960x540) centred on 1024x600. */
#include "gsg/gsg.h"

typedef struct { int view_ok; } view_state;

static void init(const gsg_host *host, void *state)
{
    view_state *s = (view_state *)state;
    s->view_ok = host->set_view ? host->set_view(240, 135) : 0;
}

static void frame(const gsg_host *host, void *state, const gsg_input *in)
{
    view_state *s = (view_state *)state;
    (void)in;
    int w = s->view_ok ? 240 : GSG_SCREEN_W, h = s->view_ok ? 135 : GSG_SCREEN_H;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint16_t c = gsg_rgb(0, 0, 80);
            if (x < 2 && y < 2) c = gsg_rgb(255, 0, 0);
            if (x >= w - 2 && y >= h - 2) c = gsg_rgb(0, 255, 0);
            host->fb[y * host->pitch + x] = c;
        }
    static int16_t silence[GSG_AUDIO_FRAMES_PER_TICK * 2];
    host->audio_push(silence, GSG_AUDIO_FRAMES_PER_TICK);
}

static const gsg_cart cart = {GSG_API_VERSION, "View test", "AGSGE", sizeof(view_state), init, 0, frame, 0};
GSG_EXPORT const gsg_cart *gsg_cart_entry(void) { return &cart; }
