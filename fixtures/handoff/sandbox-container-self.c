#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

extern int sandbox_container_path_for_pid(pid_t pid, char *buffer, size_t size);

int main(void) {
    unsigned char buffer[64];
    memset(buffer, 0xa5, sizeof(buffer));
    const pid_t pids[] = {0, getpid()};
    for (size_t i = 0; i < sizeof(pids) / sizeof(pids[0]); ++i) {
        errno = 0;
        if (sandbox_container_path_for_pid(pids[i], (char *)buffer, sizeof(buffer)) != -1 ||
            errno != ENOTSUP) {
            return 1;
        }
        for (size_t byte = 0; byte < sizeof(buffer); ++byte) {
            if (buffer[byte] != 0xa5) return 2;
        }
    }
    puts("sandbox-container-self-unsupported");
    return 0;
}
