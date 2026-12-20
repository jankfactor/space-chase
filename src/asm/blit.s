        .section .text, "ax"

        .extern screen_page_1
        .extern screen_page_2

radar_data:
.incbin "bin/hud.bin"

logo_data:
.incbin "bin/space-chase.bin"

        .balign 4
jankfactor_data:
.incbin "bin/jankfactor.bin"
        .if (. - jankfactor_data) != (128 * 102)
        .error "Jankfactor bitmap must be 128x102"
        .endif

        @ White logo rows at (96,77), or a red/cyan glitch on cleared rows.
        @ r0=first source row, r1=count (>0, row+count<=102),
        @ r2=NULL for white, or count even cyan X offsets in [-20,20].
        @ r3=whole-logo X offset in [-1,1].
        @ Red uses exactly half the cyan offset; overlaps OR to white.
        @ Clears x=72..247 for each row. Clobbers r0-r3,r12,flags.
        .global blit_jankfactor_rows
blit_jankfactor_rows:
        STMFD sp!, {r4-r11,lr}
        STMFD sp!, {r3}
        MOV r11, r2
        MOV r12, r1
        LDR r1, =jankfactor_data
        ADD r1, r1, r0, LSL #7
        ADD r0, r0, r0, LSL #2
        LDR lr, =screen_start
        LDR lr, [lr]
        ADD lr, lr, r0, LSL #6
        LDR r3, =24712 @ 77 * 320 + 72
        ADD lr, lr, r3
1:
        MOV r0, lr
        MOV r2, #0
        MOV r3, #0
        MOV r4, #0
        MOV r5, #0
        MOV r6, #0
        MOV r7, #0
        MOV r8, #0
        MOV r9, #0
        .rept 5
        STMIA r0!, {r2-r9}
        .endr
        STMIA r0!, {r2-r5}

        CMP r11, #0
        BNE .Ljank_chromatic
        LDR r3, [sp]
        ADD r0, lr, #24
        ADD r0, r0, r3
        CMP r3, #0
        BNE .Ljank_white_shifted
        .rept 4
        LDMIA r1!, {r2-r9}
        STMIA r0!, {r2-r9}
        .endr
.Ljank_next_row:
        ADD lr, lr, #320
        SUBS r12, r12, #1
        BNE 1b
        ADD sp, sp, #4
        LDMFD sp!, {r4-r11,lr}
        MOV pc, lr

.Ljank_white_shifted:
        AND r3, r0, #3
        MOV r3, r3, LSL #3
        RSB r7, r3, #32
        BIC r0, r0, #3
        MOV r5, #0
        .rept 32
        LDR r2, [r1], #4
        ORR r6, r5, r2, LSL r3
        MOV r5, r2, LSR r7
        STR r6, [r0], #4
        .endr
        STR r5, [r0]
        B .Ljank_next_row
        .ltorg

.Ljank_chromatic:
        LDR r10, [r11], #4
        MOV r9, r1 @ Reuse this source row for cyan after red.
        LDR r3, [sp]
        ADD r0, lr, #24
        ADD r0, r0, r3
        ADD r0, r0, r10, ASR #1
        AND r3, r0, #3
        MOV r3, r3, LSL #3
        RSB r7, r3, #32
        BIC r0, r0, #3
        LDR r4, =0x17171717
        MOV r5, #0
        @ Either layer may be unaligned. Shift in registers on ARMv2;
        @ opaque stores are safe because this row was just cleared.
        .rept 32
        LDR r2, [r1], #4
        AND r2, r2, r4
        ORR r6, r5, r2, LSL r3
        MOV r5, r2, LSR r7
        STR r6, [r0], #4
        .endr
        STR r5, [r0]

        MOV r1, r9
        LDR r3, [sp]
        ADD r0, lr, #24
        ADD r0, r0, r3
        ADD r0, r0, r10
        AND r3, r0, #3
        MOV r3, r3, LSL #3
        RSB r7, r3, #32
        BIC r0, r0, #3
        MOV r5, #0
        MVN r4, r4 @ Cyan bits are disjoint from red; OR equals addition.
        .rept 32
        LDR r2, [r1], #4
        AND r2, r2, r4
        ORR r6, r5, r2, LSL r3
        MOV r5, r2, LSR r7
        LDR r8, [r0]
        ORR r6, r6, r8
        STR r6, [r0], #4
        .endr
        LDR r8, [r0]
        ORR r8, r8, r5
        STR r8, [r0]
        B .Ljank_next_row
        .ltorg

        @ 128 x 32 = 4096 bytes
        @ r0 = screen start pointer
        .global blit_hud
blit_hud:
        STMFD sp!, {r4-r11}

        LDR r0, =screen_start
        LDR r0, [r0] @ Load the actual screen start pointer
        @ Add (320 x 200) to the screen start pointer to get to the radar area
        @ 320 x 200 = 64000 bytes for the main screen
        LDR r1, HUDScreenOffset
        ADD r0, r0, r1

        @ 32 quads per line
        LDR r1, =radar_data @ Source pointer (radar bitmap)
        MOV r12, #56 @ Height of the radar

1:
        LDMIA r1!,{r2-r11} @ 32 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 32 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 32 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 32 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 32 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 32 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 32 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 32 pixels at a time
        STMEA r0!,{r2-r11}
        @ ADD r0, r0, #320

        SUBS r12, r12, #1 @ Decrement the height counter
        BNE 1b

        LDMFD sp!, {r4-r11}
        MOV pc, lr

        @ HUD bar entry points write both fixed Mode 13 screen pages.
        @ r0 = unscaled shield, hull, or 16.16 speed value
        @ clobbers r0-r3, r12; no stack traffic
        .global draw_player_shield
draw_player_shield:
        MOV r0, r0, LSR #2
        MOV r1, #203
        LDR r2, HUDShieldOffset
        B draw_hud_bar_both

        .global draw_player_hull
draw_player_hull:
        MOV r0, r0, LSR #2
        MOV r1, #99
        LDR r2, HUDHullOffset
        B draw_hud_bar_both

        @ Target hull: r0 = hits remaining, <= 16. Two pixels per hit, so the
        @ bar is countable and a boat's reads longer than an interceptor's.
        .global draw_target_hull
draw_target_hull:
        MOV r0, r0, LSL #1
        MOV r1, #99
        LDR r2, HUDTargetHullOffset
        B draw_hud_bar_both

        .global draw_player_speed
draw_player_speed:
        MOV r0, r0, ASR #12
        MOV r1, #119
        LDR r2, HUDSpeedOffset

draw_hud_bar_both:
        LDR r3, =screen_page_1
        LDR r3, [r3]
        ADD r3, r3, r2
        LDR r12, =screen_page_2
        LDR r12, [r12]
        ADD r2, r12, r2

        MOVS r12, r0
        BEQ 2f
1:
        STRB r1, [r3], #1
        STRB r1, [r3, #319]
        STRB r1, [r2], #1
        STRB r1, [r2, #319]
        SUBS r12, r12, #1
        BNE 1b

2:
        RSB r12, r0, #32
        CMP r12, #0
        MOVEQ pc, lr
        MOV r1, #0
3:
        STRB r1, [r3], #1
        STRB r1, [r3, #319]
        STRB r1, [r2], #1
        STRB r1, [r2, #319]
        SUBS r12, r12, #1
        BNE 3b
        MOV pc, lr

HUDShieldOffset:
        .word 67450 @ 210 * 320 + 250
HUDHullOffset:
        .word 69050 @ 215 * 320 + 250
HUDSpeedOffset:
        .word 70650 @ 220 * 320 + 250
HUDTargetHullOffset:
        .word 67240 @ 210 * 320 + 40

        @ Set the 4x2 target indicator on both Mode 13 pages.
        @ r0 = zero if unselected, nonzero if selected; clobbers r0-r3
        .global draw_player_target
draw_player_target:
        CMP r0, #0
        LDRNE r0, HUDTargetColour
        LDR r1, HUDTargetOffset
        LDR r2, =screen_page_1
        LDR r2, [r2]
        ADD r2, r2, r1
        LDR r3, =screen_page_2
        LDR r3, [r3]
        ADD r3, r3, r1
        @ Aligned four-pixel rows, separated by the 320-byte screen stride.
        STR r0, [r2]
        STR r0, [r2, #320]
        STR r0, [r3]
        STR r0, [r3, #320]
        MOV pc, lr

HUDTargetColour:
        .word 0x63636363
HUDTargetOffset:
        .word 68852 @ (200 + 15) * 320 + 52

        @ Clear one 12x5 missile icon on both Mode 13 pages.
        @ r0 = spent missile index, 0..4 from top to bottom; no clipping
        @ clobbers r0-r3, r12; no stack traffic
        .global clear_player_missile
clear_player_missile:
        ADD r0, r0, r0, LSL #2
        ADD r0, r0, r0, LSL #2
        LDR r1, HUDMissileOffset
        ADD r0, r1, r0, LSL #6 @ (200 + 10 + index*5)*320 + 76
        LDR r3, =screen_page_1
        LDR r3, [r3]
        ADD r3, r3, r0
        LDR r12, =screen_page_2
        LDR r12, [r12]
        ADD r12, r12, r0
        MOV r0, #0
        MOV r1, #0
        MOV r2, #0

        @ x=76 is word-aligned. Exact width avoids erasing the HUD surround.
        .rept 5
        STMIA r3, {r0-r2}
        ADD r3, r3, #320
        STMIA r12, {r0-r2}
        ADD r12, r12, #320
        .endr
        MOV pc, lr

HUDMissileOffset:
        .word 67276 @ 210 * 320 + 76

        @ 128 x 32 = 4096 bytes
        @ r0 = screen start pointer
        .global blit_radar
blit_radar:
        STMFD sp!, {r4-r11}

        LDR r0, =screen_start
        LDR r0, [r0] @ Load the actual screen start pointer
        @ Add (320 x 200) to the screen start pointer to get to the radar area
        @ 320 x 200 = 64000 bytes for the main screen
        LDR r1, RadarScreenOffset
        ADD r0, r0, r1

        @ HUD is 320 bytes wide; radar window starts at x=96 and is 128x32.
        LDR r1, =radar_data @ Source pointer (radar bitmap)
        ADD r1, r1, #96
        MOV r12, #32 @ Height of the radar

1:
        LDMIA r1!,{r2-r11} @ 40 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 40 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 40 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r3} @ Last 8 pixels of the line
        STMEA r0!,{r2-r3}
        ADD r0, r0, #192
        ADD r1, r1, #192

        SUBS r12, r12, #1 @ Decrement the height counter
        BNE 1b

        LDMFD sp!, {r4-r11}
        MOV pc, lr


        @ 320 x 48
        @ r0 = screen start pointer
        .global blit_logo
blit_logo:
        STMFD sp!, {r4-r11}

        @ 32 quads per line
        LDR r0, =screen_start
        LDR r0, [r0] @ Load the actual screen start pointer
        LDR r1, =logo_data @ Source pointer (logo bitmap)
        MOV r12, #48 @ Height of the logo

1:
        LDMIA r1!,{r2-r11} @ 40 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 40 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 40 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 40 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 40 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 40 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 40 pixels at a time
        STMEA r0!,{r2-r11}
        LDMIA r1!,{r2-r11} @ 40 pixels at a time
        STMEA r0!,{r2-r11}

        SUBS r12, r12, #1 @ Decrement the height counter
        BNE 1b

        LDMFD sp!, {r4-r11}
        MOV pc, lr

        @ r0 = pointer to v3d_t struct with radar position (viewspace x,y,z fixed)
        @ r1 = signature colour; clobbers r0-r3, r12
        .global add_signature
add_signature:
        STMFD sp!, {r4-r6}
        MOV r6, r1

        LDMIA r0, {r1-r3}       @ r1=x r2=y r3=z

        @ Manhattan XZ range in radar units.  Bias reciprocal lookup 
        @ by 64 so falloff is more gradual towards edge of radar
        @ height *= 64 / (64 + |x| + |z|).
        MOV r4, r1, ASR #18
        CMP r4, #0
        RSBLT r4, r4, #0
        MOV r5, r3, ASR #20
        CMP r5, #0
        RSBLT r5, r5, #0
        ADD r4, r4, r5
        ADD r4, r4, #64
        CMP r4, #1024
        MOVGE r4, #1024
        SUBGE r4, r4, #1

        @ --- X: fake-log compress |offset| then centre on col 160 (radar 128 wide) ---
        @ One extra bit of near-origin gain separates close signatures;
        @ the existing compression and cap retain the same screen bounds.
        MOV r1, r1, ASR #19     @ signed pixel offset from screen centre
        CMP r1, #0
        RSBLT r12, r1, #0
        MOVGE r12, r1         @ r12 = abs(offset)
        CMP r12, #32
        SUBGT r0, r12, #32
        SUBGT r12, r12, r0, ASR #1
        CMP r12, #60
        MOVGT r12, #60
        CMP r1, #0
        RSBLT r12, r12, #0     @ restore sign
        ADD r1, r12, #160      @ absolute column

        @ --- Z: symmetric depth compression around radar centre row 216. ---
        @ Keep the doubled near-origin gain, halve offsets beyond 8 rows,
        @ then cap the radar-plane position to rows 201..231.
        MOV r3, r3, ASR #21
        CMP r3, #0
        RSBLT r12, r3, #0
        MOVGE r12, r3           @ r12 = abs(depth)
        CMP r12, #8
        SUBGT r0, r12, #8
        SUBGT r12, r12, r0, ASR #1
        CMP r12, #15
        MOVGT r12, #15
        CMP r3, #0
        RSBLT r12, r12, #0     @ restore depth sign
        RSB r3, r12, #216

        @ --- Y: stalk from the radar plane to the ship ---
        MOVS r2, r2, ASR #20
        LDR r5, =one_over_table
        LDR r5, [r5, r4, LSL #2]
        MUL r2, r5, r2
        MOVS r2, r2, ASR #10
        SUBLT r2, r3, r2
        MOVLT r5, r2            @ below: ship is at bottom of stalk
        SUBGE r3, r3, r2
        ADDGE r2, r3, r2
        MOVGE r5, r3            @ above: ship is at top of stalk
        MOV r4, r6              @ same colour for stalk and cap

        @ Let upward stalks extend 100 rows into the 3D viewport.  The lower
        @ endpoint remains confined to the radar/HUD area.
        CMP r3, #100
        MOVLT r3, #100
        CMP r3, #231
        MOVGT r3, #231
        CMP r2, #200
        MOVLT r2, #200
        CMP r2, #231
        MOVGT r2, #231
        CMP r5, #100
        MOVLT r5, #100
        CMP r5, #231
        MOVGT r5, #231

        SUB r2, r2, r3         @ stick length in rows (>= 0)

        ADD r3, r3, r3, LSL #2
        MOV r3, r3, LSL #6     @ top row * 320

        ADD r5, r5, r5, LSL #2
        MOV r5, r5, LSL #6     @ ship row * 320

        LDR r0, =screen_start
        LDR r0, [r0]
        ADD r5, r5, r0
        ADD r5, r5, r1         @ ship end of the stalk
        ADD r0, r0, r3
        ADD r0, r0, r1

1:
        STRB r4, [r0], #1
        STRB r4, [r0], #319
        SUBS r2, r2, #1
        BGT 1b

        @ Four-pixel cap marks the ship end, as on the Elite scanner.
        STRB r4, [r5]
        STRB r4, [r5, #1]
        STRB r4, [r5, #2]
        STRB r4, [r5, #3]

        LDMFD sp!, {r4-r6}
        MOV pc, lr

        .global blit_crosshair
blit_crosshair:
        LDR r0, =screen_start
        LDR r0, [r0]

        @ Build color word: 242 (white) replicated to all 4 bytes
        MOV r1, #242
        ORR r1, r1, r1, LSL #8
        ORR r1, r1, r1, LSL #16

        @ Compute center pixel address: screen + 100*320 + 160
        MOV r2, #100
        ADD r2, r2, r2, LSL #2     @ r2 = 500
        MOV r2, r2, LSL #6         @ r2 = 32000
        ADD r0, r0, r2
        ADD r0, r0, #160           @ r0 = center pixel

        @ --- Horizontal: 8 pixels each side = 16 pixels = 4 words ---
        SUB r2, r0, #16
        MOV r3, r1
        STMIA r2, {r1, r3}
        ADD r2, r0, #8
        STMIA r2, {r1, r3}

        @ --- Vertical: 8 above + 8 below center, unrolled ---
        SUB r2, r0, #2560          @ Start 8 lines above center
        STRB r1, [r2], #-320
        STRB r1, [r2], #-320
        STRB r1, [r2], #-320
        STRB r1, [r2], #-320
        STRB r1, [r2], #-320
        STRB r1, [r2], #-320
        STRB r1, [r2], #-320
        STRB r1, [r2], #-320
        ADD r2, r0, #2560           @ Skip center (drawn by horizontal)
        STRB r1, [r2], #320
        STRB r1, [r2], #320
        STRB r1, [r2], #320
        STRB r1, [r2], #320
        STRB r1, [r2], #320
        STRB r1, [r2], #320
        STRB r1, [r2], #320
        STRB r1, [r2]

        MOV pc, lr

        @ r0 = top-left of fully visible 16x16 outline, stride 320.
        @ Colour 99; clobbers r0-r3, r12, flags. ARMv2, no stack traffic.
        .global draw_target_box_unclipped
draw_target_box_unclipped:
        MOV r1, #99
        ORR r1, r1, r1, LSL #8
        ORR r1, r1, r1, LSL #16
        ADD r2, r0, #4800
        ANDS r12, r0, #3
        BEQ .Ltarget_aligned

        @ One to three boundary bytes, then three aligned words per edge.
        STRB r1, [r0]
        STRB r1, [r2]
        STRB r1, [r0, #15]
        STRB r1, [r2, #15]
        CMP r12, #2
        STRLSB r1, [r0, #1]
        STRLSB r1, [r2, #1]
        STRHSB r1, [r0, #14]
        STRHSB r1, [r2, #14]
        CMP r12, #1
        STREQB r1, [r0, #2]
        STREQB r1, [r2, #2]
        CMP r12, #3
        STREQB r1, [r0, #13]
        STREQB r1, [r2, #13]
        RSB r12, r12, #4
        ADD r3, r0, r12
        STR r1, [r3]
        STR r1, [r3, #4]
        STR r1, [r3, #8]
        ADD r3, r2, r12
        STR r1, [r3]
        STR r1, [r3, #4]
        STR r1, [r3, #8]
        B .Ltarget_sides

.Ltarget_aligned:
        STR r1, [r0]
        STR r1, [r0, #4]
        STR r1, [r0, #8]
        STR r1, [r0, #12]
        STR r1, [r2]
        STR r1, [r2, #4]
        STR r1, [r2, #8]
        STR r1, [r2, #12]

.Ltarget_sides:
        ADD r0, r0, #320
        .rept 14
        STRB r1, [r0, #15]
        STRB r1, [r0], #320
        .endr
        MOV pc, lr

HUDScreenOffset:
        .word 64000

RadarScreenOffset:
        .word 64096
