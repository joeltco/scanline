#pragma once
#include "wiiware.h"
#include "video_data.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *video_code(uint64_t tid)
{
	const channel_t *game = channel_by_tid(tid);
	if (!game) return "INVALID WIIWARE ID";
	const unsigned char *data;
	size_t size;
	if (!strcmp(game->id, "WR9E")) { data = WR9E; size = sizeof WR9E; }
	else if (!strcmp(game->id, "WRXE")) { data = WRXE; size = sizeof WRXE; }
	else if (!strcmp(game->id, "WF4E")) { data = WF4E; size = sizeof WF4E; }
	else return "NO VIDEO PATCH";

	char path[32];
	snprintf(path, sizeof path, "sd:/codes/%.4s.gct", game->id);
	FILE *f = fopen(path, "rb");
	if (!f && errno == ENOENT) {
		if (mkdir("sd:/codes", 0777) && errno != EEXIST) return "CHECK SD CODES FOLDER";
		int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
		if (fd < 0) return "CANNOT CREATE VIDEO GCT";
		ssize_t written = write(fd, data, size);
		if (close(fd) || written != (ssize_t)size) return "VIDEO GCT WRITE FAILED";
		f = fopen(path, "rb");
	}
	if (!f) return "CANNOT READ VIDEO GCT";
	unsigned char buf[160];
	int ok = size <= sizeof buf && fread(buf, 1, size, f) == size &&
	         fgetc(f) == EOF && !ferror(f) && !memcmp(buf, data, size);
	fclose(f);
	return ok ? NULL : "GCT CONFLICT - CHECK CODES";
}
