// Explicit read-only public feed check for the 2.3.4 baseline.
#include "art.h"
#include "update.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
art_job art;
static unsigned char dol[MAX_DOL], expected[MAX_DOL];
int main(void) {
  Release r;
  assert(check_release(&r, github_fetch) == 0);
  assert(github_fetch("download/v2.3.4/scanline.dol", dol, number(r.size)));
  FILE *f = fopen("dist/scanline.dol", "rb");
  assert(f && fread(expected, 1, sizeof expected, f) == number(r.size));
  fclose(f);
  assert(!memcmp(expected, dol, number(r.size)));
  f = fopen("dist/scanline.sig", "rb");
  Release known;
  assert(f && fread(&known, 1, sizeof known, f) == sizeof known &&
         !memcmp(&known, &r, sizeof r));
  fclose(f);
  puts("Public TLS feed and signed 2.3.4 files match verified factory assets");
}
