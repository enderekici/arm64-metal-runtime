#include <inttypes.h>
#include <stdalign.h>
#include <stdint.h>
#include <stdio.h>

int main(void) {
    uint64_t dczid;
    __asm__ volatile("mrs %0, dczid_el0" : "=r"(dczid));
    const size_t bytes = (size_t)4 << (dczid & 15U);
    alignas(4096) static volatile unsigned char area[4096];
    if ((dczid & 16U) != 0 || bytes > sizeof(area) / 3) return 1;

    for (size_t i = 0; i < 3 * bytes; ++i) area[i] = 0x5a;
    __asm__ volatile("dc zva, %0" :: "r"(area + bytes + 3) : "memory");
    for (size_t i = 0; i < 3 * bytes; ++i) {
        const unsigned char expected = i >= bytes && i < 2 * bytes ? 0 : 0x5a;
        if (area[i] != expected) return 2;
    }
    printf("DCZID_EL0=%#" PRIx64 " bytes=%zu zeroed=1 neighbors=1\n", dczid, bytes);
    return 0;
}
