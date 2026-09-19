/* x87f80 -- does an 80-bit value survive a round trip through the JIT?
 *
 * x87sidecar stores every x87 register as a double. A value loaded with
 * "fld tbyte" carries a 64-bit mantissa, so eleven bits are dropped the moment
 * it lands in a register, and storing it back writes zeros in their place.
 * Rosetta keeps the full value. BFME translates 516 fld and 471 fstp sites
 * with 80-bit operands, so if this round trip loses bits, that is a divergence
 * at every one of them.
 *
 * Prints "<op> <input-bits> <result-bits>" like the other harnesses, using the
 * low 64 bits of the mantissa so x87diff.py can compare runs.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned long long u64;

static u64 g_state = 0x2545F4914F6CDD1DULL;
static u64 double_to_bits(double d) { u64 u; memcpy(&u, &d, 8); return u; }

static u64 rnd(void) {
    g_state ^= g_state >> 12;
    g_state ^= g_state << 25;
    g_state ^= g_state >> 27;
    return g_state * 0x2545F4914F6CDD1DULL;
}

int main(int argc, char **argv) {
    long n = (argc > 1) ? atol(argv[1]) : 4000;
    unsigned short cw = 0x027F;
    __asm__ volatile("fldcw %0" :: "m"(cw));

    for (long i = 0; i < n; i++) {
        unsigned char src[10], dst[10];
        /* a normal float80: mantissa with the explicit integer bit set, a
           middling exponent, so nothing is denormal or infinite */
        u64 mant = rnd() | 0x8000000000000000ULL;
        unsigned short se = 0x3FFF + (unsigned short)(rnd() % 64) - 32;
        memcpy(src, &mant, 8);
        memcpy(src + 8, &se, 2);
        memset(dst, 0, sizeof dst);
        __asm__ volatile("fldt %1\n\t" "fstpt %0" : "=m"(dst) : "m"(src) : "st");
        u64 out;
        unsigned short ose;
        memcpy(&out, dst, 8);
        memcpy(&ose, dst + 8, 2);
        printf("f80trip %016llX %016llX\n", mant, out);
        (void)ose;
    }

    /* And one that actually computes, since a bare load/store might be
       special-cased: multiply two 80-bit values and store 80-bit. */
    for (long i = 0; i < n; i++) {
        unsigned char a[10], b[10], dst[10];
        u64 ma = rnd() | 0x8000000000000000ULL, mb = rnd() | 0x8000000000000000ULL;
        unsigned short sa = 0x3FFF, sb = 0x3FFF;
        memcpy(a, &ma, 8); memcpy(a + 8, &sa, 2);
        memcpy(b, &mb, 8); memcpy(b + 8, &sb, 2);
        memset(dst, 0, sizeof dst);
        __asm__ volatile("fldt %1\n\t" "fldt %2\n\t" "fmulp %%st,%%st(1)\n\t" "fstpt %0"
                         : "=m"(dst) : "m"(a), "m"(b) : "st");
        u64 out;
        memcpy(&out, dst, 8);
        printf("f80mul %016llX %016llX\n", ma ^ mb, out);
    }

    /* Arithmetic with an 80-bit MEMORY operand, which is what the game's
       tally actually shows (fmul [80-bit] 228, fadd [80-bit] 174). This is a
       different path from register-to-register arithmetic on values that were
       loaded at 80 bits, and a much more contained one. */
    for (long i = 0; i < n; i++) {
        unsigned char b[10];
        double a = 1.0 + (double)(rnd() % 1000) / 997.0, r;
        u64 mb = rnd() | 0x8000000000000000ULL;
        unsigned short sb = 0x3FFF;
        memcpy(b, &mb, 8); memcpy(b + 8, &sb, 2);
        __asm__ volatile("fldl %1\n\t" "fldt %2\n\t" "fmulp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a), "m"(b) : "st");
        printf("f80memmul %016llX %016llX\n", mb, double_to_bits(r));
    }
    for (long i = 0; i < n; i++) {
        unsigned char b[10];
        double a = 1.0 + (double)(rnd() % 1000) / 997.0, r;
        u64 mb = rnd() | 0x8000000000000000ULL;
        unsigned short sb = 0x3FFF;
        memcpy(b, &mb, 8); memcpy(b + 8, &sb, 2);
        __asm__ volatile("fldl %1\n\t" "fldt %2\n\t" "faddp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a), "m"(b) : "st");
        printf("f80memadd %016llX %016llX\n", mb, double_to_bits(r));
    }
    fflush(stdout);
    return 0;
}
