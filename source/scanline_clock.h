#ifndef SCANLINE_CLOCK_H
#define SCANLINE_CLOCK_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

/* Current US rules. At the spring transition it's 07:00 UTC, in fall 06:00. */
static inline int eastern_offset(const struct tm *utc)
{
	int month = utc->tm_mon + 1;
	int sunday = utc->tm_mday - utc->tm_wday;
	bool daylight = month > 3 && month < 11;
	if (month == 3)
		daylight = sunday >= 8 && (utc->tm_wday || utc->tm_hour >= 7 || sunday >= 15);
	if (month == 11)
		daylight = sunday < 1 || (sunday <= 7 && !utc->tm_wday && utc->tm_hour < 6);
	return daylight ? -4 : -5;
}

static inline bool sntp_decode(const uint8_t *reply, size_t size, const uint8_t cookie[8],
                               uint64_t *unix_ms)
{
	if (size < 48 || (reply[0] >> 6) == 3 || (reply[0] & 7) != 4 ||
	    ((reply[0] >> 3) & 7) < 3 || ((reply[0] >> 3) & 7) > 4 ||
	    !reply[1] || reply[1] > 15 || memcmp(reply + 24, cookie, 8)) return false;
	uint64_t stamp = 0;
	for (int i = 40; i < 48; i++) stamp = (stamp << 8) | reply[i];
	if (!stamp) return false;
	/* Unsigned subtraction unfolds the 2036 wrap into the Unix era 1970-2106. */
	uint32_t seconds = (uint32_t)(stamp >> 32) - 2208988800u;
	if (seconds < 1704067200u) return false;
	*unix_ms = seconds * 1000ULL + (((uint32_t)stamp * 1000ULL) >> 32);
	return true;
}
#endif
