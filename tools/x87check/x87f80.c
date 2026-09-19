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

    /* The sections above only ever use a positive value at one exponent, which
       is the easy part of the domain: no sign to carry onto the low half, no
       exponent small enough for the low half's scale to go denormal, and never
       the all-ones mantissa where rounding the high half carries out of the
       top and the split's shift has to become twelve. Each of those was a
       place the first version of this got a plausible wrong answer, so sweep
       them deliberately, across all six popping forms. */
    {
        static const char *names[6] = {"m80add", "m80sub", "m80subr",
                                       "m80mul", "m80div", "m80divr"};
        for (long i = 0; i < n * 6; i++) {
            unsigned char b[10];
            int form = (int)(i % 6);
            double a, r = 0.0;
            u64 mb;
            unsigned short sb;
            u64 pick = rnd();

            /* a spread of magnitudes, both signs, and a zero */
            a = (double)(long long)(rnd() >> 11) / 2251799813685248.0;
            a = a * (double)(1 << (int)(rnd() % 20)) - (double)(1 << (int)(rnd() % 20));
            if ((pick & 0x3F) == 0) a = 0.0;

            mb = rnd() | 0x8000000000000000ULL;
            /* every eighth operand gets an all-ones low half, which is what
               makes the high half round up and carry */
            if ((pick & 7) == 0) mb |= 0x7FFULL;
            if ((pick & 7) == 1) mb = 0xFFFFFFFFFFFFFFFFULL;
            sb = (unsigned short)(0x3FFF + (int)(rnd() % 4000) - 2000);
            if ((pick & 0x1F) == 0) sb = (unsigned short)(rnd() % 32767); /* far tails */
            if (rnd() & 1) sb |= 0x8000;                                  /* negative */
            memcpy(b, &mb, 8); memcpy(b + 8, &sb, 2);

            switch (form) {
            case 0: __asm__ volatile("fldl %1\n\t" "fldt %2\n\t" "faddp %%st,%%st(1)\n\t" "fstpl %0"
                                     : "=m"(r) : "m"(a), "m"(b) : "st"); break;
            case 1: __asm__ volatile("fldl %1\n\t" "fldt %2\n\t" "fsubp %%st,%%st(1)\n\t" "fstpl %0"
                                     : "=m"(r) : "m"(a), "m"(b) : "st"); break;
            case 2: __asm__ volatile("fldl %1\n\t" "fldt %2\n\t" "fsubrp %%st,%%st(1)\n\t" "fstpl %0"
                                     : "=m"(r) : "m"(a), "m"(b) : "st"); break;
            case 3: __asm__ volatile("fldl %1\n\t" "fldt %2\n\t" "fmulp %%st,%%st(1)\n\t" "fstpl %0"
                                     : "=m"(r) : "m"(a), "m"(b) : "st"); break;
            case 4: __asm__ volatile("fldl %1\n\t" "fldt %2\n\t" "fdivp %%st,%%st(1)\n\t" "fstpl %0"
                                     : "=m"(r) : "m"(a), "m"(b) : "st"); break;
            default: __asm__ volatile("fldl %1\n\t" "fldt %2\n\t" "fdivrp %%st,%%st(1)\n\t" "fstpl %0"
                                     : "=m"(r) : "m"(a), "m"(b) : "st"); break;
            }
            printf("%s %016llX%04X_%016llX %016llX\n", names[form], mb, sb,
                   double_to_bits(a), double_to_bits(r));
        }
    }

    /* Both operands 80-bit, which is the shape where the loaded value that
       ends up in ST(1) also has to keep its low bits. */
    for (long i = 0; i < n * 3; i++) {
        unsigned char x[10], y[10];
        double r = 0.0;
        u64 mx = rnd() | 0x8000000000000000ULL, my = rnd() | 0x8000000000000000ULL;
        /* Exponents are held inside [15361, 17406], the range where the value
           fits a normal double at all. Outside it the register file is
           double[8] and cannot hold the operand however it is loaded, so a
           divergence there says nothing about this code. */
        unsigned short sx = (unsigned short)(15361 + (int)(rnd() % 2046));
        unsigned short sy = (unsigned short)(15361 + (int)(rnd() % 2046));
        if ((rnd() & 7) == 0) mx |= 0x7FFULL;
        if ((rnd() & 7) == 1) my = 0xFFFFFFFFFFFFFFFFULL;
        if (rnd() & 1) sx |= 0x8000;
        if (rnd() & 1) sy |= 0x8000;
        memcpy(x, &mx, 8); memcpy(x + 8, &sx, 2);
        memcpy(y, &my, 8); memcpy(y + 8, &sy, 2);
        switch (i % 3) {
        case 0: __asm__ volatile("fldt %1\n\t" "fldt %2\n\t" "faddp %%st,%%st(1)\n\t" "fstpl %0"
                                 : "=m"(r) : "m"(x), "m"(y) : "st"); break;
        case 1: __asm__ volatile("fldt %1\n\t" "fldt %2\n\t" "fsubp %%st,%%st(1)\n\t" "fstpl %0"
                                 : "=m"(r) : "m"(x), "m"(y) : "st"); break;
        default: __asm__ volatile("fldt %1\n\t" "fldt %2\n\t" "fmulp %%st,%%st(1)\n\t" "fstpl %0"
                                 : "=m"(r) : "m"(x), "m"(y) : "st"); break;
        }
        printf("m80both%d %016llX%04X_%016llX%04X %016llX\n", (int)(i % 3), mx, sx, my, sy,
               double_to_bits(r));
    }

    /* And with an FWAIT wedged between the load and its consumer, the way the
       game's own code has it. */
    for (long i = 0; i < n; i++) {
        unsigned char b[10];
        double a = 1.0 + (double)(rnd() % 1000) / 997.0, r = 0.0;
        u64 mb = rnd() | 0x8000000000000000ULL;
        unsigned short sb = (unsigned short)(15361 + (int)(rnd() % 2046));
        if (rnd() & 1) sb |= 0x8000;
        memcpy(b, &mb, 8); memcpy(b + 8, &sb, 2);
        __asm__ volatile("fldl %1\n\t" "fldt %2\n\t" "fwait\n\t" "fmulp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a), "m"(b) : "st");
        printf("m80wait %016llX%04X %016llX\n", mb, sb, double_to_bits(r));
    }
    fflush(stdout);
    return 0;
}
