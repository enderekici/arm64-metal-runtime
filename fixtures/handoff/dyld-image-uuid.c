#include <mach-o/dyld.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <uuid/uuid.h>

extern bool _dyld_get_image_uuid(const struct mach_header *, uuid_t);
extern const struct mach_header *dyld_image_header_containing_address(const void *);

static bool matches_load_command(const struct mach_header *header) {
  if (header == NULL || header->magic != MH_MAGIC_64) return false;
  uuid_t uuid;
  if (!_dyld_get_image_uuid(header, uuid)) return false;

  const unsigned char *command = (const unsigned char *)header + sizeof(struct mach_header_64);
  for (unsigned index = 0; index < header->ncmds; ++index) {
    const struct load_command *load = (const struct load_command *)command;
    if (load->cmd == LC_UUID) {
      return memcmp(((const struct uuid_command *)load)->uuid, uuid, sizeof(uuid)) == 0;
    }
    command += load->cmdsize;
  }
  return false;
}

int main(void) {
  if (!matches_load_command(_dyld_get_image_header(0))) return 1;
  const struct mach_header *cached = dyld_image_header_containing_address(
      (const void *)&dyld_image_header_containing_address);
  if (!matches_load_command(cached)) return 2;

  struct mach_header_64 mock = {.magic = MH_MAGIC_64};
  const uuid_t zero = {0};
  uuid_t uuid;
  memset(uuid, 0xa5, sizeof(uuid));
  if (_dyld_get_image_uuid((const struct mach_header *)&mock, uuid) ||
      memcmp(uuid, zero, sizeof(uuid)) != 0) return 3;

  mock.magic = 0;
  memset(uuid, 0xa5, sizeof(uuid));
  if (_dyld_get_image_uuid((const struct mach_header *)&mock, uuid)) return 4;
  for (unsigned index = 0; index < sizeof(uuid); ++index) {
    if (uuid[index] != 0xa5) return 5;
  }
  puts("dyld-image-uuid main, cache, missing, and bad-magic controls");
  return 0;
}
