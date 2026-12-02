#include <pthread.h>
#include <stdio.h>

int main(void) {
  pthread_condattr_t attributes;
  if (pthread_condattr_init(&attributes) != 0) return 1;
  pthread_cond_t condition;
  if (pthread_cond_init(&condition, &attributes) != 0) return 2;
  if (pthread_condattr_destroy(&attributes) != 0) return 3;
  if (pthread_cond_signal(&condition) != 0) return 4;
  if (pthread_cond_destroy(&condition) != 0) return 5;
  puts("private condition attributes and condition lifecycle match");
  return 0;
}
