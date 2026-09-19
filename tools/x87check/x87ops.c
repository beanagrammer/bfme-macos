/* x87ops -- differential coverage for the x87 the transcendental harness skips.
 *
 * x87diff.exe covers six transcendental opcodes. The game spends far more time
 * in ordinary arithmetic, and one class of divergence there is structural
 * rather than a rounding detail: with the control word at 0x027F, x87 rounds
 * the MANTISSA to 53 bits but keeps a 15-bit exponent. A JIT that holds
 * intermediates in ARM doubles has an 11-bit exponent, so a product that
 * overflows a double, then gets divided back into range, is finite on x86 and
 * infinite in the JIT. Nothing about that shows up in a fsin comparison.
 *
 * So the chain cases here deliberately leave an intermediate on the x87 stack
 * that a double cannot represent, and the inline asm keeps it there.
 *
 * Output is "<op> <inputs...> <result>", same shape as x87diff.exe, so
 * x87diff.py compares these runs unchanged.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned long long u64;

static u64 g_state = 0x2545F4914F6CDD1DULL;
static u64 rnd(void) {
    g_state ^= g_state >> 12;
    g_state ^= g_state << 25;
    g_state ^= g_state >> 27;
    return g_state * 0x2545F4914F6CDD1DULL;
}
static double bits_to_double(u64 u) { double d; memcpy(&d, &u, 8); return d; }
static u64 double_to_bits(double d) { u64 u; memcpy(&u, &d, 8); return u; }

/* The same spread x87diff.exe uses, plus buckets that reach the ends of the
   double exponent range -- that is where the extended range shows up. */
/* "tame" restricts sampling to magnitudes a game actually produces. The wide
   set deliberately reaches the ends of the double exponent range, which is
   where the JIT and x87 part company; the tame set answers whether BFME can
   ever get there. */
static int g_tame = 0;
static double sample(void) {
    u64 r = rnd();
    int bucket = (int)(r & (g_tame ? 7 : 15));
    double m = (double)((r >> 11) & 0xFFFFFFFFULL) / 4294967296.0;
    switch (bucket) {
        case 0:  return m * 6.283185307179586 - 3.141592653589793;
        case 1:  return m * 2.0 - 1.0;
        case 2:  return m * 200.0 - 100.0;
        case 3:  return m * 0.002 - 0.001;
        case 4:  return m * 20000.0 - 10000.0;
        case 5:  return m * 1.5707963267948966;
        case 6:  return m;
        case 7:  return m * 12.566370614359172 - 6.283185307179586;
        case 8:  return (m + 0.5) * 1e300;    /* product overflows a double  */
        case 9:  return (m + 0.5) * 1e-300;   /* product underflows a double */
        case 10: return (m + 0.5) * 1e150;
        case 11: return (m + 0.5) * 1e-150;
        case 12: return m * 4294967296.0;
        case 13: return m * 1e-8;
        case 14: return (m + 1.0) * 16777216.0;
        default: return m * 1e8 - 5e7;
    }
}

#define BIN(name, insn)                                                              \
    for (long i = 0; i < n; i++) {                                                   \
        double a = sample(), b = sample(), r;                                        \
        __asm__ volatile("fldl %1\n\t" "fldl %2\n\t" insn "\n\t" "fstpl %0"          \
                         : "=m"(r) : "m"(a), "m"(b) : "st");                         \
        printf("%s %016llX %016llX %016llX\n", name, double_to_bits(a),              \
               double_to_bits(b), double_to_bits(r));                                \
    }

#define UN(name, insn)                                                               \
    for (long i = 0; i < n; i++) {                                                   \
        double a = sample(), r;                                                      \
        __asm__ volatile("fldl %1\n\t" insn "\n\t" "fstpl %0"                        \
                         : "=m"(r) : "m"(a) : "st");                                 \
        printf("%s %016llX %016llX\n", name, double_to_bits(a), double_to_bits(r));  \
    }

int main(int argc, char **argv) {
    long n = (argc > 1) ? atol(argv[1]) : 20000;
    g_tame = (argc > 2 && strcmp(argv[2], "tame") == 0);
    unsigned short cw = 0x027F;
    __asm__ volatile("fldcw %0" :: "m"(cw));

    /* ST(1) op ST(0), popping: with the operands pushed a then b, st0=b st1=a,
       so faddp computes a+b and fsubp/fdivp compute a-b and a/b. */
    BIN("fadd", "faddp %%st,%%st(1)")
    BIN("fsub", "fsubp %%st,%%st(1)")
    BIN("fmul", "fmulp %%st,%%st(1)")
    BIN("fdiv", "fdivp %%st,%%st(1)")
    BIN("fprem", "fprem\n\t fstp %%st(1)")
    BIN("fscale", "fxch %%st(1)\n\t fscale\n\t fstp %%st(1)")
    UN("frndint", "frndint")
    UN("fsqrt2", "fsqrt")

    /* The point of this file. (a*b)*c and (a/b)/c with the intermediate left on
       the x87 stack, where it keeps the extended exponent range. */
    for (long i = 0; i < n; i++) {
        double a = sample(), b = sample(), c = sample(), r;
        __asm__ volatile("fldl %1\n\t" "fldl %2\n\t" "fmulp %%st,%%st(1)\n\t"
                         "fldl %3\n\t" "fdivp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a), "m"(b), "m"(c) : "st");
        printf("muldiv %016llX %016llX %016llX %016llX\n", double_to_bits(a),
               double_to_bits(b), double_to_bits(c), double_to_bits(r));
    }
    for (long i = 0; i < n; i++) {
        double a = sample(), b = sample(), c = sample(), r;
        __asm__ volatile("fldl %1\n\t" "fldl %2\n\t" "fdivp %%st,%%st(1)\n\t"
                         "fldl %3\n\t" "fmulp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a), "m"(b), "m"(c) : "st");
        printf("divmul %016llX %016llX %016llX %016llX\n", double_to_bits(a),
               double_to_bits(b), double_to_bits(c), double_to_bits(r));
    }
    /* Sum of products, the shape a dot product or a matrix multiply takes. */
    for (long i = 0; i < n; i++) {
        double a = sample(), b = sample(), c = sample(), r;
        __asm__ volatile("fldl %1\n\t" "fldl %2\n\t" "fmulp %%st,%%st(1)\n\t"
                         "fldl %3\n\t" "fldl %3\n\t" "fmulp %%st,%%st(1)\n\t"
                         "faddp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a), "m"(b), "m"(c) : "st");
        printf("dot %016llX %016llX %016llX %016llX\n", double_to_bits(a),
               double_to_bits(b), double_to_bits(c), double_to_bits(r));
    }

    /* fldpi loads a 64-bit-mantissa pi. The JIT stores ST as a double, so it
       has 11 fewer bits, and the difference survives into any product even
       though the product itself is rounded to 53 bits. This is the shape that
       matters: load the constant, multiply, store. */
    for (long i = 0; i < n; i++) {
        double a = sample(), r;
        __asm__ volatile("fldpi\n\t" "fldl %1\n\t" "fmulp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a) : "st");
        printf("pimul %016llX %016llX\n", double_to_bits(a), double_to_bits(r));
    }
    for (long i = 0; i < n; i++) {
        double a = sample(), r;
        __asm__ volatile("fldl %1\n\t" "fldpi\n\t" "fdivp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a) : "st");
        printf("pidiv %016llX %016llX\n", double_to_bits(a), double_to_bits(r));
    }
    for (long i = 0; i < n; i++) {
        double a = sample(), r;
        __asm__ volatile("fldln2\n\t" "fldl %1\n\t" "fmulp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a) : "st");
        printf("ln2mul %016llX %016llX\n", double_to_bits(a), double_to_bits(r));
    }

    /* The shape the game actually uses, from X87_OPLOG: the value is loaded
       first and the CONSTANT second, so the constant load is the one that
       fuses with the multiply. The pimul case above loads them the other way
       round and exercises a different path. */
    for (long i = 0; i < n; i++) {
        double a = sample(), r;
        __asm__ volatile("fldl %1\n\t" "fldl2e\n\t" "fmulp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a) : "st");
        printf("l2emul %016llX %016llX\n", double_to_bits(a), double_to_bits(r));
    }
    for (long i = 0; i < n; i++) {
        double a = sample(), r;
        __asm__ volatile("fldl %1\n\t" "fldpi\n\t" "fmulp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a) : "st");
        printf("pimul2 %016llX %016llX\n", double_to_bits(a), double_to_bits(r));
    }
    for (long i = 0; i < n; i++) {
        double a = sample(), r;
        __asm__ volatile("fldl %1\n\t" "fldpi\n\t" "fdivp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a) : "st");
        printf("pidiv2 %016llX %016llX\n", double_to_bits(a), double_to_bits(r));
    }

    /* Constants reaching an add or a subtract, both operand orders. */
    for (long i = 0; i < n; i++) {
        double a = sample(), r;
        __asm__ volatile("fldl %1\n\t" "fldpi\n\t" "faddp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a) : "st");
        printf("piadd %016llX %016llX\n", double_to_bits(a), double_to_bits(r));
    }
    for (long i = 0; i < n; i++) {
        double a = sample(), r;
        __asm__ volatile("fldl %1\n\t" "fldpi\n\t" "fsubp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a) : "st");
        printf("pisub %016llX %016llX\n", double_to_bits(a), double_to_bits(r));
    }
    for (long i = 0; i < n; i++) {
        double a = sample(), r;
        __asm__ volatile("fldl %1\n\t" "fldpi\n\t" "fsubrp %%st,%%st(1)\n\t" "fstpl %0"
                         : "=m"(r) : "m"(a) : "st");
        printf("pisubr %016llX %016llX\n", double_to_bits(a), double_to_bits(r));
    }
    fflush(stdout);
    return 0;
}
