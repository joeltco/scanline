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
  assert(engine_scan(&s, progress) == ENGINE_COUNT);
  low = 1;
  assert(!strcmp(engine_install(&s, 0, progress), "LOW SD SPACE"));
  low = 0;

  // 1. 404 NOT PUBLISHED returns immediately without retrying.
  assert(!strcmp(engine_install(&s, 0, progress), "NOT PUBLISHED"));
  assert(access(engines[0].path, F_OK));

  // 2. Transient faults (short + corrupt) trigger automatic retry and succeed on 3rd attempt.
  assert(!engine_install(&s, 0, progress));
  assert(!strcmp(engine_install(&s, 0, progress), "KEPT EXISTING"));

  // 3. Three consecutive corruptions exhaust retries cleanly with rollback.
  assert(!strcmp(engine_install(&s, 1, progress), "BAD FILE OR HASH"));
  assert(access(engines[1].path, F_OK));

  // 4. Three consecutive bad-length/short responses exhaust retries cleanly with rollback.
  assert(!strcmp(engine_install(&s, 1, progress), "TRANSFER FAILED"));
  assert(access(engines[1].path, F_OK));

  // 5. Cancel mid-stream rolls back immediately without retrying.
  cancel = 1;
  assert(!strcmp(engine_install(&s, 1, progress), "CANCELLED"));
  assert(access(engines[1].path, F_OK));
  stopped = cancel = 0;

  puts("404 skip, transient retry recovery, retry exhaustion, rollback and cancel passed");

  // 6. Install remaining 30 engines over GitHub HTTPS redirect flow.
  for (int i = 1; i < ENGINE_COUNT; i++) {
    assert(!engine_install(&s, i, progress));
    assert(!strcmp(engine_install(&s, i, progress), "KEPT EXISTING"));
    printf("Verified %s %u\n", engines[i].path, engines[i].size);
  }
  assert(!engine_scan(&s, progress));

  // 7. Remove 6 sibling destinations (4 TATE pairs + GameGear/SMS + MSX/MSX2) and verify offline copy.
  int peers[] = {12, 13, 14, 15, 21, 23};
  for (int k = 0; k < 6; k++)
    assert(!unlink(engines[peers[k]].path));
  assert(engine_scan(&s, progress) == 6);
  for (int k = 0; k < 6; k++) {
    assert(s.peer[peers[k]] >= 0);
    assert(!engine_install(&s, peers[k], progress));
  }
  assert(!engine_scan(&s, progress));
  puts("Populated rescan, six offline sibling copies including four TATE routes passed");
}
