#pragma once
#include <stddef.h>
#define ENGINE_COUNT 31
typedef struct {
  const char *name, *path, *sha;
  unsigned size;
} Engine;
extern const Engine engines[ENGINE_COUNT];
typedef int (*Progress)(unsigned bytes);
typedef int (*Sink)(const void *, size_t);
int engine_fetch(const char *host, const char *path, unsigned size,
                 Sink write_chunk, Progress cancel);
typedef struct {
  char host[32];
  char available[ENGINE_COUNT];
  int peer[ENGINE_COUNT]; // -1 missing, -2 occupied, otherwise verified sibling
} EngineScan;
int engine_scan(EngineScan *, Progress);
int engine_query(EngineScan *, Progress);
const char *engine_install(EngineScan *, unsigned, Progress);
