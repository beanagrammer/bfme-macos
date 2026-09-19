/* x87replay -- run a chosen list of x87 transcendental cases, not random ones.
 *
 *   x87replay.exe cases.txt > results.txt
 *
 * Each input line is "<op> <hex-operand> [<hex-operand>]"; anything else is
 * ignored. Output is the same line with the result appended, so it feeds
 * x87diff.py unchanged.
 *
 * x87diff.exe answers "how often do we disagree over a plausible spread of
 * inputs". This answers "what does x87 do for exactly these inputs", which is
 * what you need both to probe near-tie behaviour and to replay the operands a
 * real game session produced.
 *
 * The control word is 0x027F throughout, matching x87diff.exe and a Windows
 * process.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned long long u64;

static double bits_to_double(u64 u) { double d; memcpy(&d, &u, 8); return d; }
static u64 double_to_bits(double d) { u64 u; memcpy(&u, &d, 8); return u; }

int main(int argc, char **argv) {
    FILE *in = stdin;
    if (argc > 1 && strcmp(argv[1], "-") != 0) {
        in = fopen(argv[1], "r");
        if (in == NULL) { fprintf(stderr, "x87replay: cannot open %s\n", argv[1]); return 2; }
    }
    unsigned short cw = 0x027F;
    __asm__ volatile("fldcw %0" :: "m"(cw));

    char line[256], op[32], a[32], b[32];
    long done = 0, skipped = 0;
    while (fgets(line, sizeof line, in) != NULL) {
        int nf = sscanf(line, "%31s %31s %31s", op, a, b);
        if (nf < 2) { continue; }
        double x = bits_to_double(strtoull(a, NULL, 16)), r;
        double y = (nf >= 3) ? bits_to_double(strtoull(b, NULL, 16)) : 0.0;

        if (nf == 2 && strcmp(op, "fsin") == 0) {
            __asm__ volatile("fldl %1\n\t" "fsin\n\t" "fstpl %0" : "=m"(r) : "m"(x) : "st");
        } else if (nf == 2 && strcmp(op, "fcos") == 0) {
            __asm__ volatile("fldl %1\n\t" "fcos\n\t" "fstpl %0" : "=m"(r) : "m"(x) : "st");
        } else if (nf == 2 && strcmp(op, "fsqrt") == 0) {
            __asm__ volatile("fldl %1\n\t" "fsqrt\n\t" "fstpl %0" : "=m"(r) : "m"(x) : "st");
        } else if (nf == 2 && strcmp(op, "f2xm1") == 0) {
            __asm__ volatile("fldl %1\n\t" "f2xm1\n\t" "fstpl %0" : "=m"(r) : "m"(x) : "st");
        } else if (nf == 2 && strcmp(op, "fldpi") == 0) {
            __asm__ volatile("fldpi\n\t" "fstpl %0" : "=m"(r) :: "st");
        } else if (nf >= 3 && strcmp(op, "fpatan") == 0) {
            /* ST(1)=x operand printed first, matching x87diff.exe: atan2(a, b). */
            __asm__ volatile("fldl %1\n\t" "fldl %2\n\t" "fpatan\n\t" "fstpl %0"
                             : "=m"(r) : "m"(x), "m"(y) : "st");
        } else if (nf >= 3 && strcmp(op, "fyl2xp1") == 0) {
            __asm__ volatile("fldl %1\n\t" "fldl %2\n\t" "fyl2xp1\n\t" "fstpl %0"
                             : "=m"(r) : "m"(x), "m"(y) : "st");
        } else if (nf >= 3 && strcmp(op, "fyl2x") == 0) {
            __asm__ volatile("fldl %1\n\t" "fldl %2\n\t" "fyl2x\n\t" "fstpl %0"
                             : "=m"(r) : "m"(x), "m"(y) : "st");
        } else {
            skipped++;
            continue;
        }

        if (nf >= 3) {
            printf("%s %016llX %016llX %016llX\n", op, double_to_bits(x), double_to_bits(y),
                   double_to_bits(r));
        } else {
            printf("%s %016llX %016llX\n", op, double_to_bits(x), double_to_bits(r));
        }
        done++;
    }
    fflush(stdout);
    /* Loudly, on stderr, so a silently empty run cannot be mistaken for a pass. */
    fprintf(stderr, "x87replay: %ld cases run, %ld lines unrecognised\n", done, skipped);
    return done > 0 ? 0 : 3;
}
