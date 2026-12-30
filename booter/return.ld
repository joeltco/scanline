ENTRY(return_start)
SECTIONS {
    . = 0x80001800;
    .start : { *(.start) }
    .text : { *(.text*) }
    .rodata : { *(.rodata*) }
    ASSERT(. <= 0x80003000, "reload stub overlaps system memory")
}
