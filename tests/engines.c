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
static int noop_sink(const void *p, size_t n) {
  (void)p;
  (void)n;
  return 1;
}
int main(void) {
  EngineScan s;
  assert(engine_scan(&s, progress) == ENGINE_COUNT);
  low = 1;
  assert(!strcmp(engine_install(&s, 0, progress), "LOW SD SPACE"));
  low = 0;

  // 0. Buildbot allowlist rejects arbitrary/traversal core names before network.
  unsigned out_sz = 0;
  assert(engine_fetch_buildbot("../evil.dol", ENGINE_MAX_ZIP_SIZE, &out_sz,
                               noop_sink, progress) == ENGINE_FETCH_FAIL);
  assert(engine_fetch_buildbot("unknown_libretro_wii.dol", ENGINE_MAX_ZIP_SIZE,
                               &out_sz, noop_sink, progress) ==
         ENGINE_FETCH_FAIL);

  // 1. GitHub 404 NOT PUBLISHED returns immediately without retrying.
  assert(!strcmp(engine_install(&s, 0, progress), "NOT PUBLISHED"));
  assert(access(engines[0].path, F_OK));

  // 2. GitHub transient faults (short + corrupt) recover on 3rd attempt.
  assert(!engine_install(&s, 0, progress));
  assert(!strcmp(engine_install(&s, 0, progress), "KEPT EXISTING"));

  // 3. GitHub 3x corrupt exhausts retries cleanly with rollback.
  assert(!strcmp(engine_install(&s, 1, progress), "BAD FILE OR HASH"));
  assert(access(engines[1].path, F_OK));

  // 4. GitHub 3x length/short/500 exhausts retries cleanly with rollback.
  assert(!strcmp(engine_install(&s, 1, progress), "TRANSFER FAILED"));
  assert(access(engines[1].path, F_OK));

  // 5. GitHub cancel mid-stream rolls back immediately without retrying.
  cancel = 1;
  assert(!strcmp(engine_install(&s, 1, progress), "CANCELLED"));
  assert(access(engines[1].path, F_OK));
  stopped = cancel = 0;

  // 6. Libretro buildbot (.dol.zip) fault & security checks on STELLA2014 (idx 9).
  assert(engines[9].buildbot && !strcmp(engines[9].buildbot, "stella2014_libretro_wii.dol"));
  // 6a. 404 NOT PUBLISHED (immediate, no retry).
  assert(!strcmp(engine_install(&s, 9, progress), "NOT PUBLISHED"));
  assert(access(engines[9].path, F_OK));
  // 6b. 3x bad/truncated ZIP -> BAD ZIP OR DOL with rollback.
  assert(!strcmp(engine_install(&s, 9, progress), "BAD ZIP OR DOL"));
  assert(access(engines[9].path, F_OK));
  // 6c. 3x path-traversal ZIP (../evil.dol) -> BAD ZIP OR DOL with rollback.
  assert(!strcmp(engine_install(&s, 9, progress), "BAD ZIP OR DOL"));
  assert(access(engines[9].path, F_OK));
  // 6d. 3x wrong-name ZIP -> BAD ZIP OR DOL with rollback.
  assert(!strcmp(engine_install(&s, 9, progress), "BAD ZIP OR DOL"));
  assert(access(engines[9].path, F_OK));
  // 6e. 3x valid ZIP containing corrupt Wii DOL header -> BAD ZIP OR DOL with rollback.
  assert(!strcmp(engine_install(&s, 9, progress), "BAD ZIP OR DOL"));
  assert(access(engines[9].path, F_OK));
  // 6f. Valid deflated .dol.zip with valid Wii DOL header succeeds & keeps existing.
  assert(!engine_install(&s, 9, progress));
  assert(!strcmp(engine_install(&s, 9, progress), "KEPT EXISTING"));

  puts("GitHub + Libretro buildbot fault, bad ZIP, traversal, corrupt DOL and cancel checks passed");

  // 7. Install all remaining missing engines (GitHub + Libretro buildbot .dol.zip).
  for (int i = 1; i < ENGINE_COUNT; i++) {
    if (i == 9)
      continue;
    assert(!engine_install(&s, i, progress));
    assert(!strcmp(engine_install(&s, i, progress), "KEPT EXISTING"));
    printf("Verified %s %s\n", engines[i].path,
           engines[i].buildbot ? "LIBRETRO" : "GITHUB");
  }
  assert(!engine_scan(&s, progress));

  // 8. Remove 6 sibling destinations (4 TATE pairs + GameGear/SMS + MSX/MSX2) and verify offline copy.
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
