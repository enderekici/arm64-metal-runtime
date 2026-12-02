#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>

int main(void) {
  const long page_size = sysconf(_SC_PAGESIZE);
  if (page_size <= 0) return 1;
  const size_t page = (size_t)page_size;
  const int flags = MAP_PRIVATE | MAP_ANON;
  unsigned char *mapping = mmap(NULL, 3 * page, PROT_NONE, flags | MAP_NORESERVE, -1, 0);
  if (mapping == MAP_FAILED) return 2;
  if (mmap(mapping, 3 * page, PROT_READ | PROT_WRITE, flags | MAP_FIXED, -1, 0) !=
      mapping) return 3;

  mapping[0] = 12;
  mapping[page] = 17;
  mapping[2 * page] = 23;
  if (mmap(mapping + page, page, PROT_NONE, flags | MAP_FIXED | MAP_NORESERVE, -1, 0) !=
      mapping + page) return 4;
  if (mmap(mapping + page, page, PROT_READ | PROT_WRITE, flags | MAP_FIXED, -1, 0) !=
      mapping + page) return 5;
  if (mapping[0] != 12 || mapping[page] != 0 || mapping[2 * page] != 23) return 6;
  if (munmap(mapping, 3 * page) != 0) return 7;
  puts("anonymous reserve, fixed commit, and recommit match");
  return 0;
}
