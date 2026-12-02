#define _DARWIN_C_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t condition = PTHREAD_COND_INITIALIZER;
static int child_ready;
static int release_child;
static int child_ok;

static void *named_child(void *unused) {
    (void)unused;
    char name[64] = {0};
    child_ok = pthread_setname_np("child-probe") == 0 &&
               pthread_getname_np(pthread_self(), name, sizeof(name)) == 0 &&
               strcmp(name, "child-probe") == 0;
    pthread_mutex_lock(&lock);
    child_ready = 1;
    pthread_cond_broadcast(&condition);
    while (!release_child) pthread_cond_wait(&condition, &lock);
    pthread_mutex_unlock(&lock);
    return NULL;
}

int main(void) {
    int (*set_name)(const char *) = pthread_setname_np;
    const int set = pthread_setname_np("main-probe");
    char full[64] = {0};
    const int get = pthread_getname_np(pthread_self(), full, sizeof(full));
    char short_name[4] = {0};
    const int short_get = pthread_getname_np(pthread_self(), short_name,
                                              sizeof(short_name));
    char untouched = 'X';
    const int zero_get = pthread_getname_np(pthread_self(), &untouched, 0);
    const int empty_set = set_name("");
    char empty_name[64] = {'X'};
    const int empty_get = pthread_getname_np(pthread_self(), empty_name,
                                              sizeof(empty_name));
    const int null_set = set_name(NULL);
    char null_name[64] = {'X'};
    const int null_get = pthread_getname_np(pthread_self(), null_name,
                                             sizeof(null_name));
    const int restore_name = pthread_setname_np("main-probe");
    char too_long[65];
    memset(too_long, 'x', sizeof(too_long) - 1);
    too_long[sizeof(too_long) - 1] = '\0';
    errno = 0;
    const int long_set = pthread_setname_np(too_long);
    const int long_errno = errno;
    char after_long[64] = {0};
    const int after_get = pthread_getname_np(pthread_self(), after_long,
                                              sizeof(after_long));

    pthread_t child;
    const int create = pthread_create(&child, NULL, named_child, NULL);
    pthread_mutex_lock(&lock);
    while (create == 0 && !child_ready) pthread_cond_wait(&condition, &lock);
    char child_name[64] = {0};
    const int child_get = create == 0
        ? pthread_getname_np(child, child_name, sizeof(child_name)) : -1;
    release_child = 1;
    pthread_cond_broadcast(&condition);
    pthread_mutex_unlock(&lock);
    const int join = create == 0 ? pthread_join(child, NULL) : -1;
    char main_after_child[64] = {0};
    const int main_after_get = pthread_getname_np(pthread_self(), main_after_child,
                                                   sizeof(main_after_child));

    printf("main=%d/%d:%s short=%d:%s zero=%d:%c empty=%d/%d:%s "
           "null=%d/%d:%s restore=%d long=%d/%d after=%d:%s "
           "create=%d child=%d/%d:%s join=%d main_after=%d:%s\n",
           set, get, full, short_get, short_name, zero_get, untouched,
           empty_set, empty_get, empty_name, null_set, null_get, null_name,
           restore_name, long_set, long_errno, after_get, after_long, create, child_ok,
           child_get, child_name, join, main_after_get, main_after_child);
    return set == 0 && get == 0 && strcmp(full, "main-probe") == 0 &&
           short_get == 0 && strcmp(short_name, "mai") == 0 &&
           zero_get == 0 && untouched == 'X' && empty_set == 0 &&
           empty_get == 0 && empty_name[0] == '\0' && null_set == 0 &&
           null_get == 0 && null_name[0] == '\0' && restore_name == 0 &&
           long_set == -1 &&
           long_errno == ENAMETOOLONG && after_get == 0 &&
           strcmp(after_long, "main-probe") == 0 && create == 0 && child_ok &&
           child_get == 0 && strcmp(child_name, "child-probe") == 0 &&
           join == 0 && main_after_get == 0 &&
           strcmp(main_after_child, "main-probe") == 0 ? 0 : 1;
}
