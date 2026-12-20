@ RISC OS display services, screen clearing and keyboard input.
.set OS_WriteC, 0
.set OS_Byte, 6
.set OS_ChangeDynamicArea, 42
.set OS_ReadModeVariable, 53
.set OS_RemoveCursors, 54
.set OS_ReadDynamicArea, 92

        .section .text, "ax"

        .global screen_start
        .global screen_page_1
        .global screen_page_2

@ ====== VDU SETUP =====
@ Set the display to Mode 13 and disable the screen cursor.

        .global  vdu_setup
vdu_setup:
        @ Only enable OS_WriteC VDU output through OS_Byte_3
        MOV r0,#3
        MOV r1,#84
        SWI OS_Byte

        @ Set Mode 13
        MOV r0,#22 @ VDU 22
        SWI OS_WriteC
        MOV r0,#13 @ 256 color mode
        SWI OS_WriteC
        SWI OS_RemoveCursors

        MOVS pc,lr

@ ====== RESERVE SCREEN BANKS =====
@ Reserve 2 banks of screen memory

        .global  reserve_screen_banks
reserve_screen_banks:
        MVN r0,#0 @ -1 to get current screen mode
        MOV r1,#7 @ Number of bytes for entire screen
        SWI OS_ReadModeVariable

        MOV r3,#2   @ Double buffered (2 banks)
        MUL r1,r2,r3 @ Double the number of bytes for 1 screen
        MOV r2,r1

        MOV r0,#2 @ Read area 2 (aka screen area)
        SWI OS_ReadDynamicArea

        SUB r1,r2,r1 @ Subtract 2 screens from total available memory
        MOV r0,#2
        SWI OS_ChangeDynamicArea
        MOVS pc,lr

@ ====== SWITCH SCREEN BANK =====
@ Toggles the current screen bank for drawing.

        .global  switch_screen_bank
switch_screen_bank:
        MOV r0,#19 @ Wait for refresh
        SWI OS_Byte

        LDR r1,screen_bank @ Load the current drawing bank and make it the visible bank
        MOV r0,#113 @ Select the visible bank
        SWI OS_Byte

        LDR r1,screen_bank @ Reload, as 113 corrupts r1
        EOR r1,r1,#3 @ Toggle drawing bank: 1 <-> 2
        STR r1,screen_bank

        CMP r1,#1
        LDREQ r2,screen_page_1
        LDRNE r2,screen_page_2
        LDR r3,=screen_start
        STR r2,[r3]

        MOV pc,lr

@ ====== SET SCREEN_START TO CURRENT (VISIBLE) BANK =====
@ screen_bank tracks the draw/back bank after switch_screen_bank, so the
@ currently visible bank is the opposite one when double-buffered.

        .global  set_screen_start_to_current_bank
set_screen_start_to_current_bank:
        LDR r1,screen_bank
        EOR r1,r1,#3 @ Visible bank is opposite the drawing bank

        CMP r1,#1
        LDREQ r2,screen_page_1
        LDRNE r2,screen_page_2
        LDR r3,=screen_start
        STR r2,[r3]

        MOV pc,lr

@ Arthur and RISC OS through 3.11 map screen memory at the top of the
@ 32 Mbyte logical RAM window. Mode 13 occupies 0x14000 bytes per bank.
screen_page_1:
        .word 0x01fd8000
screen_page_2:
        .word 0x01fec000

@ ====== CLEAR SCREEN =====
@ Clears the current screen buffer 40 bytes at a time.

        @ r0 = fill word, r1 = byte count (0 = full bank), r2 = byte offset.
        @ Count must be a multiple of 1280; clobbers r0-r3,r12,flags.
        .global clear_screen
clear_screen:
        STMFD sp!,{r4-r11}
        MOV r3, r0
        MOV r4, r0
        MOV r5, r0
        MOV r6, r0
        MOV r7, r0
        MOV r8, r0
        MOV r9, r0
        MOV r10, r0
        MOV r11, r0

        CMP r1,#0
        LDREQ r12,screen_max
        MOVNE r12,r1 @ Max passed in
        LDR r1,=screen_start
        LDR r1, [r1]
        CMP r2,#0 @ Offset passed in
        ADDNE r1,r1,r2
        ADD r12, r1, r12
        MOV r2,r0
CSloop:
        @ Write 10 words at a time till max
        .rept 32
        STMEA r1!,{r2-r11}
        .endr
        CMP r1,r12
        BLT CSloop

        LDMFD sp!,{r4-r11}
        MOV pc,lr

screen_bank:
                .word 1          @ Initial screen bank index

screen_max:
                .word 0x14000

        .global key_press @ key_press(int keycode);
key_press:
        EOR r1,r0,#128
        MOV r0,#121
        SWI OS_Byte
        MOV r0,r1 @ r0 contains either 0xFF or 0x00
        MOV pc,lr

        @ game_key_poll: r0 = GAME_KEY_* held mask; clobbers r1-r3,r12,flags.
        @ OS_Byte 121 scans from r1 upwards, returning 255 when none is down.
        @ Start at the first control; the first scan doubles as the idle test.
        @ PRM: https://www.riscos.com/support/developers/prm/charinput.html
        .global game_key_poll
game_key_poll:
        MOV r0,#121
        MOV r1,#25
        SWI OS_Byte
        CMP r1,#121
        MOVHI r0,#0
        MOVHI pc,lr

        STMFD sp!,{r4}
        ADR r4,game_key_scan_table
        SUB r4,r4,#(25*2)
        MOV r3,#0
        MOV r12,#1
game_key_scan_next:
        ADD r2,r4,r1,LSL#1
        LDRB r1,[r2,#1]        @ Next supported key, skipping irrelevant gaps.
        LDRB r2,[r2]           @ Bit index; shift by 32 discards unrelated keys.
        ORR r3,r3,r12,LSL r2
        CMP r1,#128            @ Never enter OS_Byte 121's single-key mode.
        BEQ game_key_scan_done
        SWI OS_Byte            @ r0, r3, r4 and r12 are preserved by this call.
        CMP r1,#121
        BLS game_key_scan_next
game_key_scan_done:
        MOV r0,r3
        LDMFD sp!,{r4}
        MOV pc,lr

        @ Two bytes per code 25..121: action bit index, next supported code.
        @ At most ten scans even with every key held; no writable state.
        .set game_key_previous,25
        .macro game_key_entry code,bit,next
        .rept \code-game_key_previous
        .byte 32,\code
        .endr
        .byte \bit,\next
        .set game_key_previous,\code+1
        .endm
game_key_scan_table:
        game_key_entry 25,0,35    @ Left
        game_key_entry 35,1,41    @ T
        game_key_entry 41,2,57    @ Down
        game_key_entry 57,3,65    @ Up
        game_key_entry 65,4,97    @ A
        game_key_entry 97,5,98    @ Z
        game_key_entry 98,6,101   @ Space
        game_key_entry 101,7,112  @ M
        game_key_entry 112,8,121  @ Escape
        game_key_entry 121,9,128  @ Right
        .purgem game_key_entry
        .balign 4

        .ltorg
