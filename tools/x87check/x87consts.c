/* x87consts -- the five irrational constants at full 80-bit width.
 *
 * x87sidecar stores every register as a double, so a constant's bottom eleven
 * mantissa bits are gone before anything can store them back. The shadow can
 * put them back, but only if it is given the right bytes -- and the right
 * bytes are what x87 itself produces, not what a table in a document says.
 */
#include <stdio.h>
#include <string.h>

typedef unsigned long long u64;

#define C(name, insn)                                                              \
    do {                                                                           \
        unsigned char d[10];                                                       \
        u64 m; unsigned short se;                                                  \
        memset(d, 0, sizeof d);                                                    \
        __asm__ volatile(insn "\n\t" "fstpt %0" : "=m"(d) : : "st");               \
        memcpy(&m, d, 8); memcpy(&se, d + 8, 2);                                   \
        printf("%-8s %04X%016llX\n", name, se, m);                                 \
    } while (0)

int main(void) {
    unsigned short cw = 0x027F;
    __asm__ volatile("fldcw %0" :: "m"(cw));
    C("fldpi",  "fldpi");
    C("fldl2e", "fldl2e");
    C("fldl2t", "fldl2t");
    C("fldlg2", "fldlg2");
    C("fldln2", "fldln2");
    C("fld1",   "fld1");
    C("fldz",   "fldz");
    return 0;
}
