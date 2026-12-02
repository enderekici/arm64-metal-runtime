#define _DARWIN_C_SOURCE
#define _XOPEN_SOURCE 700
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>

typedef struct {
    int leave_protected;
    int protection_ok;
} worker_result;

static void *probe_worker(void *argument) {
    worker_result *result = (worker_result *)argument;
    const uintptr_t stack_top = (uintptr_t)pthread_get_stackaddr_np(pthread_self());
    const size_t stack_size = pthread_get_stacksize_np(pthread_self());
    const long native_page_size = sysconf(_SC_PAGESIZE);
    if (native_page_size <= 0 || stack_top < stack_size) return (void *)(uintptr_t)1;
    const size_t page_size = (size_t)native_page_size;
    const uintptr_t stack_low = stack_top - stack_size;
    if ((stack_low & (page_size - 1U)) != 0 || stack_size < 4U * page_size) {
        return (void *)(uintptr_t)2;
    }

    volatile uint32_t *stack_word = (volatile uint32_t *)stack_low;
    const uint32_t original = 0x6a09e667U;
    const uint32_t input = 0xbb67ae85U;
    *stack_word = original;
    int pipe_fds[2];
    if (pipe(pipe_fds) != 0) return (void *)(uintptr_t)3;

    const int protect_write = mprotect((void *)stack_low, 3U * page_size, PROT_NONE);
    errno = 0;
    const ssize_t denied_write = write(pipe_fds[1], (const void *)stack_word,
                                       sizeof(*stack_word));
    const int write_errno = errno;
    const int restore_write = mprotect((void *)stack_low, 3U * page_size,
                                       PROT_READ | PROT_WRITE);
    const int write_data_restored = *stack_word == original;

    const ssize_t queued = write(pipe_fds[1], &input, sizeof(input));
    const int protect_read = mprotect((void *)stack_low, 3U * page_size, PROT_NONE);
    errno = 0;
    const ssize_t denied_read = read(pipe_fds[0], (void *)stack_word, sizeof(*stack_word));
    const int read_errno = errno;
    const int restore_read = mprotect((void *)stack_low, 3U * page_size,
                                      PROT_READ | PROT_WRITE);
    const ssize_t restored_read = read(pipe_fds[0], (void *)stack_word, sizeof(*stack_word));
    const int read_data_restored = restored_read == (ssize_t)sizeof(*stack_word) &&
                                   *stack_word == input;
    close(pipe_fds[0]);
    close(pipe_fds[1]);

    result->protection_ok = protect_write == 0 && denied_write == -1 &&
        write_errno == EFAULT && restore_write == 0 && write_data_restored &&
        queued == (ssize_t)sizeof(input) && protect_read == 0 && denied_read == -1 &&
        read_errno == EFAULT && restore_read == 0 && read_data_restored;
    if (result->leave_protected && mprotect((void *)stack_low, 3U * page_size, PROT_NONE) != 0) {
        result->protection_ok = 0;
    }
    return NULL;
}

static int run_worker(int explicit_zero_guard, int leave_protected) {
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes) != 0) return 1;
    if (explicit_zero_guard && pthread_attr_setguardsize(&attributes, 0) != 0) {
        (void)pthread_attr_destroy(&attributes);
        return 2;
    }
    worker_result result = {leave_protected, 0};
    pthread_t thread;
    const int create_status = pthread_create(&thread, &attributes, probe_worker, &result);
    (void)pthread_attr_destroy(&attributes);
    if (create_status != 0) return 3;
    void *thread_result = NULL;
    if (pthread_join(thread, &thread_result) != 0 || thread_result != NULL) return 4;
    return result.protection_ok ? 0 : 5;
}

int main(void) {
    const int zero_guard = run_worker(1, 1);
    const int zero_guard_after_join = run_worker(1, 0);
    const int default_guard = run_worker(0, 1);
    const int default_guard_after_join = run_worker(0, 0);
    printf("zero_guard=%d after_join=%d default_guard=%d after_join=%d\n",
           zero_guard == 0, zero_guard_after_join == 0,
           default_guard == 0, default_guard_after_join == 0);
    return zero_guard == 0 && zero_guard_after_join == 0 &&
           default_guard == 0 && default_guard_after_join == 0 ? 0 : 6;
}
