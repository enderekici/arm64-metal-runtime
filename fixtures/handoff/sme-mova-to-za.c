#include <stdint.h>
#include <stdio.h>

__attribute__((target("sme"))) static void round_trip(uint32_t *result) {
  __asm__ volatile(
      "smstart\n\t"
      "ptrue p0.s\n\t"
      "mov z1.b, #3\n\t"
      "mov w12, #0\n\t"
      "mova za0h.s[w12, 0], p0/m, z1.s\n\t"
      "mova z2.s, p0/m, za0h.s[w12, 0]\n\t"
      "str s2, [%[result]]\n\t"
      "ptrue p2.s\n\t"
      "mov z3.b, #5\n\t"
      "mov w13, #0\n\t"
      "mova za0v.s[w13, 0], p2/m, z3.s\n\t"
      "mova z4.s, p2/m, za0v.s[w13, 0]\n\t"
      "str s4, [%[result], #4]\n\t"
      "smstop\n\t"
      :
      : [result] "r"(result)
      : "memory", "p0", "p2", "z1", "z2", "z3", "z4", "x12", "x13");
}

int main(void) {
  uint32_t result[2] = {0};
  round_trip(result);
  if (result[0] != 0x03030303u || result[1] != 0x05050505u) {
    printf("mova results=%08x,%08x\n", result[0], result[1]);
    return 1;
  }
  puts("mova ZA horizontal and vertical slices round-trip S lanes");
  return 0;
}
