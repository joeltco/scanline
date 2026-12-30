#pragma once
// Set only in a reviewed signed build. Never read a destination from SD.
#ifndef REPORT_HOST
#define REPORT_HOST ""
#endif
#define REPORT_CAP 128
typedef struct {
  char build[28 + 1];
  unsigned exception, pc, lr, frame[3];
} Report;
int report_latest(Report *);
int report_send(const Report *);
