# Called after the emulator has shut down. No SD, IOS or child stack needed.
.section .start,"ax"
.global return_start
return_start:
    b 1f
    .ascii "STUBHAXX"
    .ascii "M240"
1:  mfmsr 3
    rlwinm 3,3,0,17,15
    ori 3,3,0x2000
    mtmsr 3
    isync
    lis 1,0x933e
    stwu 1,-64(1)
    lis 3,0x9334
    bl load_dol_image
    mtctr 3
    bctr
