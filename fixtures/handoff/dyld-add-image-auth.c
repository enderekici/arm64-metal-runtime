#include <mach-o/dyld.h>
#include <ptrauth.h>
#include <stdio.h>

static unsigned observed;

static void added(const struct mach_header *header, intptr_t slide) {
    (void)slide;
    if (header != NULL && (header->magic == MH_MAGIC_64 || header->magic == MH_MAGIC)) {
        ++observed;
    }
}

int main(int argc, char **argv) {
    (void)argv;
    if (argc != 1) {
        _dyld_register_func_for_add_image(ptrauth_sign_unauthenticated(
            ptrauth_strip(&added, ptrauth_key_function_pointer),
            ptrauth_key_function_pointer, 1));
        return 3;
    }
    _dyld_register_func_for_add_image(added);
    if (observed == 0) return 2;
    puts("dyld-add-image-auth-ok");
    return 0;
}
