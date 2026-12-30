/* Copyright 2011 Dimok
   This code is licensed to you under the terms of the GNU GPL, version 2;
   see file COPYING or http://www.gnu.org/licenses/old-licenses/gpl-2.0.txt  */
#include <gccore.h>
#include <stdio.h>
#include <stdarg.h>
#include "string.h"

#include "dolloader.h"
#include "elfloader.h"
#include "sync.h"

#include "../source/launch.h"
#define SYSTEM_ARGV				((struct __argv *)COMMAND_BASE)

void _main(void)
{
	void *exeBuffer = (void *)APP_BASE;
	u32 exeEntryPointAddress = 0;
	entrypoint exeEntryPoint;

	if(valid_elf_image(exeBuffer) == 1)
		exeEntryPointAddress = load_elf_image(exeBuffer);
	else
		exeEntryPointAddress = load_dol_image(exeBuffer);

	exeEntryPoint = (entrypoint)exeEntryPointAddress;
	if(!exeEntryPoint)
		return;

	if(SYSTEM_ARGV->argvMagic == ARGV_MAGIC &&
	   *(const u32 *)(exeEntryPointAddress + 4) == ARGV_MAGIC)
	{
		void *new_argv = (void *) (exeEntryPointAddress + 8);
		memcpy(new_argv, SYSTEM_ARGV, sizeof(struct __argv));
		sync_before_exec(new_argv, sizeof(struct __argv));
	}

	/* Replace inherited HBC only after shutdown. Gecko owns this area
	   for WiiWare and must never receive an emulator return stub. */
	u32 mode = *(volatile u32 *)GAME_FLAG;
	if (mode) {
		extern const u8 reload_start[], reload_end[];
		void *stub = (void *)0x80001800;
		u32 bytes = reload_end - reload_start;
		if (mode == GAME_RELOAD)
			memcpy(stub, reload_start, bytes);
		else
			memset(stub, 0, bytes);
		sync_before_exec(stub, bytes);
	}
	exeEntryPoint();
}
