#include <inttypes.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

static int print_variadic(const char *format, ...) {
  va_list args;
  va_start(args, format);
  const int result = vfprintf(stdout, format, args);
  va_end(args);
  return result;
}

int main(void) {
  const unsigned int narrow = 0x0a;
  const unsigned long long wide = UINT64_C(0x0123456789abcdef);
  const size_t size_value = (size_t)UINT64_C(0x100000005);
  const unsigned int zero = 0;
  const int negative = -42;
  printf("%d %d %d %d %d %d|%02x|%#llx|%zu|%#x|%05d\n",
         1, 2, 3, 4, 5, 6, narrow, wide, size_value, zero, negative);
  const int written = print_variadic("[%-*s][%*c][%0*d]|%d\n", 5, "gc", -3, 'x', -5, -42, 7);
  return written == 22 ? 0 : 1;
}
