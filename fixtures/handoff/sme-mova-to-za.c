#include <stdint.h>
#include <stdio.h>

__attribute__((target("sme"))) static void round_trip(uint32_t *result, uint32_t *merged) {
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
      "ptrue p1.s, vl1\n\t"
      "mov z1.b, #7\n\t"
      "mov w12, #-1\n\t"
      "mova za0h.s[w12, 1], p1/m, z1.s\n\t"
      "mova z2.s, p0/m, za0h.s[w12, 1]\n\t"
      "str z2, [%[merged]]\n\t"
      "smstop\n\t"
      :
      : [result] "r"(result), [merged] "r"(merged)
      : "memory", "p0", "p1", "p2", "z1", "z2", "z3", "z4", "x12", "x13");
}

int main(void) {
  uint32_t result[2] = {0};
  uint32_t merged[16] = {0};
  round_trip(result, merged);
  if (result[0] != 0x03030303u || result[1] != 0x05050505u) {
    printf("mova results=%08x,%08x\n", result[0], result[1]);
    return 1;
  }
  if (merged[0] != 0x07070707u) return 2;
  for (unsigned lane = 1; lane < 16; ++lane) {
    if (merged[lane] != 0x03030303u) return 3;
  }
  puts("mova ZA horizontal, vertical, and masked S lanes round-trip");
  return 0;
}
