#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/ucontext.h>
#include <unistd.h>

static const unsigned char *const unmapped = (void *)UINT64_C(0x7254000410);
static volatile sig_atomic_t delivered;

static void fault_handler(int signal, siginfo_t *info, void *context_pointer) {
    ucontext_t *context = context_pointer;
    if (signal != SIGSEGV || info->si_code != SEGV_ACCERR ||
        info->si_addr != unmapped) {
        _exit(3);
    }
    delivered = 1;
    context->uc_mcontext->__ss.__pc += 4;
}

__attribute__((noinline)) static unsigned int faulting_load(const unsigned char *address) {
    unsigned int value = 0xa5;
    __asm__ volatile("ldrb %w0, [%1]" : "+r"(value) : "r"(address) : "memory");
    return value;
}

int main(void) {
    struct sigaction action = {0};
    action.sa_sigaction = fault_handler;
    action.sa_flags = SA_SIGINFO;
    if (sigemptyset(&action.sa_mask) != 0 || sigaction(SIGSEGV, &action, NULL) != 0) {
        return 1;
    }
    if (faulting_load(unmapped) != 0xa5 || !delivered) return 2;
    puts("unmapped-read-sigsegv");
    return 0;
}
