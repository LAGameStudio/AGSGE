/* spinner_abs_decode.c - decode a real key mode 12 spinner capture.
 *
 * Every ABS_Z step on hardware is +1 or -1 and the value wraps 80 <-> 0, so
 * decoding with GSG_SPINNER_ABS_POSITIONS must yield only single detents.
 * Decoding with the kernel's advertised 0..255 range would turn each wrap
 * into an 80-detent jump. */
#include <stdio.h>
#include <stdlib.h>
#include <gsg/gsg.h>

#include "../examples/inputlab/il_direct.h"

int main(int argc, char **argv)
{
    FILE *f = argc > 1 ? fopen(argv[1], "r") : NULL;
    if (!f) { fprintf(stderr, "usage: spinner_abs_decode CAPTURE\n"); return 2; }
    char line[256];
    int last = -1, n = 0, up = 0, down = 0, bad = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        int v = atoi(line);
        if (last >= 0) {
            int d = il_wrap_delta(v, last, GSG_SPINNER_ABS_POSITIONS);
            if (d == 1) up++;
            else if (d == -1) down++;
            else bad++;
        }
        last = v;
        n++;
    }
    fclose(f);
    printf("%d samples: %d detents up, %d down, %d not single\n", n, up, down, bad);
    return n > 1000 && bad == 0 && up > 600 && down > 600 ? 0 : 1;
}
