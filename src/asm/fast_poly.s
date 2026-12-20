        .section .text, "ax"

        .global fog_table
        .global screen_start
        .global grad_table

        .global fill_triangle @ fill_triangle(int triList, int color);
fill_triangle:
        STMFD sp!,{r1,r4-r12,r14}

        LDR r12,=fog_table
        ADD r12,r12,r1,LSL#2      @ Load the fog value
        LDR r12,[r12]

        LDMFD r0!,{r1,r2}
        ADD   r0,r0,#4
        LDMFD r0!,{r3,r4}
        ADD   r0,r0,#4
        LDMFD r0,{r5,r6}

        @ Sort V0-V2 by Y, tiebreak by X (ensures A is leftmost at top Y)
        CMP r2,r4
        CMPEQ r1,r3
        MOVGT r7,r1
        MOVGT r1,r3
        MOVGT r3,r7
        MOVGT r7,r2
        MOVGT r2,r4
        MOVGT r4,r7

        CMP r2,r6
        CMPEQ r1,r5
        MOVGT r7,r1
        MOVGT r1,r5
        MOVGT r5,r7
        MOVGT r7,r2
        MOVGT r2,r6
        MOVGT r6,r7

        CMP r4,r6
        MOVGT r7,r3
        MOVGT r3,r5
        MOVGT r5,r7
        MOVGT r7,r4
        MOVGT r4,r6
        MOVGT r6,r7

        TST r2,#1
        MOVEQ r14,r12,ROR#8
        MOVNE r14,r12

        LDR r0,=grad_table

        @ --- Compute edge gradient A->B ---
        SUBS r11,r3,r1
        ADDPL r11,r0,r11,LSL#2
        SUBMI r11,r0,r11,LSL#2
        ADD r11,r11,r4,LSL#9
        LDR r11,[r11,-r2,LSL#9]
        RSBMI r11,r11,#640<<16

        @ --- Compute edge gradient A->C ---
        SUBS r12,r5,r1
        ADDPL r12,r0,r12,LSL#2
        SUBMI r12,r0,r12,LSL#2
        ADD r12,r12,r6,LSL#9
        LDR r12,[r12,-r2,LSL#9]
        RSBMI r12,r12,#640<<16

        @ --- Compute edge gradient B->C ---
        SUBS r10,r5,r3
        ADDPL r10,r0,r10,LSL#2
        SUBMI r10,r0,r10,LSL#2
        SUB r7,r6,r4
        STR r7,[sp,#-4]
        ADD r10,r10,r6,LSL#9
        LDR r10,[r10,-r4,LSL#9]
        RSBMI r10,r10,#640<<16

        SUB r3, r3, r1          @ r3 = xB - xA (for flat-top init)

        ADD r1,r1,r2,LSL#6
        ADD r1,r1,r2,LSL#8

        @ Swap gradients so left < right; store bottom-phase gradients in L/R order
        CMP r11,r12
        STRLE r10,[sp,#-8]
        STRLE r12,[sp,#-12]
        STRGT r12,[sp,#-8]
        STRGT r10,[sp,#-12]
        MOVGT r7,r12
        MOVGT r12,r11
        MOVGT r11,r7

        @ r10 = fb_pos, r8 = color (matching FNquadra R10/R8 roles)
        LDR r7,=screen_start
        LDR r7,[r7]
        ADD r10,r7,r1
        MOV r8,r14,ROR#8

        @ r5 = Fill - 8 for ADDGT pc loop-back
        ADR r5, Fill
        SUB r5, r5, #8

        SUBS r9, r4, r2
        MOV r1, #0x8000
        MOV r2, #0x8000
        BEQ FlatTopInit

        @ --- Top phase ---
        MOV r6, pc
        B Fill
        B SkipTop

FlatTopInit:
        ORR r2, r2, r3, LSL #16
SkipTop:
        LDR r9,[sp,#-4]
        CMP r9, #0
        BEQ EdgeListEnd

        LDR r7,[sp,#-8]
        CMP r7,r11
        MOVNE r11,r7
        MOVNE r1,r1,ASR#16
        MOVNE r1,r1,ASL#16
        ORRNE r1,r1,#0x8000

        LDR r7,[sp,#-12]
        CMP r7,r12
        MOVNE r12,r7
        MOVNE r2,r2,ASR#16
        MOVNE r2,r2,ASL#16
        ORRNE r2,r2,#0x8000

        @ --- Bottom phase ---
        MOV r6, pc
        B Fill
        B EdgeListEnd

@ Sort two (x, y) pairs by y, then x. Expands inline; temp is clobbered.
        .macro SORT_XY xa, ya, xb, yb, temp
        CMP \ya,\yb
        CMPEQ \xa,\xb
        MOVGT \temp,\xa
        MOVGT \xa,\xb
        MOVGT \xb,\temp
        MOVGT \temp,\ya
        MOVGT \ya,\yb
        MOVGT \yb,\temp
        .endm

@ grad_table slope P->Q, as fill_triangle: r0 = grad_table, |dx|,dy < 128.
@ Bit 31 clear; a zero-dy row reads larger than any real slope.
        .macro GRADIENT res, xq, yq, xp, yp
        SUBS \res,\xq,\xp
        ADDPL \res,r0,\res,LSL#2
        SUBMI \res,r0,\res,LSL#2
        ADD \res,\res,\yq,LSL#9
        LDR \res,[\res,-\yp,LSL#9]
        RSBMI \res,\res,#640<<16
        .endm

@ Segment change: an edge that changes restarts at its accumulated integer
@ x + 0.5, exactly as fill_triangle's bottom phase does.
        .macro QUAD_EDGES left, right
        CMP \left,r11
        MOVNE r11,\left
        MOVNE r1,r1,ASR#16
        MOVNE r1,r1,ASL#16
        ORRNE r1,r1,#0x8000
        CMP \right,r12
        MOVNE r12,\right
        MOVNE r2,r2,ASR#16
        MOVNE r2,r2,ASL#16
        ORRNE r2,r2,#0x8000
        .endm

        .global fill_quad @ fill_quad(int quadList, int color);
        @ r0 = four v3d_t (x, y; z ignored), convex, either winding
        @ r1 = colour index (pushed; reloaded from [sp])
        @ Contract as fill_triangle: all vertices in x [32,288), y [0,200),
        @ bounding box under 128 both ways (grad_table).
        @ Port of Aldebaran's PutQuadra: sort by (y, x) so A is the top-left
        @ vertex and D the bottom, read AB/AC/AD/CD and BD or BC from
        @ grad_table (5 lookups, 6 for two triangles), classify B and C by
        @ slope against AD, then drain up to three trapezoids through Fill:
        @ one call and one span per row instead of two of each. A zero-dy AB
        @ reads as the largest slope, so a flat-top B always lands right.
        @ Segments 2 and 3 wait below sp as {L, R, h} at [sp,#-12] and
        @ [sp,#-24], like fill_triangle's [sp,#-4..-12]: IRQs use their own
        @ stack. PutQuadra's PC-relative scratch and clip path are dropped;
        @ clipped quads use fill_quad_edge_lists.
fill_quad:
        STMFD sp!,{r1,r4-r12,r14}
        LDMIA r0!,{r1,r2,r3}            @ z words land in r3/r5/r7 and are
        LDMIA r0!,{r3,r4,r5}            @ overwritten by the next vertex
        LDMIA r0!,{r5,r6,r7}
        LDMIA r0,{r7,r8}

        SORT_XY r1,r2,r3,r4,r9          @ (0,1),(2,3),(0,2),(1,3),(1,2)
        SORT_XY r5,r6,r7,r8,r9
        SORT_XY r1,r2,r5,r6,r9
        SORT_XY r3,r4,r7,r8,r9
        SORT_XY r3,r4,r5,r6,r9

        CMP r8,r2
        BEQ EdgeListEnd                 @ No rows

        SUB r9,r6,r4
        STR r9,[sp,#-4]                 @ h2 = yC - yB
        SUB r9,r8,r6
        STR r9,[sp,#-16]                @ h3 = yD - yC

        LDR r0,=grad_table
        GRADIENT r9,r3,r4,r1,r2         @ AB
        GRADIENT r10,r5,r6,r1,r2        @ AC
        GRADIENT r11,r7,r8,r1,r2        @ AD
        GRADIENT r12,r7,r8,r5,r6        @ CD

        CMP r9,r11
        BGE QuadBRight
        CMP r10,r11
        BLT QuadBothLeft
        GRADIENT r14,r7,r8,r3,r4        @ B left, C right: A-B-D | A-C-D
        STR r14,[sp,#-12]               @ L2 = BD
        STR r10,[sp,#-8]                @ R2 = AC
        STR r14,[sp,#-24]               @ L3 = BD
        STR r12,[sp,#-20]               @ R3 = CD
        MOV r11,r9                      @ L1 = AB
        MOV r12,r10                     @ R1 = AC
        B QuadDraw
QuadBothLeft:
        GRADIENT r14,r5,r6,r3,r4        @ A-B-C-D | A-D
        STR r14,[sp,#-12]               @ L2 = BC
        STR r11,[sp,#-8]                @ R2 = AD
        STR r12,[sp,#-24]               @ L3 = CD
        STR r11,[sp,#-20]               @ R3 = AD
        MOV r12,r11                     @ R1 = AD
        MOV r11,r9                      @ L1 = AB
        B QuadDraw
QuadBRight:
        CMP r10,r11
        BGE QuadBothRight
        GRADIENT r14,r7,r8,r3,r4        @ B right, C left: A-C-D | A-B-D
        STR r10,[sp,#-12]               @ L2 = AC
        STR r14,[sp,#-8]                @ R2 = BD
        STR r12,[sp,#-24]               @ L3 = CD
        STR r14,[sp,#-20]               @ R3 = BD
        MOV r11,r10                     @ L1 = AC
        MOV r12,r9                      @ R1 = AB
        B QuadDraw
QuadBothRight:
        GRADIENT r14,r5,r6,r3,r4        @ A-D | A-B-C-D
        STR r11,[sp,#-12]               @ L2 = AD
        STR r14,[sp,#-8]                @ R2 = BC
        STR r11,[sp,#-24]               @ L3 = AD
        STR r12,[sp,#-20]               @ R3 = CD
        MOV r12,r9                      @ R1 = AB; L1 = AD already

QuadDraw:
        @ Flat top: the right chain starts at the last top vertex, B or C.
        CMP r6,r2
        MOVEQ r3,r5
        SUB r3,r3,r1
        SUB r9,r4,r2                    @ h1 = yB - yA

        LDR r0,[sp]
        LDR r7,=fog_table
        LDR r7,[r7,r0,LSL#2]
        TST r2,#1
        MOVEQ r14,r7,ROR#8
        MOVNE r14,r7
        MOV r8,r14,ROR#8

        ADD r1,r1,r2,LSL#6
        ADD r1,r1,r2,LSL#8
        LDR r7,=screen_start
        LDR r7,[r7]
        ADD r10,r7,r1

        ADR r5,Fill
        SUB r5,r5,#8
        MOV r1,#0x8000
        MOV r2,#0x8000
        CMP r9,#0
        ORREQ r2,r2,r3,LSL#16
        BEQ QuadSegment2
        MOV r6,pc
        B Fill
QuadSegment2:
        LDMDB sp,{r3,r7,r9}             @ L2 R2 h2
        CMP r9,#0
        BEQ QuadSegment3
        QUAD_EDGES r3,r7
        MOV r6,pc
        B Fill
QuadSegment3:
        SUB r0,sp,#12
        LDMDB r0,{r3,r7,r9}             @ L3 R3 h3
        CMP r9,#0
        BEQ EdgeListEnd
        QUAD_EDGES r3,r7
        ADR r6,EdgeListEnd              @ Last segment returns to the epilogue
        B Fill

@ ==================== Integrated fill + scanline loop ====================
@ Modelled on FNquadra's fill routine (unclipped path).
@ Loop-back via ADDGT pc, r5, #8 (r5 = Fill - 8).
@ Exit via MOV pc, r6 when scan_count reaches 0.
Fill:
        ADD r1,r1,r11
        ADD r2,r2,r12
        MOV r0,r2,LSR#16
        SUB r0,r0,r1,LSR#16
        ADD r4,r10,r1,LSR#16

        RSBS r7, r0, #7
        BPL drawLittle

superFill:
        @ Word-align r4: write 1-3 leading bytes
        MOVS r7, r4, LSL#30
        BEQ noBound

        EORS r7, r7, r7, LSL#1
        SUB r0, r0, r7, LSR#30

        STRCCB r8, [r4], #1
        STRMIB r14, [r4], #1
        STRB   r8, [r4], #1
noBound:
        MOV r8, r8, ROR#8

        @ Wide spans: drain 120-byte blocks before entering the sled
wideSpan:
        SUBS r7, r0, #128
        BLT sled
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        SUB r0, r0, #120
        B wideSpan

sled:
        @ Jump into STMIA sled (16 entries, first unreachable via PC+8 = 15 usable)
        RSB r7, r0, #15*8+7
        ADD pc, pc, r7, LSR#1
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}
        STMIA r4!, {r8, r14}

        MOV r14, r14, ROR#8

        @ Tail: remaining 0-7 bytes via bit decomposition of r0
        TST r0, #4
        STRNE r8, [r4], #4
        TST r0, #2
        STRNEB r8, [r4], #1
        STRNEB r14, [r4], #1
        TST r0, #1
        STRNEB r8, [r4]

        SUBS r9, r9, #1
        ADDGT pc, r5, #8
        MOV pc, r6

drawLittle:
        MOV r8, r8, ROR#8
        MOV r14, r14, ROR#8
        TST r4, #1
        ADDNE r7, r7, #10       @ odd address: jump into Table 2 (R14-first)
        SUBS r9, r9, #1
        ADD pc, pc, r7, LSL#2   @ Table 1 (even): R8 at byte 0; Table 2 (odd): R14 at byte 0
        MOV r0, r0
        STRB r8,  [r4, #6]
        STRB r14, [r4, #5]
        STRB r8,  [r4, #4]
        STRB r14, [r4, #3]
        STRB r8,  [r4, #2]
        STRB r14, [r4, #1]
        STRB r8,  [r4, #0]
        ADDGT pc, r5, #8
        ADDGT pc, r5, #8
        MOV pc, r6
        STRB r14, [r4, #6]
        STRB r8,  [r4, #5]
        STRB r14, [r4, #4]
        STRB r8,  [r4, #3]
        STRB r14, [r4, #2]
        STRB r8,  [r4, #1]
        STRB r14, [r4, #0]
        ADDGT pc, r5, #8
        ADDGT pc, r5, #8
        MOV pc, r6

EdgeListEnd:
        LDMFD sp!,{r1,r4-r12,r14}
        MOV pc,lr
