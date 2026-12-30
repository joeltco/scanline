#include "engines.h"
#include "art.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/statvfs.h>
#include <unistd.h>
art_job art;
static int low, cancel, stopped;
int __wrap_statvfs(const char *path, struct statvfs *st) {
  st->f_frsize = 4096;
  st->f_bavail = low ? 0 : 100000;
  return 0;
}
static int progress(unsigned bytes) {
  if (cancel && bytes >= 16384)
    stopped = 1;
  return stopped;
}
int main(void) {
  EngineScan s;
  assert(engine_scan(&s, progress) == 31);
  assert(!engine_query(&s, progress));
  assert(!strcmp(engine_install(&s, 0, progress), "NO SOURCE"));
  strcpy(s.host, "localhost");
  assert(!engine_query(&s, progress)); // malformed
  assert(!engine_query(&s, progress)); // redirect
  assert(engine_query(&s, progress));
  low = 1;
  assert(!strcmp(engine_install(&s, 0, progress), "LOW SD SPACE"));
  low = 0;
  const char *faults[] = {"BAD FILE OR HASH", "TRANSFER FAILED",
                          "TRANSFER FAILED", "TRANSFER FAILED", "CANCELLED"};
  for (int j = 0; j < 5; j++) {
    cancel = j == 4;
    const char *error = engine_install(&s, 0, progress);
    assert(error && !strcmp(error, faults[j]));
    assert(access(engines[0].path, F_OK));
  }
  stopped = cancel = 0;
  puts("Malformed index, redirect, low space, corruption, interruption, "
       "length, 404 and cancel passed");
  for (int i = 0; i < ENGINE_COUNT; i++) {
    assert(!engine_install(&s, i, progress));
    assert(!strcmp(engine_install(&s, i, progress), "KEPT EXISTING"));
    printf("Verified %s %u\n", engines[i].path, engines[i].size);
  }
  assert(!engine_scan(&s, progress));
  int peers[] = {12, 13, 14, 15, 21, 23};
  for (int k = 0; k < 6; k++)
    assert(!unlink(engines[peers[k]].path));
  assert(engine_scan(&s, progress) == 6);
  for (int k = 0; k < 6; k++) {
    assert(s.peer[peers[k]] >= 0);
    assert(!engine_install(&s, peers[k], progress));
  }
  assert(!engine_scan(&s, progress));
  puts(
      "Populated rescan, six offline copies including four TATE routes passed");
}
