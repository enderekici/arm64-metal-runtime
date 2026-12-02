#include <stdint.h>
#include <stdio.h>

static uint64_t narrow(const uint32_t *src, uint16_t *dst, int upper, uint64_t fpcr) {
    uint64_t fpsr;
    __asm__ volatile("msr fpcr, %0\n\tmsr fpsr, xzr" :: "r"(fpcr) : "memory");
    if (upper) {
        __asm__ volatile("ld1 {v0.4s}, [%0]\n\tld1 {v1.8h}, [%1]\n\tbfcvtn2 v1.8h, v0.4s\n\tst1 {v1.8h}, [%1]"
                         :: "r"(src), "r"(dst) : "v0", "v1", "memory");
    } else {
        __asm__ volatile("ld1 {v0.4s}, [%0]\n\tbfcvtn v1.4h, v0.4s\n\tst1 {v1.8h}, [%1]"
                         :: "r"(src), "r"(dst) : "v0", "v1", "memory");
    }
    __asm__ volatile("mrs %0, fpsr" : "=r"(fpsr));
    return fpsr;
}

static uint64_t narrow16(const uint32_t *src, uint16_t *dst, uint64_t fpcr) {
    uint64_t fpsr;
    __asm__ volatile("msr fpcr, %0\n\tmsr fpsr, xzr" :: "r"(fpcr) : "memory");
    __asm__ volatile("ld1 {v0.4s}, [%0]\n\tfcvtn v1.4h, v0.4s\n\tst1 {v1.8h}, [%1]"
                     :: "r"(src), "r"(dst) : "v0", "v1", "memory");
    __asm__ volatile("mrs %0, fpsr" : "=r"(fpsr));
    return fpsr;
}

static void show(const char *name, const uint32_t src[4], uint64_t fpcr) {
    uint16_t dst[8] = {0x2200,0x2201,0x2202,0x2203,0x2204,0x2205,0x2206,0x2207};
    uint64_t flags = narrow(src, dst, 0, fpcr);
    printf("%s N %04x %04x %04x %04x %04x %04x %04x %04x fpsr=%08llx\n", name,
           dst[0],dst[1],dst[2],dst[3],dst[4],dst[5],dst[6],dst[7],(unsigned long long)flags);
    for (int i=0; i<8; ++i) dst[i]=(uint16_t)(0x2200+i);
    flags = narrow(src, dst, 1, fpcr);
    printf("%s N2 %04x %04x %04x %04x %04x %04x %04x %04x fpsr=%08llx\n", name,
           dst[0],dst[1],dst[2],dst[3],dst[4],dst[5],dst[6],dst[7],(unsigned long long)flags);
}

static void show16(const char *name, const uint32_t src[4], uint64_t fpcr) {
    uint16_t dst[8] = {0};
    uint64_t flags = narrow16(src, dst, fpcr);
    printf("%s FCVTN %04x %04x %04x %04x fpsr=%08llx\n", name,
           dst[0],dst[1],dst[2],dst[3],(unsigned long long)flags);
}

int main(void) {
    uint64_t original;
    __asm__ volatile("mrs %0, fpcr" : "=r"(original));
    const uint32_t ties[4] = {0x3f808000, 0x3f818000, 0x7f812345, 0xffc12345};
    const uint32_t half_ties[4] = {0x3f801000, 0x3f803000, 0x7f812345, 0xffc12345};
    const uint32_t overflow[4] = {0x7f7fffff, 0xff7fffff, 0x7f800000, 0xff800000};
    const uint32_t overflow_positive[4] = {0x7f7fffff, 0, 0, 0};
    const uint32_t overflow_negative[4] = {0xff7fffff, 0, 0, 0};
    const uint32_t exact_subnormal[4] = {0x00010000, 0x80010000, 0, 0};
    const uint32_t inexact_subnormal[4] = {0x00018000, 0x80018000, 0x00000001, 0x80000001};
    const uint64_t base = original & ~((3ull<<22)|(1ull<<24)|(1ull<<25)|(1ull<<1)|1ull);
    for (unsigned mode=0; mode<4; ++mode) {
        show(mode==0 ? "rne" : mode==1 ? "rp" : mode==2 ? "rm" : "rz", ties,
             base | ((uint64_t)mode<<22));
        show16(mode==0 ? "rne" : mode==1 ? "rp" : mode==2 ? "rm" : "rz", half_ties,
               base | ((uint64_t)mode<<22));
    }
    show("overflow-rp", overflow, base | (1ull<<22));
    show("overflow-rm", overflow, base | (2ull<<22));
    show("overflow-rne-positive", overflow_positive, base);
    show("overflow-rne-negative", overflow_negative, base);
    show("overflow-rp-positive", overflow_positive, base | (1ull<<22));
    show("overflow-rp-negative", overflow_negative, base | (1ull<<22));
    show("overflow-rm-positive", overflow_positive, base | (2ull<<22));
    show("overflow-rm-negative", overflow_negative, base | (2ull<<22));
    show("overflow-rz-positive", overflow_positive, base | (3ull<<22));
    show("overflow-rz-negative", overflow_negative, base | (3ull<<22));
    show("exact-sub", exact_subnormal, base);
    show("inexact-sub", inexact_subnormal, base);
    show("fz-exact", exact_subnormal, base | (1ull<<24));
    show("fz-inexact", inexact_subnormal, base | (1ull<<24));
    show("fiz-exact", exact_subnormal, base | 1ull);
    show("fiz-inexact", inexact_subnormal, base | 1ull);
    show("dn", ties, base | (1ull<<25));
    show("ah-rne", ties, base | (1ull<<1) | (3ull<<22));
    show("ah-no-fz", exact_subnormal, base | (1ull<<1));
    show("ah-fz", exact_subnormal, base | (1ull<<1) | (1ull<<24));
    show("ah-dn", ties, base | (1ull<<1) | (1ull<<25));
    __asm__ volatile("msr fpcr, %0" :: "r"(original));
}
