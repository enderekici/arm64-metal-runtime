#define _DARWIN_C_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

extern void guest_bzero(void *destination, size_t length) __asm__("_bzero");
extern void *guest_memset(void *destination, int value, size_t length) __asm__("_memset");

static __attribute__((noinline)) void call_bzero(void *destination, size_t length) {
    void (*volatile operation)(void *, size_t) = guest_bzero;
    operation(destination, length);
}

static __attribute__((noinline)) void call_memset(void *destination, int value,
                                                   size_t length) {
    void *(*volatile operation)(void *, int, size_t) = guest_memset;
    (void)operation(destination, value, length);
}

static int check_fill(volatile unsigned char *range, size_t length,
                      unsigned char expected) {
    for (size_t i = 0; i < length; ++i) {
        if (range[i] != expected) return 0;
    }
    return 1;
}

int main(void) {
    const long page_result = sysconf(_SC_PAGESIZE);
    if (page_result <= 0) return 1;
    const size_t page_size = (size_t)page_result;
    const size_t reservation_size = 2U * page_size;
    const size_t fill_size = 1144U;
    const size_t first_page_bytes = 984U;
    if (page_size <= first_page_bytes || fill_size <= first_page_bytes) return 2;

    unsigned char *reservation = mmap(NULL, reservation_size, PROT_NONE,
        MAP_PRIVATE | MAP_ANON, -1, 0);
    if (reservation == MAP_FAILED) return 3;
    if (mprotect(reservation, page_size, PROT_READ | PROT_WRITE) != 0) return 4;

    unsigned char *unrelated = mmap(NULL, page_size, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANON, -1, 0);
    if (unrelated == MAP_FAILED) return 5;
    unrelated[0] = 0x3cU;
    if (mprotect(reservation + page_size, page_size,
                  PROT_READ | PROT_WRITE) != 0) return 6;

    unsigned char *destination = reservation + page_size - first_page_bytes;
    volatile unsigned char *bytes = (volatile unsigned char *)destination;
    for (size_t i = 0; i < fill_size; ++i) bytes[i] = 0xa5U;
    bytes[-1] = 0x69U;
    bytes[fill_size] = 0x96U;

    call_bzero(destination, fill_size);
    const int bzero_ok = check_fill(bytes, fill_size, 0U) &&
                         bytes[-1] == 0x69U && bytes[fill_size] == 0x96U;

    for (size_t i = 0; i < fill_size; ++i) bytes[i] = 0xa5U;
    bytes[-1] = 0x69U;
    bytes[fill_size] = 0x96U;
    call_memset(destination, 0x5a, fill_size);
    const int memset_ok = check_fill(bytes, fill_size, 0x5aU) &&
                          bytes[-1] == 0x69U && bytes[fill_size] == 0x96U;
    const int unrelated_ok = unrelated[0] == 0x3cU;

    printf("page=%zu fill=%zu bzero=%d memset=%d unrelated=%u\n",
           page_size, fill_size, bzero_ok, memset_ok, unrelated[0]);
    (void)munmap(unrelated, page_size);
    (void)munmap(reservation, reservation_size);
    return bzero_ok && memset_ok && unrelated_ok ? 0 : 7;
}
