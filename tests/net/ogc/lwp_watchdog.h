static uint64_t gettime(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec*1000000000 + ts.tv_nsec;
}
#define ticks_to_millisecs(t) ((t)/1000000)
