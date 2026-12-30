#include "../source/launch.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int current;
static int report(const char *path, const char *title)
{
    command_t cmd = {0};
    assert(game_command(&cmd, current, path));
    printf("%s\t%s\t%s\n", path, cmd.bytes, title ? title : "");
    return 1;
}

int main(int argc, char **argv)
{
    detect_fce_folders();
    if (argc == 2 && !strcmp(argv[1], "setup")) return !setup_defaults();
    for (current=0; current<CORES; ++current) {
        if (current == WIIWARE) continue;
        for (int i=0; !i || folder_name(current,i); ++i) {
            if (current == ARCADE && i != 1) continue;
            assert(!scan_roms(current,i,report));
        }
    }
}
