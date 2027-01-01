#pragma once
#include <stddef.h>
#define ENGINE_COUNT 31
#define ENGINE_MAX_RETRIES 3
#define ENGINE_MAX_ZIP_SIZE (16u * 1024u * 1024u)
#define ENGINE_MAX_DOL_SIZE (24u * 1024u * 1024u)
enum {
  ENGINE_FETCH_FAIL = 0,
  ENGINE_FETCH_OK = 1,
  ENGINE_FETCH_NOT_FOUND = -1,
};
typedef struct {
  const char *name, *path, *sha;
  unsigned size;
  const char *buildbot; // NULL = GitHub pinned DOL; non-NULL = buildbot .dol name inside .dol.zip
} Engine;
extern const Engine engines[ENGINE_COUNT];
typedef int (*Progress)(unsigned bytes);
typedef int (*Sink)(const void *, size_t);
int engine_fetch(const char *asset, unsigned size, Sink write_chunk,
                 Progress cancel);
int engine_fetch_buildbot(const char *core_dol, unsigned max_size,
                          unsigned *out_size, Sink write_chunk,
                          Progress cancel);
typedef struct {
  int unknown; // occupied, unrecognized, never replaced
  const char *legacy[ENGINE_COUNT]; // recognized previous downloads only
  int peer[ENGINE_COUNT]; // -1 missing (HTTPS), -2 occupied, >=0 verified SD sibling
} EngineScan;
int engine_scan(EngineScan *, Progress);
const char *engine_install(EngineScan *, unsigned, Progress);
