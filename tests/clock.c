#include "../source/scanline_clock.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>

int main(void)
{
	/* Compare every hour including both repeated and skipped wall hours. */
	setenv("TZ", "America/Detroit", 1);
	tzset();
	for (time_t t = 1704067200; t < 4102444800LL; t += 3600) {
		struct tm utc, local;
		gmtime_r(&t, &utc);
		localtime_r(&t, &local);
		assert(eastern_offset(&utc) * 3600 == local.tm_gmtoff);
	}
	uint8_t cookie[8] = {1,2,3}, packet[48] = {0x24,1};
	memcpy(packet + 24, cookie, 8);
	uint64_t ms;
	assert(!sntp_decode(packet, 48, cookie, &ms));
	for (uint64_t t = 1704067200; t < 4102444800LL; t += 86400) {
		uint32_t seconds = t + 2208988800u;
		for (int i = 0; i < 4; i++) packet[43-i] = seconds >> (8*i);
		packet[44] = 128;
		assert(sntp_decode(packet, 48, cookie, &ms) && ms == t*1000 + 500);
	}
	assert(!sntp_decode(packet, 47, cookie, &ms));
	packet[0] = 0xe4;
	assert(!sntp_decode(packet, 48, cookie, &ms));
	packet[0] = 0x24;
	packet[1] = 0;
	assert(!sntp_decode(packet, 48, cookie, &ms));
	packet[1] = 1;
	packet[24]++;
	assert(!sntp_decode(packet, 48, cookie, &ms));
	puts("SNTP and Eastern clock passed");
}
