#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

int main(void) {
    const long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) return 2;
    const size_t span = (size_t)page_size * 2;
    char *pages = mmap(NULL, span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (pages == MAP_FAILED) return 3;
    char *protected_page = pages + page_size;
    char *suffix = protected_page - 3;
    memcpy(suffix, "xyz", 3);
    if (mprotect(protected_page, (size_t)page_size, PROT_NONE) != 0) return 4;

    char output[80];
    const char path[] = "/var/folders/xy/name/0";
    int written = snprintf(output, sizeof(output), "%s%.*s/%s/%s",
                           "/var/folders/", 2, suffix, "name", "0");
    if (written != (int)strlen(path) || strcmp(output, path) != 0) return 5;

    const char fields[] = "[  xyz][xy][][end]|7";
    written = snprintf(output, sizeof(output), "[%*.*s][%.2s][%.s][%.*s]|%u",
                       5, 3, suffix, suffix, protected_page, -1, "end", 7U);
    if (written != (int)strlen(fields) || strcmp(output, fields) != 0) return 6;

    char truncated[5];
    written = snprintf(truncated, sizeof(truncated), "%*.*s", -6, 3, suffix);
    if (written != 6 || strcmp(truncated, "xyz ") != 0) return 7;
    if (munmap(pages, span) != 0) return 8;
    puts("printf-string-precision-ok");
    return 0;
}
