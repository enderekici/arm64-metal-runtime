#define _DARWIN_C_SOURCE
#define _XOPEN_SOURCE 700
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>

int main(void) {
    pthread_t self = pthread_self();
    const uintptr_t stack_top = (uintptr_t)pthread_get_stackaddr_np(self);
    const size_t stack_size = pthread_get_stacksize_np(self);
    const long native_page_size = sysconf(_SC_PAGESIZE);
    if (native_page_size <= 0 || stack_top < stack_size) return 1;
    const size_t page_size = (size_t)native_page_size;
    const uintptr_t stack_low = stack_top - stack_size;
    const int aligned = (stack_low & (page_size - 1U)) == 0;
    const int size_contract = stack_size >= 8U * 1024U * 1024U - 16U * 1024U &&
                              stack_size <= 8U * 1024U * 1024U;
    volatile uint32_t *stack_word = (volatile uint32_t *)stack_low;
    *stack_word = 0x6a09e667U;

    int pipe_fds[2];
    if (pipe(pipe_fds) != 0) return 2;

    const int protect_none = mprotect((void *)stack_low, 3U * page_size, PROT_NONE);
    errno = 0;
    const ssize_t denied_write = write(pipe_fds[1], (const void *)stack_word,
                                       sizeof(*stack_word));
    const int write_errno = errno;
    const int restore_none = mprotect((void *)stack_low, 3U * page_size,
                                      PROT_READ | PROT_WRITE);
    const int write_restored = *stack_word == 0x6a09e667U;

    const uint32_t expected_read = 0xbb67ae85U;
    if (write(pipe_fds[1], &expected_read, sizeof(expected_read)) !=
        (ssize_t)sizeof(expected_read)) return 3;
    const int protect_read = mprotect((void *)stack_low, 2U * page_size, PROT_READ);
    errno = 0;
    const ssize_t denied_read = read(pipe_fds[0], (void *)stack_word,
                                     sizeof(*stack_word));
    const int read_errno = errno;
    const int restore_read = mprotect((void *)stack_low, 2U * page_size,
                                      PROT_READ | PROT_WRITE);
    const ssize_t restored_read = read(pipe_fds[0], (void *)stack_word,
                                       sizeof(*stack_word));
    const int read_restored = restored_read == (ssize_t)sizeof(*stack_word) &&
                              *stack_word == expected_read;

    const int protect_one = mprotect((void *)stack_low, page_size, PROT_NONE);
    const int restore_one = mprotect((void *)stack_low, page_size,
                                     PROT_READ | PROT_WRITE);
    const int explicit_restored = *stack_word == expected_read;

    close(pipe_fds[0]);
    close(pipe_fds[1]);
    printf("aligned=%d size_contract=%d none=%d write_fault=%d read=%d "
           "read_fault=%d restored=%d explicit=%d\n",
           aligned, size_contract, protect_none == 0,
           denied_write == -1 && write_errno == EFAULT,
           protect_read == 0,
           denied_read == -1 && read_errno == EFAULT,
           restore_none == 0 && restore_read == 0 && write_restored && read_restored,
           protect_one == 0 && restore_one == 0 && explicit_restored);
    return aligned && size_contract && protect_none == 0 &&
           denied_write == -1 && write_errno == EFAULT && restore_none == 0 &&
           write_restored && protect_read == 0 && denied_read == -1 &&
           read_errno == EFAULT && restore_read == 0 && read_restored &&
           protect_one == 0 && restore_one == 0 && explicit_restored ? 0 : 4;
}
