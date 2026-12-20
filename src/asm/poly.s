@ Polygon rasterisation, vertex projection and face queuing.
.set ScreenWidth, 320
.set HalfScreenWidth, 160
.set HalfScreenHeight, 100
.set ScreenHeightLimit, 199
.set PlayfieldX0, 32
.set PlayfieldRightExcl, 288

        .section .text, "ax"

        .global edge_list
        .global fog_table
        .global one_over_table
        .global screen_start

r0_LongGradient    .req r0   @ Gradient of the long edge
r1_ShortGradient   .req r1   @ Gradient of a short edge
r2_EdgeList        .req r2   @ Edge list
v1_X               .req r7   @ V1 X
v1_Y               .req r8   @ V1 Y
v2_X               .req r9   @ V2 X
v2_Y               .req r10  @ V2 Y
v3_X               .req r11  @ V3 X
v3_Y               .req r12  @ V3 Y

@ Return an approximate 16.16 dx/dy gradient from the 128x128 table used by
@ fast_poly. The table value includes 320<<16 for its integrated screen-row
@ advance, so remove that bias for this edge-list builder. Large deltas are
@ halved together until both indices fit; keeping dy at least 1 deliberately
@ trades sub-pixel accuracy for predictable lookup cost.
        .macro APPROX_X_GRADIENT result, signed_dx, dy_work, abs_x, table
        CMP \dy_work,#0
        MOVEQ \result,#0
        BEQ ApproxGradientDone\@

        MOV \abs_x,\signed_dx
        CMP \abs_x,#0
        RSBMI \abs_x,\abs_x,#0

ApproxGradientScale\@:
        CMP \dy_work,#128
        CMPLO \abs_x,#128
        BLO ApproxGradientLookup\@
        MOV \dy_work,\dy_work,LSR#1
        CMP \dy_work,#0
        MOVEQ \dy_work,#1
        MOV \abs_x,\abs_x,LSR#1
        B ApproxGradientScale\@

ApproxGradientLookup\@:
        LDR \table,=grad_table
        ADD \table,\table,\dy_work,LSL#9
        LDR \abs_x,[\table,\abs_x,LSL#2]
        CMP \signed_dx,#0
        SUBGE \result,\abs_x,#320<<16
        RSBLT \result,\abs_x,#320<<16
ApproxGradientDone\@:
        .endm

@ Return the same 16.16 dx/dy value as fast_poly whenever the edge fits its
@ 128x128 table contract. Wider edges retain the reciprocal-table path, with
@ the scaled approximation used only when dy is outside one_over_table.
        .macro EDGE_X_GRADIENT result, signed_dx, dy, abs_x, table, dy_work
        CMP \dy,#0
        MOVEQ \result,#0
        BEQ EdgeGradientDone\@

        MOV \abs_x,\signed_dx
        CMP \abs_x,#0
        RSBMI \abs_x,\abs_x,#0

        CMP \dy,#128
        CMPLO \abs_x,#128
        BHS EdgeGradientWide\@

        LDR \table,=grad_table
        ADD \table,\table,\dy,LSL#9
        LDR \abs_x,[\table,\abs_x,LSL#2]
        CMP \signed_dx,#0
        SUBGE \result,\abs_x,#320<<16
        RSBLT \result,\abs_x,#320<<16
        B EdgeGradientDone\@

EdgeGradientWide\@:
        CMP \dy,#0x0400
        BGE EdgeGradientApproximate\@
        LDR \table,=one_over_table
        LDR \abs_x,[\table,\dy,LSL#2]
        MUL \result,\abs_x,\signed_dx
        B EdgeGradientDone\@

EdgeGradientApproximate\@:
        MOV \dy_work,\dy
        APPROX_X_GRADIENT \result,\signed_dx,\dy_work,\abs_x,\table
EdgeGradientDone\@:
        .endm

@ Sort the three aliased vertices by Y, breaking a top-Y tie by X to match
@ fast_poly's flat-top convention. Expands inline; temp is clobbered.
        .macro SORT_TRIANGLE_YX temp
        CMP v1_Y,v2_Y
        CMPEQ v1_X,v2_X
        MOVGT \temp,v1_X
        MOVGT v1_X,v2_X
        MOVGT v2_X,\temp
        MOVGT \temp,v1_Y
        MOVGT v1_Y,v2_Y
        MOVGT v2_Y,\temp

        CMP v1_Y,v3_Y
        CMPEQ v1_X,v3_X
        MOVGT \temp,v1_X
        MOVGT v1_X,v3_X
        MOVGT v3_X,\temp
        MOVGT \temp,v1_Y
        MOVGT v1_Y,v3_Y
        MOVGT v3_Y,\temp

        CMP v2_Y,v3_Y
        MOVGT \temp,v2_X
        MOVGT v2_X,v3_X
        MOVGT v3_X,\temp
        MOVGT \temp,v2_Y
        MOVGT v2_Y,v3_Y
        MOVGT v3_Y,\temp
        .endm

@ Clamp two 16.16 edge positions to [0,320] and pack their integer parts
@ into one edge-list word. Expands inline; temp is clobbered.
        .macro PACK_CLIPPED_EDGES packed, temp, edge_a, edge_b
        MOV \temp,\edge_a
        CMP \temp,#0
        MOVLT \temp,#0
        CMP \temp,#0x01400000
        MOVGE \temp,#0x01400000
        MOV \packed,\temp,LSR#16

        MOV \temp,\edge_b
        CMP \temp,#0
        MOVLT \temp,#0
        CMP \temp,#0x01400000
        MOVGE \temp,#0x01400000

        MOV \packed,\packed,LSL#16
        ORR \packed,\packed,\temp,LSR#16
        .endm

@ Pack two already-visible 16.16 edge positions into one edge-list word.
        .macro PACK_EDGES packed, edge_a, edge_b
        MOV \packed,\edge_a,LSR#16
        MOV \packed,\packed,LSL#16
        ORR \packed,\packed,\edge_b,LSR#16
        .endm

        .global fill_edge_lists @ fill_edge_lists(int triList, int color);
fill_edge_lists:
        STMFD sp!,{r1,r4-r12,r14} @ Store the current registers

        LDMFD r0!,{v1_X,v1_Y}       @ Load 3 2D un-sorted coords
        ADD   r0,r0,#4            @ Skip z
        LDMFD r0!,{v2_X,v2_Y}
        ADD   r0,r0,#4
        LDMFD r0,{v3_X,v3_Y}

        CMP   v1_X,#ScreenWidth
        CMPLO v2_X,#ScreenWidth
        CMPLO v3_X,#ScreenWidth
        CMPLO v1_Y,#ScreenHeightLimit
        CMPLO v2_Y,#ScreenHeightLimit
        CMPLO v3_Y,#ScreenHeightLimit
        BLO TrivialTriangleRoutine

@ ==========================================
@ ========= CLIPPED TRIANGLE ===============
@ ==========================================

ClippedTriangleRoutine:

        CMP   v1_Y, #ScreenHeightLimit
        CMPGE v2_Y, #ScreenHeightLimit
        CMPGE v3_Y, #ScreenHeightLimit
        BGE   EdgeListEnd @ All Y coords are off screen bottom

        CMP   v1_X, #ScreenWidth
        CMPGE v2_X, #ScreenWidth
        CMPGE v3_X, #ScreenWidth
        BGE   EdgeListEnd @ All X coords are off screen

        CMP   v1_Y, #0
        CMPLT v2_Y, #0
        CMPLT v3_Y, #0
        BLT   EdgeListEnd @ Fast convention includes a flat bottom on row 0

        CMP   v1_X, #0
        CMPLE v2_X, #0
        CMPLE v3_X, #0
        BLE   EdgeListEnd @ All X coords are off screen

        SORT_TRIANGLE_YX r2

        @ LONG DELTA CALCULATION
        @ We always calculate the long edge first as even if we jump to the bottom half, we still need
        @ to step along the long edge to find the correct x starting position.
CalcLongSide:
        @ Calculate m between V0 and V2
        SUB r14,v3_Y,v1_Y          @ y3 - y1
        SUB r1,v3_X,v1_X           @ x3 - x1

        EDGE_X_GRADIENT r0_LongGradient,r1,r14,r3,r6,r2

        @ CLIPPING
        @ If our middle vertex is above the screen we need the longside to catch up
        @ and go straight to drawing the bottom half. By proxy, v1_Y is also offscreen.
        CMP   v2_Y,#0
        MOVLT r4,v1_X,ASL#16                 @ x1 to fixed point
        ORRLT r4,r4,#0x8000                  @ Match fast_poly half-pixel bias
        SUBLT r14,v2_Y,v1_Y                  @ y2 - y1, if less than 0, we have a flat top triangle
        MLALT r4,r0_LongGradient,r14,r4      @ r4 += m * (+v1_Y)
        MVNLT v1_Y,#0                        @ Effective top is -1; first visible row is 0
        LDRLT r2_EdgeList,=edge_list          @ Edge list needs to be set up for the jump to the bottom half
        BLT CalcBottomShortSide               @ Flat top triangle, skip the top part

CalcTopShortSide:
        SUB r2,v2_X,v1_X                    @ x2 - x1
        SUBS r14,v2_Y,v1_Y                  @ y2 - y1, if less than 0, we have a flat top triangle
        MOVLE r4,v1_X,ASL#16                    @ x0 to fixed point
        ORRLE r4,r4,#0x8000                     @ Match fast_poly half-pixel bias
        LDRLE r2_EdgeList,=edge_list              @ Bottom half assumes edge list is already assigned to r2
        BLE CalcBottomShortSide                         @ Flat top triangle, skip the top part

        EDGE_X_GRADIENT r1_ShortGradient,r2,r14,r3,r6,r4
        LDR r2_EdgeList,=edge_list

        SUB r14,v2_Y,v1_Y       @ Need to reset the y delta

        MOV r4,v1_X,ASL#16 @ x1 to fixed point
        ORR r4,r4,#0x8000  @ Match fast_poly half-pixel bias
        MOV r5,r4

        @ CLIPPING
        @ If y1 < 0, we need to adjust the starting position
        CMP v1_Y,#0
        MVNLT r3,v1_Y                   @ Advance to y=-1; loop pre-step reaches row 0
        MLALT r4,r0_LongGradient,r3,r4
        MLALT r5,r1_ShortGradient,r3,r5
        MVNLT v1_Y,#0                   @ Effective top is -1
        SUBLT r14,v2_Y,v1_Y             @ Rows 0..v2_Y inclusive
        @ If y2 > ScreenHeightLimit, we need to trim the top part and reduce the y delta
        CMP v2_Y,#ScreenHeightLimit
        SUBGE r7,v2_Y,#ScreenHeightLimit        @ r7 = positive y delta over ScreenHeightLimit
        SUBGE r14,r14,r7                        @ Reduce the y delta accordingly

LFillEdgeLists__local_12_2:
                           @ Fill the edge list for the top part of the triangle
        ADD r4,r4,r0_LongGradient   @ Fast convention advances before drawing
        ADD r5,r5,r1_ShortGradient

        PACK_CLIPPED_EDGES r3,r7,r4,r5

        STR r3,[r2_EdgeList],#4     @ Store the current x value
        SUBS r14,r14,#1          @ Decrement the y counter
        BGT LFillEdgeLists__local_12_2                @ Loop until we reach y2

CalcBottomShortSide:
        SUB r14,v3_Y,v2_Y         @ y3 - y2
        SUB r1_ShortGradient,v3_X,v2_X @ x3 - x2

        EDGE_X_GRADIENT r1_ShortGradient,r1_ShortGradient,r14,r3,r6,r5
        MOV r5,v2_X,ASL#16         @ x2 to fixed point
        ORR r5,r5,#0x8000          @ Match fast_poly half-pixel bias

        SUB r14,v3_Y,v2_Y      @ Need to reset the y delta

        @ CLIPPING
        @ If y1 < 0, we need to adjust the starting position
        CMP   v2_Y,#0
        MVNLT r3,v2_Y                   @ Advance from v2_Y to y=-1
        MLALT r4,r0_LongGradient,r3,r4
        MLALT r5,r1_ShortGradient,r3,r5
        SUBLT r14,v3_Y,v1_Y             @ Effective top is -1
        @ If y3 > ScreenHeightLimit, we need to adjust the ending position
        CMP   v3_Y,#ScreenHeightLimit
        SUBGE r7,v3_Y,#ScreenHeightLimit        @ r7 = positive y delta over ScreenHeightLimit
        SUBGE r14,r14,r7                        @ Reduce the y delta accordingly

        CMP r14,#0
        BLE ClippedEdgesReady

LFillEdgeLists__local_14_2:
                           @ Fill the edge list for the bottom part of the triangle
        ADD r4,r4,r0_LongGradient   @ Fast convention advances before drawing
        ADD r5,r5,r1_ShortGradient

        PACK_CLIPPED_EDGES r3,r7,r4,r5

        STR r3,[r2_EdgeList],#4     @ Store the current x value
        SUBS r14,r14,#1          @ Decrement the y counter
        BGT LFillEdgeLists__local_14_2                @ Loop until we reach y2

ClippedEdgesReady:
        @ CLIPPING
        @ If y2 > ScreenHeightLimit, we need to adjust the ending position
        CMP v3_Y,#ScreenHeightLimit
        MOVGE v3_Y,#ScreenHeightLimit
        CMPGE v1_Y,v3_Y
        BGE EdgeListEnd

        B Triv_DrawEdges

@ ==========================================
@ ========= TRIVIAL TRIANGLE ===============
@ ==========================================

TrivialTriangleRoutine:

        SORT_TRIANGLE_YX r2

        @ LONG DELTA CALCULATION
        @ We always calculate the long edge first as even if we jump to the bottom half, we still need
        @ to step along the long edge to find the correct x starting position.
Triv_CalcLongSide:
        @ Calculate m between V0 and V2
        SUB r14,v3_Y,v1_Y          @ y3 - y1
        SUB r1,v3_X,v1_X           @ x3 - x1

        EDGE_X_GRADIENT r0_LongGradient,r1,r14,r3,r6,r2

Triv_CalcTopShortSide:
        SUB r2,v2_X,v1_X                    @ x2 - x1
        SUBS r14,v2_Y,v1_Y                  @ y2 - y1, if less than 0, we have a flat top triangle
        MOVLE r4,v1_X,ASL#16                    @ x0 to fixed point
        ORRLE r4,r4,#0x8000                     @ Match fast_poly half-pixel bias
        LDRLE r2_EdgeList,=edge_list              @ Bottom half assumes edge list is already assigned to r2
        BLE Triv_CalcBottomShortSide                         @ Flat top triangle, skip the top part

        EDGE_X_GRADIENT r1_ShortGradient,r2,r14,r3,r6,r4
        LDR r2_EdgeList,=edge_list

        MOV r4,v1_X,ASL#16 @ x1 to fixed point
        ORR r4,r4,#0x8000  @ Match fast_poly half-pixel bias
        MOV r5,r4

Triv_TopEdgeList:
                       @ Fill the edge list for the top part of the triangle
        ADD r4,r4,r0_LongGradient   @ Fast convention advances before drawing
        ADD r5,r5,r1_ShortGradient

        PACK_EDGES r3,r4,r5

        STR r3,[r2_EdgeList],#4     @ Store the current x value
        SUBS r14,r14,#1          @ Decrement the y counter
        BGT Triv_TopEdgeList                @ Loop until we reach y2

Triv_CalcBottomShortSide:
        SUB r14,v3_Y,v2_Y         @ y3 - y2
        SUB r1_ShortGradient,v3_X,v2_X @ x3 - x2

        EDGE_X_GRADIENT r1_ShortGradient,r1_ShortGradient,r14,r3,r6,r5
        MOV r5,v2_X,ASL#16         @ x2 to fixed point
        ORR r5,r5,#0x8000          @ Match fast_poly half-pixel bias

        CMP r14,#0
        BLE Triv_DrawEdges

Triv_BottomEdgeList:
                          @ Fill the edge list for the bottom part of the triangle
        ADD r4,r4,r0_LongGradient   @ Fast convention advances before drawing
        ADD r5,r5,r1_ShortGradient

        PACK_EDGES r3,r4,r5

        STR r3,[r2_EdgeList],#4     @ Store the current x value
        SUBS r14,r14,#1          @ Decrement the y counter
        BGT Triv_BottomEdgeList                @ Loop until we reach y2

Triv_DrawEdges:
        SUBS r14,v3_Y,v1_Y         @ Fast convention draws v1_Y+1 through v3_Y
        BLE EdgeListEnd
        LDR r12,=edge_list
        LDR r11,=screen_start     @ Load the screen mem start location
        LDR r11,[r11]
        ADD r3,v1_Y,#1            @ First physical scanline (0 when clipped at top)
        MOV r2,r3,LSL#8         @ Multiply by 320 in 2 stages (<< 8) + (<< 6)
        ADD r2,r2,r3,LSL#6      @ Total Y offset * 320
        ADD r11,r11,r2          @ Add Y offset to screen offset start location

        LDR r0,=fog_table
        LDR r7,[sp]             @ Load the color
        ADD r0,r0,r7,LSL#2      @ Load the fog value
        LDR r7,[r0]             @ fast_poly uses one row and rotates it by parity
        MOV r8,r7,ROR#8
        TST r3,#1               @ Select the pattern for the physical first row
        MOVNE r7,r7,ROR#8
        MOVNE r8,r8,ROR#24

@ ==========================================
@ ========= RASTERIZE THE EDGE LIST ========
@ ==========================================

RasterScanlineLoop:
        LDR r2,[r12],#4         @ Load the left edge x coord
        MOV r3,r2,LSR#16        @ Move the left edge x coord to integer
        MOV r2,r2,LSL#16        @ Clear out the left edge x coord leaving the right edge
        MOV r2,r2,LSR#16        @ Move back to integer

        CMP r3,r2       @ if x2 < x1
        BEQ Continue      @ Skip the swap
        EORMI r3,r3,r2    @ swap x1 and x2
        EORMI r2,r3,r2    @ swap x1 and x2
        EORMI r3,r3,r2    @ swap x1 and x2

        @ Clip span to playfield [32,288); r2=left, r3=right (exclusive pixel column).
        CMP     r2, #PlayfieldX0
        MOVLT   r2, #PlayfieldX0
        CMP     r3, #PlayfieldRightExcl
        MOVGT   r3, #PlayfieldRightExcl
        CMP     r2, r3
        BGE     Continue

        ADD r9,r11,r2           @ Add the left edge x coord to the screen offset
        ADD r10,r11,r3          @ Add the right edge x coord to the screen offset

        MOV r0,r7       @ Load the fog value
        MOV r1,r0
        ANDS r2,r9,#1   @ Used to rotate the color
        MOVNE r1,r1,ROR#8  @ Rotate the color

        SUB r4,r10,r9           @ Get the number of pixels left
        CMP r4,#4
        BLT SpinLastBytes

        @ The following are awkward starting points, so we'll just use STRB
        TST r9,#3
        STRNEB r1,[r9],#1 @ Store the color
        MOVNE r1,r1,ROR#8  @ Rotate the color
        SUBNE r4,r4,#1
        TSTNE r9,#3
        STRNEB r1,[r9],#1 @ Store the color
        MOVNE r1,r1,ROR#8  @ Rotate the color
        SUBNE r4,r4,#1
        TSTNE r9,#3
        STRNEB r1,[r9],#1 @ Store the color
        MOVNE r1,r1,ROR#8  @ Rotate the color
        SUBNE r4,r4,#1

QuadBlit:
        MOV r4,r4,LSR#4
        CMP r4,#32
        BGE RotateColor
        RSB r4,r4,#32 @ reverse order
        MOV r1,r0
        MOV r2,r0
        MOV r3,r0
        ADD pc,pc,r4,LSL#2 @ If remaining width > 16 pixels, we can use this jump table.
        MOV r0,r0
        .rept 32
        STMIA r9!,{r0-r3}
        .endr

        @ In theory, there should be less than 16 bytes left, so attempt STR with quads now
        SUB r4,r10,r9           @ Get the number of pixels left
        MOV r4,r4,LSR#2
        RSB r4,r4,#4 @ reverse order
        ADD pc,pc,r4,LSL#2 @ If remaining width > 4 pixels, we can use this jump table.
        MOV r0,r0
        STR r0,[r9],#4
        STR r0,[r9],#4
        STR r0,[r9],#4
        STR r0,[r9],#4

RotateColor:
        MOV r1,r0
        ANDS r2,r9,#1   @ Used to rotate the color
        MOVNE r1,r1,ROR#8  @ Rotate the color

SpinLastBytes:
        CMP r9,r10
        STRLTB r1,[r9],#1
        MOVLT r1,r1,ROR#8
        CMPLT r9,r10
        STRLTB r1,[r9],#1
        MOVLT r1,r1,ROR#8
        CMPLT r9,r10
        STRLTB r1,[r9],#1
        MOVLT r1,r1,ROR#8
        CMPLT r9,r10
        STRLTB r1,[r9],#1

Continue:
        EOR r7, r7, r8 @ Swap dither pattern
        EOR r8, r7, r8 @
        EOR r7, r7, r8 @

        ADD r11,r11,#ScreenWidth        @ Add 320 to the screen offset
        SUBS r14,r14,#1         @ Decrement the y counter
        BGT RasterScanlineLoop @ Loop until we reach y2

EdgeListEnd:
        LDMFD sp!,{r1,r4-r12,r14}  @ Restore registers before returning
        MOV pc,lr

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

        .global fill_quad_edge_lists @ fill_quad_edge_lists(int quadList, int color);
        @ r0 = four v3d_t (x, y; z ignored), convex, either winding
        @ r1 = colour index, read back from [sp] by Triv_DrawEdges
        @ Clipped quad for any screen position: rows clip to 0..199, columns
        @ clamp to [0,320] and the shared rasteriser clips spans to the
        @ playfield. Sorted by (y, x), A..D form two vertex chains, A-B-D and
        @ A-C-D when B and C lie either side of AD, else A-B-C-D and A-D.
        @ QuadEdge walks one chain per pass: the first stores each row's x
        @ in the high half of edge_list, the second ORs in the low half (the
        @ rasteriser orders the pair). Each edge starts at its top vertex
        @ + 0.5 with EDGE_X_GRADIENT, as fill_edge_lists' edges do, so a quad
        @ draws its triangle pair's pixels. Sorted vertices wait below sp as
        @ (x, y) at [sp,#-32]..[sp,#-4] (IRQs use their own stack).
fill_quad_edge_lists:
        STMFD sp!,{r1,r4-r12,r14}
        LDMIA r0!,{r1,r2,r3}
        LDMIA r0!,{r3,r4,r5}
        LDMIA r0!,{r5,r6,r7}
        LDMIA r0,{r7,r8}

        CMP   r2,#ScreenHeightLimit
        CMPGE r4,#ScreenHeightLimit
        CMPGE r6,#ScreenHeightLimit
        CMPGE r8,#ScreenHeightLimit
        BGE   EdgeListEnd               @ All rows below the screen
        CMP   r1,#ScreenWidth
        CMPGE r3,#ScreenWidth
        CMPGE r5,#ScreenWidth
        CMPGE r7,#ScreenWidth
        BGE   EdgeListEnd
        CMP   r2,#0
        CMPLT r4,#0
        CMPLT r6,#0
        CMPLT r8,#0
        BLT   EdgeListEnd
        CMP   r1,#0
        CMPLE r3,#0
        CMPLE r5,#0
        CMPLE r7,#0
        BLE   EdgeListEnd

        SORT_XY r1,r2,r3,r4,r9          @ (0,1),(2,3),(0,2),(1,3),(1,2)
        SORT_XY r5,r6,r7,r8,r9
        SORT_XY r1,r2,r5,r6,r9
        SORT_XY r3,r4,r7,r8,r9
        SORT_XY r3,r4,r5,r6,r9

        @ Sides of AD by orient2d sign. EDGE_X_GRADIENT returns 0 for a flat
        @ edge, so slopes cannot classify a flat-top B as fill_quad does.
        SUB r9,r7,r1                    @ xD - xA
        SUB r10,r8,r2                   @ yD - yA
        SUB r11,r3,r1
        SUB r12,r4,r2
        MUL r0,r11,r10
        MUL r14,r9,r12
        SUB r11,r0,r14                  @ B
        SUB r12,r5,r1
        SUB r0,r6,r2
        MUL r14,r12,r10
        MUL r12,r9,r0
        SUB r14,r14,r12                 @ C
        EOR r11,r11,r14                 @ MI: B and C on opposite sides
        STMDB sp,{r1-r8}                @ A, B, C, D at sp-32, -24, -16, -8

        LDR r12,=edge_list
        MOV r10,#0                      @ first chain stores
        SUB r0,sp,#32
        SUB r1,sp,#24
        BL QuadEdge                     @ A-B
        CMP r11,#0
        SUB r0,sp,#24
        SUBMI r1,sp,#8                  @ B-D
        SUBPL r1,sp,#16                 @ B-C
        BL QuadEdge
        CMP r11,#0
        SUBPL r0,sp,#16
        SUBPL r1,sp,#8
        BLPL QuadEdge                   @ C-D

        LDR r12,=edge_list
        MOV r10,#1                      @ second chain ORs
        CMP r11,#0
        SUB r0,sp,#32
        SUBMI r1,sp,#16                 @ A-C
        SUBPL r1,sp,#8                  @ A-D
        BL QuadEdge
        CMP r11,#0
        SUBMI r0,sp,#16
        SUBMI r1,sp,#8
        BLMI QuadEdge                   @ C-D

        LDR v1_Y,[sp,#-28]              @ effective top: max(yA, -1)
        CMN v1_Y,#1
        MVNLT v1_Y,#0
        LDR v3_Y,[sp,#-4]               @ bottom: min(yD, 199)
        CMP v3_Y,#ScreenHeightLimit
        MOVGT v3_Y,#ScreenHeightLimit
        B Triv_DrawEdges

        @ QuadEdge: r0 = &P (x, y), r1 = &Q (x, y) with yP <= yQ
        @ r12 = edge_list cursor (advanced), r10 = 0 store / else OR
        @ Writes rows max(yP, -1) + 1 .. min(yQ, 199). Clobbers r0-r9.
QuadEdge:
        LDMIA r0,{r2,r3}                @ xP yP
        LDMIA r1,{r4,r5}                @ xQ yQ
        CMP r5,#0
        MOVLT pc,r14                    @ wholly above row 0
        CMP r3,#ScreenHeightLimit
        MOVGE pc,r14                    @ wholly below row 199
        SUBS r5,r5,r3                   @ dy
        MOVEQ pc,r14                    @ flat: no rows
        SUB r4,r4,r2                    @ dx
        EDGE_X_GRADIENT r6,r4,r5,r7,r8,r9
        MOV r7,r2,ASL#16
        ORR r7,r7,#0x8000               @ Match fast_poly half-pixel bias
        ADD r5,r5,r3                    @ yQ
        CMP r5,#ScreenHeightLimit
        MOVGT r5,#ScreenHeightLimit
        CMP r3,#0
        MVNLT r8,r3                     @ Advance to y=-1; loop pre-step reaches row 0
        MLALT r7,r6,r8,r7
        MVNLT r3,#0
        SUBS r9,r5,r3                   @ rows
        MOVLE pc,r14
        CMP r10,#0
        BNE QuadEdgeOr
QuadEdgeStore:
        ADD r7,r7,r6                    @ Fast convention advances before drawing
        MOVS r0,r7
        MOVMI r0,#0
        CMP r0,#0x01400000
        MOVGE r0,#0x01400000
        MOV r0,r0,LSR#16
        MOV r0,r0,LSL#16
        STR r0,[r12],#4
        SUBS r9,r9,#1
        BGT QuadEdgeStore
        MOV pc,r14
QuadEdgeOr:
        ADD r7,r7,r6
        MOVS r0,r7
        MOVMI r0,#0
        CMP r0,#0x01400000
        MOVGE r0,#0x01400000
        LDR r1,[r12]
        ORR r1,r1,r0,LSR#16
        STR r1,[r12],#4
        SUBS r9,r9,#1
        BGT QuadEdgeOr
        MOV pc,r14

        .global project_vertex @ project_vertex(int vertexPtr);
project_vertex:
        LDMFD r0!,{r1-r3}  @ Load X, Y, Z from the vertex
        MOVS r3,r3,ASR#8   @ Divide Z by 256
        BLE NoDivide

        STMFD sp!,{r4-r6}  @ Save some registers

        @ Very near Z: the reciprocal multiply below could overflow 32 bits
        @ (recip can reach 65536 when idx is tiny), so keep the exact
        @ bit-serial reference path for z < 256 (world z < 1; rare).
        CMP     r3, #256
        BLT     ProjectExact

        @ Fast path: X/Z and Y/Z via one_over_table reciprocal instead of
        @ two ~200-cycle bit-serial divides per vertex.
        @ Normalize z into table range: idx = z >> s with idx < 1024, then
        @   X/Z ~= ((X >> 4) * recip) >> (12 + s)   where recip = 65536/idx.
        @ z >= 256 forces idx >= 256 so recip <= 256, and |X>>4| * recip
        @ fits 32 bits for |X| < 2^27 (2048 world units; beyond frustum).
        MOV     r4, r3          @ idx = z
        MOV     r5, #12         @ final shift = 12 + s
1:      CMP     r4, #0x400
        MOVGE   r4, r4, LSR #1
        ADDGE   r5, r5, #1
        BGE     1b

        LDR     r6, =one_over_table
        LDR     r6, [r6, r4, LSL #2]  @ recip = 65536 / idx (16.16)

        MOV     r1, r1, ASR #4
        MUL     r4, r1, r6            @ positive recip in Rs for early termination
        MOV     r1, r4, ASR r5        @ X / Z

        MOV     r2, r2, ASR #4
        MUL     r4, r2, r6
        MOV     r2, r4, ASR r5        @ Y / Z
        RSB     r2, r2, #0            @ negate: screen Y grows downward

        LDMFD sp!,{r4-r6}
        B NoDivide

        @ Exact bit-serial reference path (also validates the fast path in
        @ debug comparisons). Only reached for z < 256.
ProjectExact:
        @ Enter with dividend (X) in R4, divisor (Z) in R3.
        @ The divisor must not be zero. The dividend can be negative.
        MOVS    R4, R1          @ Preserve original X for sign checking
        RSBMI   R4, R4, #0      @ If negative, negate R4 to make it positive

        MOV     R5, R3          @ Put the divisor in R5.
        CMP     R5, R4, LSR #1  @ Then double it until
LProjectVertex__local_10_4:
        MOVLS   R5, R5, LSL #1  @ 2 * R5 > R4.
        CMP     R5, R4, LSR #1
        BLS     LProjectVertex__local_10_4           @ Loop until 2 * R5 > R4
        MOV     R6, #0          @ Initialise the quotient
LProjectVertex__local_20_4:
                           CMP     R4, R5          @ Can we subtract R5?
        SUBCS   R4, R4, R5      @ If we can, do so
        ADC     R6, R6, R6      @ Double quotient and add new bit
        MOV     R5, R5, LSR #1  @ Halve R5.
        CMP     R5, R3          @ And loop until we've gone
        BHS     LProjectVertex__local_20_4           @ past the original divisor,

        CMP     R1, #0          @ Check original X's sign again
        RSBMI   R1, R6, #0      @ If it was negative, negate the quotient
        MOVPL   R1, R6          @ Move the quotient to R1

        @ Enter with dividend (Y) in R4, divisor (Z) in R3.
        @ The divisor must not be zero. The dividend can be negative.
        MOVS    R4, R2          @ Preserve original Y for sign checking
        RSBMI   R4, R4, #0      @ If negative, negate R4 to make it positive

        MOV     R5, R3          @ Put the divisor in R5.
        CMP     R5, R4, LSR #1  @ Then double it until
LProjectVertex__local_30_4:
        MOVLS   R5, R5, LSL #1  @ 2 * R5 > R4.
        CMP     R5, R4, LSR #1
        BLS     LProjectVertex__local_30_4
        MOV     R6, #0          @ Initialise the quotient
LProjectVertex__local_40_4:
                           CMP     R4, R5          @ Can we subtract R5?
        SUBCS   R4, R4, R5      @ If we can, do so
        ADC     R6, R6, R6      @ Double quotient and add new bit
        MOV     R5, R5, LSR #1  @ Halve R5.
        CMP     R5, R3          @ And loop until we've gone
        BHS     LProjectVertex__local_40_4            @ past the original divisor,

        CMP     R2, #0          @ Check original Y's sign again
        RSBPL   R2, R6, #0      @ If it was positive, negate the quotient
        MOVMI   R2, R6          @ Move the quotient to R1

        LDMFD sp!,{r4-r6}  @ Restore some registers

NoDivide:
        ADD r1,r1,#HalfScreenWidth  @ Add the screen center offset to X
        ADD r2,r2,#HalfScreenHeight  @ Add the screen center offset to Y

        STMFD r0!,{r1-r3}  @ Store X, Y, Z back to the vertex
        MOV pc,lr

        @ r0 = aligned 16.16 source vertices; r1 = aligned destination
        @ r2 = count; r3 = mat43_t. Source/destination may be identical.
        @ Clobbers r0-r3,r12; 48-byte prepared matrix, no per-vertex stack traffic
        @ on the normal path. Matches mult_v3d_mat + project_vertex, including
        @ signed >>8 quantisation and the scalar near-Z divide fallback.
        .global transform_project_vertices
transform_project_vertices:
        CMP r2, #0
        MOVEQ pc, lr
        STMFD sp!, {r4-r11,lr}
        SUB sp, sp, #48

        LDMIA r3!, {r4-r12}
        MOV r4, r4, ASR #8
        MOV r5, r5, ASR #8
        MOV r6, r6, ASR #8
        MOV r7, r7, ASR #8
        MOV r8, r8, ASR #8
        MOV r9, r9, ASR #8
        MOV r10, r10, ASR #8
        MOV r11, r11, ASR #8
        MOV r12, r12, ASR #8
        STR r4, [sp]
        STR r5, [sp, #4]
        STR r6, [sp, #8]
        STR r7, [sp, #16]
        STR r8, [sp, #20]
        STR r9, [sp, #24]
        STR r10, [sp, #32]
        STR r11, [sp, #36]
        STR r12, [sp, #40]
        LDMIA r3, {r4-r6}
        STR r4, [sp, #12]
        STR r5, [sp, #28]
        STR r6, [sp, #44]

BatchVertex:
        LDMIA r0!, {r8-r10}
        MOV r8, r8, ASR #8
        MOV r9, r9, ASR #8
        MOV r10, r10, ASR #8
        MOV r3, sp
        LDMIA r3!, {r4-r7}
        MUL lr, r8, r4
        MLA lr, r9, r5, lr
        MLA lr, r10, r6, lr
        ADD lr, lr, r7
        LDMIA r3!, {r4-r7}
        MUL r12, r8, r4
        MLA r12, r9, r5, r12
        MLA r12, r10, r6, r12
        ADD r12, r12, r7
        LDMIA r3, {r4-r7}
        MUL r11, r8, r4
        MLA r11, r9, r5, r11
        MLA r11, r10, r6, r11
        ADD r11, r11, r7

        MOVS r11, r11, ASR #8
        BLE BatchStore
        CMP r11, #256
        BLT BatchExact
        MOV r3, r11
        MOV r4, #12
BatchReciprocal:
        CMP r3, #1024
        MOVGE r3, r3, LSR #1
        ADDGE r4, r4, #1
        BGE BatchReciprocal
        LDR r5, =one_over_table
        LDR r5, [r5, r3, LSL #2]
        MOV r6, lr, ASR #4
        MUL lr, r6, r5
        MOV lr, lr, ASR r4
        MOV r6, r12, ASR #4
        MUL r12, r6, r5
        MOV r12, r12, ASR r4
        RSB r12, r12, #0
BatchStore:
        ADD r4, lr, #HalfScreenWidth
        ADD r5, r12, #HalfScreenHeight
        MOV r6, r11
        STMIA r1!, {r4-r6}
BatchNext:
        SUBS r2, r2, #1
        BNE BatchVertex
        ADD sp, sp, #48
        LDMFD sp!, {r4-r11,pc}

BatchExact:
        @ Scalar projection only uses Z>>8; restore that quantised divisor.
        STR lr, [r1]
        STR r12, [r1, #4]
        MOV r3, r11, LSL #8
        STR r3, [r1, #8]
        STMFD sp!, {r0-r2}
        MOV r0, r1
        BL project_vertex
        LDMFD sp!, {r0-r2}
        ADD r1, r1, #12
        B BatchNext
        .ltorg

        @ queue_faces
        @ r0 = tri_t faces (28 bytes: a,b,c,d halfwords; normal; depth; next)
        @ r1 = face count; r2 = projected v3d_t vertices (x, y, z>>8)
        @ r3 = mat43_t model matrix; only m31..m33 (the lighting row) is read
        @ Returns r0 = (max_depth << 16) | min_depth, negative when no face
        @ is visible. Matches queue_faces_reference in render.c exactly.
        @ Vertex indices must be < 256 (MESH_MAX_VERTS is 64): no LDRH on
        @ ARM2, so a and c come from AND #0xFF. Culled faces are untouched.
        @ Clobbers r0-r3, r12; 12-byte stack for the pre-shifted light row.
        .global queue_faces
queue_faces:
        STMFD sp!, {r4-r11,lr}
        ADD r3, r3, #24
        LDMIA r3, {r7-r9}
        MOV r7, r7, ASR #8
        MOV r8, r8, ASR #8
        MOV r9, r9, ASR #8
        STMFD sp!, {r7-r9}
        LDR r4, =g_render_queue
        MOV r5, #256                  @ min_depth = MAXDEPTH
        MVN r6, #0                    @ max_depth = -1
        CMP r1, #0
        BEQ FaceDone
FaceLoop:
        LDMIA r0, {r7, r8}            @ r7 = b:a, r8 = d:c
        AND r9, r7, #0xFF
        ADD r9, r9, r9, LSL #1
        ADD r9, r2, r9, LSL #2        @ &verts[a]
        LDMIA r9, {r9-r11}            @ x0 y0 z0
        CMP r11, #0
        BLE FaceNext
        MOV r7, r7, LSR #16
        ADD r7, r7, r7, LSL #1
        ADD r7, r2, r7, LSL #2        @ &verts[b]
        LDMIA r7, {r7, r12, r14}      @ x1 y1 z1
        CMP r14, #0
        BLE FaceNext
        ADD r11, r11, r14
        SUB r7, r7, r9                @ dx1
        SUB r12, r12, r10             @ dy1
        AND r8, r8, #0xFF
        ADD r8, r8, r8, LSL #1
        ADD r8, r2, r8, LSL #2        @ &verts[c]
        LDMIA r8, {r3, r8, r14}       @ x2 y2 z2 (ascending register order)
        CMP r14, #0
        BLE FaceNext
        ADD r11, r11, r14             @ z0 + z1 + z2
        SUB r3, r3, r9                @ dx2
        SUB r8, r8, r10               @ dy2
        MUL r9, r7, r8
        MUL r10, r12, r3
        SUBS r9, r9, r10              @ orient2d; visible only when > 0
        BLE FaceNext

        LDMIA sp, {r3, r7, r8}        @ m31..m33 >> 8
        ADD r9, r0, #8
        LDMIA r9, {r9, r10, r12}      @ normal
        MOV r9, r9, ASR #8
        MUL r3, r9, r3
        MOV r10, r10, ASR #8
        MLA r3, r10, r7, r3
        MOV r12, r12, ASR #8
        MLA r3, r12, r8, r3           @ light_z
        MOV r3, r3, ASR #11
        ADD r3, r3, #31
        CMP r3, #0
        MOVLT r3, #0
        CMP r3, #63
        MOVGT r3, #63
        LDR r7, [r0, #4]
        BIC r7, r7, #0x7F0000         @ d = (d & 0xFF80) | light
        ORR r7, r7, r3, LSL #16
        STR r7, [r0, #4]
        MOV r11, r11, ASR #8
        CMP r11, #255
        MOVGT r11, #255               @ depth = min(sum >> 8, MAXDEPTH - 1)
        CMP r11, r5
        MOVLT r5, r11
        CMP r11, r6
        MOVGT r6, r11
        LDR r7, [r4, r11, LSL #2]
        STR r11, [r0, #20]
        STR r7, [r0, #24]             @ next = queue[depth]
        STR r0, [r4, r11, LSL #2]     @ queue[depth] = face
FaceNext:
        ADD r0, r0, #28
        SUBS r1, r1, #1
        BNE FaceLoop
FaceDone:
        ADD sp, sp, #12
        MOV r0, r6, LSL #16
        ORR r0, r0, r5
        LDMFD sp!, {r4-r11,pc}

        @ queue_quads
        @ r0 = quad_t quads (32 bytes: a,b,c,e halfwords; d,pad; normal;
        @      depth; next), r1 = count, r2 = projected vertices, r3 = mat43
        @ Returns r0 = (max_depth << 16) | min_depth, negative when no quad
        @ is visible. Matches queue_quads_reference in render.c exactly.
        @ queue_faces with a fourth z test, stride 32 and depth
        @ ((z0+z1+z2+z3)*3) >> 10, pushing onto g_quad_queue. Visible when
        @ either half of the a-c split faces the camera, like the triangle
        @ pair it replaces; the second orient2d runs only for quads whose
        @ first half faces away, so visible quads cost one z load more than
        @ a triangle. Indices < 256 (AND #0xFF / LSR #16, no LDRH on ARM2).
        @ Culled quads are untouched. Clobbers r0-r3, r12; 12-byte stack.
        .global queue_quads
queue_quads:
        STMFD sp!, {r4-r11,lr}
        ADD r3, r3, #24
        LDMIA r3, {r7-r9}
        MOV r7, r7, ASR #8
        MOV r8, r8, ASR #8
        MOV r9, r9, ASR #8
        STMFD sp!, {r7-r9}
        LDR r4, =g_quad_queue
        MOV r5, #256                  @ min_depth = MAXDEPTH
        MVN r6, #0                    @ max_depth = -1
        CMP r1, #0
        BEQ QuadQueueDone
QuadQueueLoop:
        LDMIA r0, {r7, r8}            @ r7 = b:a, r8 = e:c
        AND r9, r7, #0xFF
        ADD r9, r9, r9, LSL #1
        ADD r9, r2, r9, LSL #2        @ &verts[a]
        LDMIA r9, {r9-r11}            @ x0 y0 z0
        CMP r11, #0
        BLE QuadQueueNext
        MOV r7, r7, LSR #16
        ADD r7, r7, r7, LSL #1
        ADD r7, r2, r7, LSL #2        @ &verts[b]
        LDMIA r7, {r7, r12, r14}      @ x1 y1 z1
        CMP r14, #0
        BLE QuadQueueNext
        ADD r11, r11, r14
        SUB r7, r7, r9                @ dx1
        SUB r12, r12, r10             @ dy1
        MOV r3, r8, LSR #16
        ADD r3, r3, r3, LSL #1
        ADD r3, r2, r3, LSL #2        @ &verts[e]
        LDR r3, [r3, #8]              @ z3; x3/y3 only if needed below
        CMP r3, #0
        BLE QuadQueueNext
        ADD r11, r11, r3
        AND r8, r8, #0xFF
        ADD r8, r8, r8, LSL #1
        ADD r8, r2, r8, LSL #2        @ &verts[c]
        LDMIA r8, {r3, r8, r14}       @ x2 y2 z2
        CMP r14, #0
        BLE QuadQueueNext
        ADD r11, r11, r14             @ z0 + z1 + z2 + z3
        SUB r3, r3, r9                @ dx2
        SUB r8, r8, r10               @ dy2
        MUL r14, r7, r8
        MUL r7, r12, r3
        SUBS r14, r14, r7             @ orient2d(a, b, c)
        BGT QuadQueueVisible
        LDR r7, [r0, #4]              @ reload e: no register kept it
        MOV r7, r7, LSR #16
        ADD r7, r7, r7, LSL #1
        ADD r7, r2, r7, LSL #2
        LDMIA r7, {r7, r12}           @ x3 y3
        SUB r7, r7, r9                @ dx3
        SUB r12, r12, r10             @ dy3
        MUL r14, r3, r12
        MUL r9, r8, r7
        SUBS r14, r14, r9             @ orient2d(a, c, e)
        BLE QuadQueueNext

QuadQueueVisible:
        LDMIA sp, {r3, r7, r8}        @ m31..m33 >> 8
        ADD r9, r0, #12
        LDMIA r9, {r9, r10, r12}      @ normal
        MOV r9, r9, ASR #8
        MUL r3, r9, r3
        MOV r10, r10, ASR #8
        MLA r3, r10, r7, r3
        MOV r12, r12, ASR #8
        MLA r3, r12, r8, r3           @ light_z
        MOV r3, r3, ASR #11
        ADD r3, r3, #31
        CMP r3, #0
        MOVLT r3, #0
        CMP r3, #63
        MOVGT r3, #63
        LDR r7, [r0, #8]
        BIC r7, r7, #0x7F             @ d = (d & 0xFF80) | light; pad kept
        ORR r7, r7, r3
        STR r7, [r0, #8]
        ADD r11, r11, r11, LSL #1
        MOV r11, r11, ASR #10
        CMP r11, #255
        MOVGT r11, #255               @ depth = min(sum * 3 >> 10, MAXDEPTH - 1)
        CMP r11, r5
        MOVLT r5, r11
        CMP r11, r6
        MOVGT r6, r11
        LDR r7, [r4, r11, LSL #2]
        STR r11, [r0, #24]
        STR r7, [r0, #28]             @ next = queue[depth]
        STR r0, [r4, r11, LSL #2]     @ queue[depth] = quad
QuadQueueNext:
        ADD r0, r0, #32
        SUBS r1, r1, #1
        BNE QuadQueueLoop
QuadQueueDone:
        ADD sp, sp, #12
        MOV r0, r6, LSL #16
        ORR r0, r0, r5
        LDMFD sp!, {r4-r11,pc}
        .ltorg
