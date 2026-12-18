/* quit_cart.c - test cart for gsg_host::request_quit and set_home_quit: takes
 * HOME over in init() and asks to quit on frame 30. Host should stop there. */
#include "gsg/gsg.h"

typedef struct { int frames; } quit_state;

static void init(const gsg_host *host, void *state)
{
    (void)state;
    if (host->set_home_quit) host->set_home_quit(0);
}

static void frame(const gsg_host *host, void *state, const gsg_input *in)
{
    quit_state *s = (quit_state *)state;
    (void)in;
    static int16_t silence[GSG_AUDIO_FRAMES_PER_TICK * 2];
    host->audio_push(silence, GSG_AUDIO_FRAMES_PER_TICK);
    if (++s->frames == 30 && host->request_quit) host->request_quit();
}

static const gsg_cart cart = {GSG_API_VERSION, "Quit test", "AGSGE", sizeof(quit_state), init, 0, frame, 0};
GSG_EXPORT const gsg_cart *gsg_cart_entry(void) { return &cart; }
