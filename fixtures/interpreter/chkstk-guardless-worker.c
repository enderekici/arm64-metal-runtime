#define _DARWIN_C_SOURCE
#include <pthread.h>
#include <stdint.h>
#include <unistd.h>

extern void ___chkstk_darwin(void);

__attribute__((naked, noinline)) static void probe_stack(void) {
    __asm__ volatile("stp x29, x30, [sp, #-16]!\n\tmov x9, #16\n\tbl ___chkstk_darwin\n\tldp x29, x30, [sp], #16\n\tret\n");
}

static void *worker(void *unused) {
    (void)unused;
    probe_stack();
    return NULL;
}

static int run_worker(size_t guard_size) {
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes) != 0 ||
        pthread_attr_setguardsize(&attributes, guard_size) != 0) return 1;
    pthread_t thread;
    const int create_status = pthread_create(&thread, &attributes, worker, NULL);
    (void)pthread_attr_destroy(&attributes);
    if (create_status != 0) return 2;
    void *result = NULL;
    if (pthread_join(thread, &result) != 0 || result != NULL) return 3;
    return 0;
}

int main(void) {
    if (run_worker(0) != 0 || run_worker((size_t)sysconf(_SC_PAGESIZE)) != 0) return 1;
    static const char result[] = "chkstk-guardless-worker-ok\n";
    if (write(STDOUT_FILENO, result, sizeof(result) - 1) != (ssize_t)(sizeof(result) - 1)) return 2;
    return 0;
}
