/* ledmap.h - SmartGlow light table shared by gsgrun (device) and gsgsim.
 *
 * Carts set logical lights (enum gsg_led). The Go exposes physical LEDs as
 * /sys/class/leds/key_ledN/brightness, and which N sits under which control
 * is not published. gsg-leds.txt, beside each cart, maps one to the other:
 *
 *     <light> <sysfs led name>        e.g.  keypad key_led11
 *
 * Both hosts parse it with gsg_ledmap_parse_line() so the simulator's Go view
 * shows exactly what gsgrun will write.
 *
 * Correcting the hardware facts: when an owner confirms which control a
 * key_ledN lights (gsgrun --probe, then Input Lab's Lights page), add a row
 * to GSG_LEDMAP_KNOWN below. Rows there are shown as verified in gsgsim; every
 * other line of gsg-leds.txt is treated as the user's unverified claim. */
#ifndef GSG_LEDMAP_H
#define GSG_LEDMAP_H

#include <stdio.h>
#include <string.h>

#include "gsg/gsg.h"

/* Light names as written in gsg-leds.txt, indexed by enum gsg_led. */
static const char *const GSG_LEDMAP_NAMES[GSG_LED_COUNT] = {
    "dpad", "abxy", "shoulders", "keypad", "trackball", "paddle", "start_select", "coin"};

/* The trackball ring LED also gates the internal USB trackball's power:
 * writing 0 disconnects the trackball. gsgrun writes 1 instead of 0 here and
 * powers the ring at GSG_LEDMAP_TRACKBALL_BOOT if it starts at 0. */
#define GSG_LEDMAP_TRACKBALL_SYSFS "key_led13"
#define GSG_LEDMAP_TRACKBALL_FLOOR 1
#define GSG_LEDMAP_TRACKBALL_BOOT 60

/* Physical LEDs confirmed on real hardware. */
typedef struct gsg_ledmap_known {
    const char *sysfs;   /* name under /sys/class/leds */
    int light;           /* enum gsg_led it sits under */
    const char *source;  /* who confirmed it          */
} gsg_ledmap_known;

static const gsg_ledmap_known GSG_LEDMAP_KNOWN[] = {
    {GSG_LEDMAP_TRACKBALL_SYSFS, GSG_LED_TRACKBALL, "PR 4, jameeldebeer, 2026-12-08"},
};
#define GSG_LEDMAP_KNOWN_COUNT ((int)(sizeof GSG_LEDMAP_KNOWN / sizeof GSG_LEDMAP_KNOWN[0]))

/* Returns the gsg_led a verified physical LED sits under, or -1 if unconfirmed. */
static inline int gsg_ledmap_known_light(const char *sysfs)
{
    for (int i = 0; i < GSG_LEDMAP_KNOWN_COUNT; i++)
        if (strcmp(GSG_LEDMAP_KNOWN[i].sysfs, sysfs) == 0) return GSG_LEDMAP_KNOWN[i].light;
    return -1;
}

static inline int gsg_ledmap_light_id(const char *name)
{
    for (int i = 0; i < GSG_LED_COUNT; i++)
        if (strcmp(GSG_LEDMAP_NAMES[i], name) == 0) return i;
    return -1;
}

/* Parse one line of gsg-leds.txt. Returns 1 and fills *light and sysfs
 * (NUL-terminated, at most sysfs_size-1 chars) for a mapping line; 0 for a
 * comment, blank line or unknown light name. */
static inline int gsg_ledmap_parse_line(const char *line, int *light, char *sysfs, size_t sysfs_size)
{
    char a[64], b[128];
    if (line[0] == '#' || sscanf(line, "%63s %127s", a, b) != 2 || a[0] == '#') return 0;
    int id = gsg_ledmap_light_id(a);
    if (id < 0 || sysfs_size == 0) return 0;
    size_t n = strlen(b);
    if (n >= sysfs_size) n = sysfs_size - 1;
    memcpy(sysfs, b, n);
    sysfs[n] = '\0';
    *light = id;
    return 1;
}

/* Brightness gsgrun actually writes for a requested value. */
static inline unsigned gsg_ledmap_write_value(const char *sysfs, unsigned value, int trackball_powered)
{
    if (!value && trackball_powered && strcmp(sysfs, GSG_LEDMAP_TRACKBALL_SYSFS) == 0)
        return GSG_LEDMAP_TRACKBALL_FLOOR;   /* dim the ring without disconnecting the trackball */
    return value;
}

#endif /* GSG_LEDMAP_H */
