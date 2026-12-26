// card_tile folder [x y out.tile]: lists the maps in a folder, or reads one tile as the gauge does.
// Prints the named roads of the tile.
#include <stdio.h>
#include <stdlib.h>
#include "card.h"

int main(int argc, char **argv)
{
    if (argc != 2 && argc != 5) return fprintf(stderr, "card_tile folder [x y out.tile]\n"), 2;
    int maps = card_open(argv[1]);
    if (argc == 2) return printf("%d maps\n", maps), maps == 0;
    size_t tile, names;
    uint8_t *data = card_read(atoi(argv[2]), atoi(argv[3]), &tile, &names);
    if (!data) return puts("not on the card"), 1;
    FILE *f = fopen(argv[4], "wb");
    if (!f || fwrite(data, 1, tile, f) != tile || fclose(f)) return perror(argv[4]), 1;
    int roads = 0;
    for (const uint8_t *p = data + tile, *end = p + names; p < end; roads++) {
        #define VARINT(v) do { v = 0; int s = 0; do v |= (unsigned)(*p & 127) << s, s += 7; while (*p++ & 128); } while (0)
        unsigned parts, points, skip;
        printf("%.*s\n", *p, p + 1);
        p += 1 + *p;
        VARINT(parts);
        while (parts--) {
            VARINT(points);
            for (points *= 2; points--;) VARINT(skip);
        }
        (void)skip;
    }
    printf("%zu bytes, %d named roads\n", tile, roads);
}
