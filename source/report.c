#include "report.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Only accept the menu writer's canonical fields, never forward log text.
static int address(const char *s, unsigned *out) {
  if (strlen(s) != 8 || strspn(s, "0123456789abcdef") != 8)
    return 0;
  unsigned a = strtoul(s, NULL, 16);
  *out = a >= 0x80004000 && a < 0x81800000 && !(a & 3) ? a : 0;
  return 1;
}
int report_latest(Report *out) {
  FILE *f = fopen("sd:/crashlogs/menu240-latest.txt", "rb");
  if (!f)
    return 0;
  Report r = {0};
  char line[96];
  unsigned fields = 0, frames = 0, used = 0;
  int ok = 0;
  for (unsigned i = 0; i < 128; i++) {
    int c;
    size_t n = 0;
    while ((c = fgetc(f)) != '\n') {
      if (c < 32 || c > 126 || n == sizeof line - 1)
        goto done;
      line[n++] = c;
    }
    line[n] = 0;
    if (!i) {
      if (strcmp(line, "APP menu240"))
        break;
    } else if (i == 1) {
      if (n != 34 || strncmp(line, "BUILD scanline-", 15) ||
          strspn(line + 15, "0123456789") != 19)
        break;
      memcpy(r.build, line + 6, sizeof r.build);
    } else if (!strncmp(line, "EXCEPTION ", 10)) {
      char *end;
      unsigned long code = strtoul(line + 10, &end, 10);
      if (fields || !code || code > 31 || *end != ' ' ||
          strspn(line + 10, "0123456789") != (size_t)(end - line - 10))
        break;
      r.exception = code;
      fields = 1;
    } else if (!strncmp(line, "SRR0 ", 5)) {
      if (fields != 1 || !address(line + 5, &r.pc))
        break;
      fields = 2;
    } else if (!strncmp(line, "LR ", 3)) {
      if (fields != 2 || !address(line + 3, &r.lr))
        break;
      fields = 3;
    } else if (!strncmp(line, "RETURN ", 7)) {
      unsigned a;
      if (fields != 3 || ++frames > 24 || !address(line + 7, &a))
        break;
      if (a && used < 3)
        r.frame[used++] = a;
    } else if (!strncmp(line, "CRC32 ", 6)) {
      ok = fields == 3 && (r.pc || r.lr || used) && n == 14 &&
           strspn(line + 6, "0123456789abcdef") == 8 && fgetc(f) == EOF &&
           !ferror(f);
      break;
    }
  }
done:
  fclose(f);
  if (ok)
    *out = r;
  return ok;
}
