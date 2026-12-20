        .text
        .align 2
        .global draw_line_unclipped
        .extern screen_start

@ r0 = int[4] {x0,y0,x1,y1}; r1 = palette index 0..255.
@ Endpoints MUST be inside x=32..287,y=0..199; both are included.
@ Canonical major-axis direction, half-error ties stay on the old minor pixel.
@ Preserves r4-r11/sp. ARMv2 only; no framebuffer reads or per-pixel clipping.
draw_line_unclipped:
        STMFD sp!, {r4-r10,lr}
        LDMIA r0, {r4-r7}
        SUBS r2, r6, r4
        RSBMI r2, r2, #0
        SUBS r3, r7, r5
        RSBMI r3, r3, #0
        CMP r2, r3
        BGE LineXMajor
        CMP r5, r7
        MOVGT r8, r4
        MOVGT r4, r6
        MOVGT r6, r8
        MOVGT r8, r5
        MOVGT r5, r7
        MOVGT r7, r8
        MOV r8, r2
        MOV r2, r3
        MOV r3, r8
        MOV r9, #320
        CMP r4, r6
        MOVLE r10, #1
        MVNGT r10, #0
        B LineAddress
LineXMajor:
        CMP r4, r6
        MOVGT r8, r4
        MOVGT r4, r6
        MOVGT r6, r8
        MOVGT r8, r5
        MOVGT r5, r7
        MOVGT r7, r8
        MOV r9, #1
        CMP r5, r7
        MOV r10, #320
        RSBGT r10, r10, #0
LineAddress:
        LDR r0, =screen_start
        LDR r0, [r0]
        ADD r0, r0, r5, LSL #8
        ADD r0, r0, r5, LSL #6
        ADD r0, r0, r4
        CMP r3, #0
        BEQ LineAxis
        CMP r2, r3
        ADDEQ r9, r9, r10
        BEQ LineFixed

        CMP r9, #1
        BNE LineGeneral
        CMP r2, #64
        BLT LineGeneral
        @ Eight-pixel runs can lose to alignment/setup. Sixteen-pixel runs
        @ won across the tested lengths/alignments; see docs/mesh-lines.md.
        CMP r2, r3, LSL #4
        BGE LineRuns
LineGeneral:
        MOV r4, r3
        MOV r3, r2
        MOV r5, r2, LSR #1
        ADD r2, r2, #1
        MOV r6, r9
        MOV r7, r10
        CMP r2, #4
        BLT LineGeneralTail
LineGeneralFour:
        .rept 4
        STRB r1, [r0], r6
        SUBS r5, r5, r4
        ADDMI r0, r0, r7
        ADDMI r5, r5, r3
        .endr
        SUB r2, r2, #4
        CMP r2, #4
        BGE LineGeneralFour
        CMP r2, #0
        BEQ LineDone
LineGeneralTail:
        STRB r1, [r0], r6
        SUBS r5, r5, r4
        ADDMI r0, r0, r7
        ADDMI r5, r5, r3
        SUBS r2, r2, #1
        BNE LineGeneralTail
        B LineDone

LineAxis:
        CMP r9, #1
        BEQ LineHorizontal
LineFixed:
        ADD r2, r2, #1
        CMP r2, #4
        BLT LineFixedTail
LineFixedFour:
        STRB r1, [r0], r9
        STRB r1, [r0], r9
        STRB r1, [r0], r9
        STRB r1, [r0], r9
        SUB r2, r2, #4
        CMP r2, #4
        BGE LineFixedFour
        CMP r2, #0
        BEQ LineDone
LineFixedTail:
        STRB r1, [r0], r9
        SUBS r2, r2, #1
        BNE LineFixedTail
        B LineDone

LineHorizontal:
        ADD r2, r2, #1
LineAlign:
        TST r0, #3
        BEQ LineWords
        STRB r1, [r0], #1
        SUBS r2, r2, #1
        BEQ LineDone
        B LineAlign
LineWords:
        ORR r4, r1, r1, LSL #8
        ORR r4, r4, r4, LSL #16
        MOV r5, r4
        MOV r6, r4
        MOV r7, r4
        CMP r2, #16
        BLT LineWordTail
LineSixteen:
        STMIA r0!, {r4-r7}
        SUB r2, r2, #16
        CMP r2, #16
        BGE LineSixteen
LineWordTail:
        CMP r2, #4
        STRGE r4, [r0], #4
        SUBGE r2, r2, #4
        BGE LineWordTail
        CMP r2, #0
        BEQ LineDone
LineByteTail:
        STRB r1, [r0], #1
        SUBS r2, r2, #1
        BNE LineByteTail
        B LineDone

@ Long shallow X-major lines: exact horizontal runs, no per-pixel error work.
@ r2=M, r3=m>0, r10=+/-320. M<=255 bounds quotient setup to eight bits.
@ First run=floor(q/2)+1. Interior runs=q or q+1; cap the final partial run.
LineRuns:
        MOV r4, #0
        MOV r5, r2
        .irp bit,7,6,5,4,3,2,1,0
        CMP r5, r3, LSL #\bit
        SUBCS r5, r5, r3, LSL #\bit
        ORRCS r4, r4, #(1 << \bit)
        .endr
        MOV r6, r5
        TST r4, #1
        ADDNE r6, r6, r3
        MOV r6, r6, LSR #1
        MOV r7, r4, LSR #1
        ADD r7, r7, #1
        ADD r2, r2, #1
        ORR r1, r1, r1, LSL #8
        ORR r1, r1, r1, LSL #16
        MOV r12, r1
LineRunStart:
        CMP r7, r2
        MOVGT r7, r2
        SUB r2, r2, r7
LineRunAlign:
        TST r0, #3
        BEQ LineRunWords
        STRB r1, [r0], #1
        SUBS r7, r7, #1
        BEQ LineRunEnd
        B LineRunAlign
LineRunWords:
        CMP r7, #8
        BLT LineRunTail
LineRunEight:
        STMIA r0!, {r1,r12}
        SUB r7, r7, #8
        CMP r7, #8
        BGE LineRunEight
LineRunTail:
        TST r7, #4
        STRNE r1, [r0], #4
        TST r7, #2
        STRNEB r1, [r0], #1
        STRNEB r1, [r0], #1
        TST r7, #1
        STRNEB r1, [r0], #1
LineRunEnd:
        CMP r2, #0
        BEQ LineDone
        ADD r0, r0, r10
        MOV r7, r4
        ADD r6, r6, r5
        CMP r6, r3
        ADDGE r7, r7, #1
        SUBGE r6, r6, r3
        B LineRunStart
LineDone:
        LDMFD sp!, {r4-r10,pc}
        .ltorg
