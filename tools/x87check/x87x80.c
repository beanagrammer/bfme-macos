/* x87x80 -- read x87's transcendental results at full 64-bit mantissa width.
 *
 * Every other harness here stores to a double, so x87's internal answer is seen
 * only through a 53-bit rounding. That is enough to tell that FSIN disagrees on
 * about 1 input in 10000, and useless for working out why: the disagreements
 * are all near a rounding midpoint, so the 53-bit view hides the actual error.
 *
 * This runs with the precision control at 64 bits and stores with fstpt, so the
 * full mantissa comes out. Feed it "<op> <hex-double>" lines; it prints the
 * 80-bit result as sign/exponent and the 64-bit mantissa.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned long long u64;
static double bits_to_double(u64 u) { double d; memcpy(&d, &u, 8); return d; }

int main(int argc, char **argv) {
    FILE *in = (argc > 1 && strcmp(argv[1], "-")) ? fopen(argv[1], "r") : stdin;
    if (in == NULL) { fprintf(stderr, "x87x80: cannot open %s\n", argv[1]); return 2; }
    unsigned short cw = 0x037F;  /* PC = 11 (64-bit), round to nearest */
    __asm__ volatile("fldcw %0" :: "m"(cw));

    char line[256], op[32], a[32];
    long done = 0;
    while (fgets(line, sizeof line, in) != NULL) {
        if (sscanf(line, "%31s %31s", op, a) < 2) { continue; }
        double x = bits_to_double(strtoull(a, NULL, 16));
        unsigned char t[10];
        if (strcmp(op, "fsin") == 0) {
            __asm__ volatile("fldl %1\n\t" "fsin\n\t" "fstpt %0" : "=m"(t) : "m"(x) : "st");
        } else if (strcmp(op, "fcos") == 0) {
            __asm__ volatile("fldl %1\n\t" "fcos\n\t" "fstpt %0" : "=m"(t) : "m"(x) : "st");
        } else {
            continue;
        }
        u64 mant = 0;
        for (int i = 7; i >= 0; i--) { mant = (mant << 8) | t[i]; }
        unsigned se = (unsigned)t[8] | ((unsigned)t[9] << 8);
        printf("%s %s %04X %016llX\n", op, a, se, mant);
        done++;
    }
    fflush(stdout);
    fprintf(stderr, "x87x80: %ld cases\n", done);
    return done > 0 ? 0 : 3;
}
