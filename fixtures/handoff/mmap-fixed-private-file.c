#define _DARWIN_C_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static void fill_pattern(unsigned char *bytes, size_t length, unsigned char seed) {
    for (size_t i = 0; i < length; ++i) bytes[i] = (unsigned char)(seed + i % 53U);
}

static int matches_pattern(const unsigned char *bytes, size_t length,
                           unsigned char seed) {
    for (size_t i = 0; i < length; ++i) {
        if (bytes[i] != (unsigned char)(seed + i % 53U)) return 0;
    }
    return 1;
}

int main(void) {
    const long native_page_size = sysconf(_SC_PAGESIZE);
    if (native_page_size <= 0) return 1;
    const size_t page_size = (size_t)native_page_size;
    const size_t file_size = 2U * page_size;
    unsigned char *file_bytes = (unsigned char *)malloc(file_size);
    unsigned char *verify_bytes = (unsigned char *)malloc(file_size);
    if (file_bytes == NULL || verify_bytes == NULL) return 2;
    fill_pattern(file_bytes, page_size, 0x21U);
    fill_pattern(file_bytes + page_size, page_size, 0x91U);

    char path[] = "/tmp/mmap-fixed-private-file-00000000";
    unsigned int process_id = (unsigned int)getpid();
    for (size_t digit = 0; digit < 8U; ++digit) {
        path[sizeof(path) - 2U - digit] = (char)('0' + process_id % 10U);
        process_id /= 10U;
    }
    const int descriptor = open(path, O_CREAT | O_EXCL | O_RDWR, 0600);
    if (descriptor < 0) return 3;
    (void)unlink(path);
    if (ftruncate(descriptor, (off_t)file_size) != 0 ||
        write(descriptor, file_bytes, file_size) != (ssize_t)file_size) {
        (void)close(descriptor);
        return 4;
    }

    const size_t reservation_size = 3U * page_size;
    unsigned char *reservation = mmap(NULL, reservation_size, PROT_NONE,
        MAP_PRIVATE | MAP_ANON, -1, 0);
    if (reservation == MAP_FAILED) {
        (void)close(descriptor);
        return 5;
    }
    unsigned char *writable = mmap(reservation, page_size,
        PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED, descriptor, 0);
    if (writable == MAP_FAILED || writable != reservation) {
        (void)munmap(reservation, reservation_size);
        (void)close(descriptor);
        return 6;
    }
    unsigned char *readonly = mmap(reservation + page_size, page_size,
        PROT_READ, MAP_PRIVATE | MAP_FIXED, descriptor, (off_t)page_size);
    if (readonly == MAP_FAILED || readonly != reservation + page_size) {
        (void)munmap(reservation, reservation_size);
        (void)close(descriptor);
        return 7;
    }

    const int mapped_bytes_ok =
        matches_pattern(writable, page_size, 0x21U) &&
        matches_pattern(readonly, page_size, 0x91U);
    unsigned char *archive_bitmap = mmap(NULL, page_size, PROT_READ,
        MAP_PRIVATE, descriptor, (off_t)page_size);
    const int nonfixed_readonly_ok = archive_bitmap != MAP_FAILED &&
        matches_pattern(archive_bitmap, page_size, 0x91U);
    const int nonfixed_upgrade_ok = nonfixed_readonly_ok &&
        mprotect(archive_bitmap, page_size, PROT_READ | PROT_WRITE) == 0;
    if (nonfixed_upgrade_ok) archive_bitmap[0] = 0x44U;
    writable[0] = 0xe7U;
    writable[page_size / 2U] = 0xd3U;
    const int seek_status = lseek(descriptor, 0, SEEK_SET) < 0 ? -1 : 0;
    const ssize_t file_read = seek_status == 0
        ? read(descriptor, verify_bytes, file_size) : -1;
    const int private_write_ok = file_read == (ssize_t)file_size &&
        matches_pattern(verify_bytes, page_size, 0x21U) &&
        matches_pattern(verify_bytes + page_size, page_size, 0x91U);

    errno = 0;
    void *invalid = mmap(readonly, page_size, PROT_READ,
        MAP_PRIVATE | MAP_FIXED, descriptor, 1);
    const int invalid_offset_rejected = invalid == MAP_FAILED && errno == EINVAL;
    const int prior_views_preserved = writable[0] == 0xe7U &&
        writable[page_size / 2U] == 0xd3U &&
        matches_pattern(readonly, page_size, 0x91U);

    printf("page=%zu mapped=%d private=%d bitmap=%d upgrade=%d invalid_offset=%d preserved=%d\n",
           page_size, mapped_bytes_ok, private_write_ok, nonfixed_readonly_ok,
           nonfixed_upgrade_ok, invalid_offset_rejected, prior_views_preserved);
    if (archive_bitmap != MAP_FAILED) (void)munmap(archive_bitmap, page_size);
    (void)munmap(reservation, reservation_size);
    (void)close(descriptor);
    free(verify_bytes);
    free(file_bytes);
    return mapped_bytes_ok && private_write_ok && nonfixed_readonly_ok && nonfixed_upgrade_ok &&
           invalid_offset_rejected && prior_views_preserved ? 0 : 8;
}
