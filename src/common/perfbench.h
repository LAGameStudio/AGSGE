/* perfbench.h - one fixed workload timed on the desktop and on the Go.
 *
 * gsgsim cannot run ARM code at ARM speed, so it scales: it times
 * gsg_perfbench_run() on the desktop, and the throttle profile
 * (tools/gsg-perf.txt) says how long the same workload takes on a
 * GameStation Go. Their ratio converts the host time of every cart frame
 * into an estimated device time.
 *
 * The workload looks like a software-rendered cart frame: a full 1024x600
 * RGB565 clear, alpha-blended sprites, branchy integer entity logic and
 * float vector math. gsgrun --bench runs the very same code on the device and
 * prints the profile lines to paste, which turns the estimate into a
 * measurement.
 *
 * Changing this workload invalidates every measured bench_us value: bump
 * GSG_PERFBENCH_VERSION when you do, and profiles with another version are
 * ignored. Shared by gsgsim (C++) and gsgrun (C99); no libm. */
#ifndef GSG_PERFBENCH_H
#define GSG_PERFBENCH_H

#include <stdint.h>
#include <string.h>

#include "gsg/gsg.h"

#define GSG_PERFBENCH_VERSION 1
#define GSG_PERFBENCH_SPRITES 160
#define GSG_PERFBENCH_ENTITIES 256
#define GSG_PERFBENCH_TICKS 24

typedef struct gsg_perfbench_entity {
    int32_t x, y, vx, vy;
    float fx, fy, fvx, fvy;
} gsg_perfbench_entity;

static inline uint32_t gsg_perfbench_rand(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}

/* fb: GSG_SCREEN_W * GSG_SCREEN_H pixels. ents: GSG_PERFBENCH_ENTITIES.
 * Returns a checksum so no compiler can drop the work. */
static inline uint32_t gsg_perfbench_run(uint16_t *fb, gsg_perfbench_entity *ents)
{
    uint32_t seed = 0x9E3779B9u, sum = 0;
    int i, j, x, y, t;

    /* 1. Clear to a vertical gradient: 1.2 MB of stores. */
    for (y = 0; y < GSG_SCREEN_H; y++) {
        uint16_t c = gsg_rgb((uint8_t)(y >> 2), (uint8_t)(y >> 3), (uint8_t)(64 + (y >> 3)));
        uint16_t *row = fb + (size_t)y * GSG_SCREEN_W;
        for (x = 0; x < GSG_SCREEN_W; x++) row[x] = c;
    }

    /* 2. Alpha-blended 32x32 sprites: read-modify-write per pixel. */
    for (i = 0; i < GSG_PERFBENCH_SPRITES; i++) {
        int sx = (int)(gsg_perfbench_rand(&seed) % (GSG_SCREEN_W - 32));
        int sy = (int)(gsg_perfbench_rand(&seed) % (GSG_SCREEN_H - 32));
        uint32_t a = 64 + (gsg_perfbench_rand(&seed) & 127);
        uint32_t sr = gsg_perfbench_rand(&seed) & 31, sg = gsg_perfbench_rand(&seed) & 63, sb = i & 31;
        for (y = 0; y < 32; y++) {
            uint16_t *row = fb + (size_t)(sy + y) * GSG_SCREEN_W + sx;
            for (x = 0; x < 32; x++) {
                uint32_t d = row[x];
                uint32_t dr = d >> 11, dg = (d >> 5) & 63, db = d & 31;
                uint32_t aa = (x ^ y) & 1 ? a : a >> 1;   /* dither: data-dependent work */
                dr += ((sr - dr) * aa) >> 8;
                dg += ((sg - dg) * aa) >> 8;
                db += ((sb - db) * aa) >> 8;
                row[x] = (uint16_t)((dr << 11) | ((dg & 63) << 5) | (db & 31));
            }
        }
    }

    /* 3. Entity logic: integer movement, wall bounces, pairwise box tests. */
    for (i = 0; i < GSG_PERFBENCH_ENTITIES; i++) {
        gsg_perfbench_entity *e = &ents[i];
        e->x = (int32_t)(gsg_perfbench_rand(&seed) % (GSG_SCREEN_W << 8));
        e->y = (int32_t)(gsg_perfbench_rand(&seed) % (GSG_SCREEN_H << 8));
        e->vx = (int32_t)(gsg_perfbench_rand(&seed) & 1023) - 512;
        e->vy = (int32_t)(gsg_perfbench_rand(&seed) & 1023) - 512;
        e->fx = (float)(e->x >> 8);
        e->fy = (float)(e->y >> 8);
        e->fvx = e->fvy = 0.f;
    }
    for (t = 0; t < GSG_PERFBENCH_TICKS; t++) {
        for (i = 0; i < GSG_PERFBENCH_ENTITIES; i++) {
            gsg_perfbench_entity *e = &ents[i];
            e->x += e->vx;
            e->y += e->vy;
            if (e->x < 0 || e->x >= (GSG_SCREEN_W << 8)) { e->vx = -e->vx; e->x += 2 * e->vx; }
            if (e->y < 0 || e->y >= (GSG_SCREEN_H << 8)) { e->vy = -e->vy; e->y += 2 * e->vy; }
        }
        for (i = 0; i < GSG_PERFBENCH_ENTITIES; i += 4)
            for (j = i + 1; j < GSG_PERFBENCH_ENTITIES; j++) {
                int32_t dx = ents[i].x - ents[j].x, dy = ents[i].y - ents[j].y;
                if (dx < 0) dx = -dx;
                if (dy < 0) dy = -dy;
                if (dx < (12 << 8) && dy < (12 << 8)) { sum += (uint32_t)j; ents[j].vx = -ents[j].vx; }
            }

        /* 4. Float steering: seek toward a moving target, damped. */
        {
            float tx = (float)(t * 37 % GSG_SCREEN_W), ty = (float)(t * 23 % GSG_SCREEN_H);
            for (i = 0; i < GSG_PERFBENCH_ENTITIES; i++) {
                gsg_perfbench_entity *e = &ents[i];
                float dx = tx - e->fx, dy = ty - e->fy;
                float d2 = dx * dx + dy * dy + 1.f;
                float inv = 1.f / d2;
                e->fvx = e->fvx * 0.96f + dx * inv * 40.f;
                e->fvy = e->fvy * 0.96f + dy * inv * 40.f;
                e->fx += e->fvx;
                e->fy += e->fvy;
            }
        }
    }
    for (i = 0; i < GSG_PERFBENCH_ENTITIES; i++)
        sum += (uint32_t)ents[i].x ^ (uint32_t)ents[i].y ^ (uint32_t)(int32_t)(ents[i].fx * 16.f);
    for (i = 0; i < GSG_SCREEN_W * GSG_SCREEN_H; i += 4099) sum = sum * 31u + fb[i];
    return sum;
}

#endif /* GSG_PERFBENCH_H */
