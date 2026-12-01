/* Street Fighter Alpha: Warriors' Dreams (PS1, USA SLUS_001.97)
 * Fast 8 MB Pre-Decoded Raw Tile Blitter ('8WAR') + DSM1 multi-tile sprite decoder
 * + fast word-level H/V flip.
 *
 * Linked at 0x801d4000 (inside 6 KB zero cave 0x801d4000..0x801d5800).
 * Hook at 0x80152d98:
 *   j    sfa_dsm_entry
 *   nop
 *
 * Entry ABI (from sole caller 0x80152774):
 *   a0 = src_ptr (CHR_base + offset)
 *   a1 = dst_ptr (uncompressed sprite buffer, 4-byte aligned)
 *   v0 = CHR_base (*(*(0x1f80002c)))
 *   *(s8*)(0x1f800031) = flip flags (bit 0 = H-flip, bit 1 = V-flip)
 *
 * Dispatch on *(u32*)(v0):
 *   '8WAR' (0x52415738): 8 MB mode pre-decoded raw 128B tiles in upper RAM (ZERO runtime decompression!)
 *                        Chunk header at a0: u16 n_tiles @ +0, u32 raw_ptr @ +4
 *   'DSM1' (0x314d5344): 2 MB mode on-the-fly DSM1 decoder ([u16 n_tiles][u8 len][DSM1...]...)
 *   other:               executes displaced instructions and jumps to 0x80152da0 (stock LZSS decoder).
 */
        .set    noreorder
        .set    noat
        .globl  sfa_dsm_entry
        .globl  dsm_dec
        .globl  sfa_dsm_calls

#define RB              0x03f0      /* 8-byte row ring in untouched scratchpad */
#define STOCK_CONT      0x80152da0
#define RAM8_RAW_HITS   0x0020      /* offset of hdr->raw_hits from 0x80200000 */

        .text
sfa_dsm_entry:
        lwl     $t0, 3($v0)
        lwr     $t0, 0($v0)
        lui     $t1, 0x5241         /* '8WAR' = 0x52415738 */
        ori     $t1, $t1, 0x5738
        beq     $t0, $t1, fast_raw_8mb
        lui     $t1, 0x314d         /* 'DSM1' = 0x314d5344 */
        ori     $t1, $t1, 0x5344
        bne     $t0, $t1, fallback_stock
        move    $a3, $v0            /* $a3 = DSM1 model base */

        /* Count DSM1 runtime decode calls (safe lower-RAM counter) */
        lui     $t0, %hi(sfa_dsm_calls)
        lw      $t1, %lo(sfa_dsm_calls)($t0)
        addiu   $sp, $sp, -28
        addiu   $t1, $t1, 1
        sw      $t1, %lo(sfa_dsm_calls)($t0)
        sw      $ra, 24($sp)
        sw      $s0, 20($sp)
        sw      $s1, 16($sp)
        sw      $s2, 12($sp)
        sw      $s3, 8($sp)

        move    $s0, $a1            /* $s0 = dst_base */
        move    $s1, $a1            /* $s1 = cur_dst */
        lhu     $s2, 0($a0)         /* $s2 = n_tiles */
        addiu   $s3, $a0, 2         /* $s3 = cur_src */
        beqz    $s2, done_all
        nop

tile_loop:
        lbu     $t0, 0($s3)         /* stream_len */
        addiu   $a0, $s3, 1         /* bitstream start */
        move    $a1, $s1            /* dst for this 128B tile */
        addu    $s3, $a0, $t0       /* advance $s3 to next tile */
        bal     dsm_dec
        ori     $a2, $zero, 128
        addiu   $s2, $s2, -1
        bnez    $s2, tile_loop
        addiu   $s1, $s1, 128
        b       done_tiles
        nop

/* ================================================================ 8 MB Zero-Decompression Raw Tile Copy */
fast_raw_8mb:
        /* Only ever reached when *(u32*)CHR_base == '8WAR' (verified 8 MB mode) */
        lui     $t0, 0x8020
        lw      $t1, RAM8_RAW_HITS($t0)
        addiu   $sp, $sp, -28
        addiu   $t1, $t1, 1
        sw      $t1, RAM8_RAW_HITS($t0)
        sw      $ra, 24($sp)
        sw      $s0, 20($sp)
        sw      $s1, 16($sp)
        sw      $s2, 12($sp)
        sw      $s3, 8($sp)

        move    $s0, $a1            /* $s0 = dst_base */
        move    $s1, $a1            /* $s1 = cur_dst */
        lhu     $s2, 0($a0)         /* $s2 = n_tiles */
        lw      $t2, 4($a0)         /* $t2 = pre-decoded raw_ptr in upper 8 MB RAM (4B aligned) */
        beqz    $s2, done_all
        sll     $t3, $s2, 7         /* total bytes = n_tiles * 128 */
        addu    $s1, $s0, $t3       /* $s1 = dst_end */

        /* Fast 32-word (128B) per-tile copy: 8 words (32B) x 4 iterations per tile */
        move    $t1, $s0
        sll     $t4, $s2, 2         /* total 32-byte blocks = n_tiles * 4 */
raw_copy_loop:
        lw      $v0,  0($t2)
        lw      $v1,  4($t2)
        lw      $t5,  8($t2)
        lw      $t6, 12($t2)
        lw      $t7, 16($t2)
        lw      $t8, 20($t2)
        lw      $t9, 24($t2)
        lw      $at, 28($t2)
        sw      $v0,  0($t1)
        sw      $v1,  4($t1)
        sw      $t5,  8($t1)
        sw      $t6, 12($t1)
        sw      $t7, 16($t1)
        sw      $t8, 20($t1)
        sw      $t9, 24($t1)
        sw      $at, 28($t1)
        addiu   $t2, $t2, 32
        addiu   $t4, $t4, -1
        bnez    $t4, raw_copy_loop
        addiu   $t1, $t1, 32

done_tiles:
        /* Check flip flags at 0x1f800031 */
        lui     $t0, 0x1f80
        lbu     $s2, 49($t0)        /* $s2 = flip flags (bit 0 = H, bit 1 = V) */
        nop
        andi    $t0, $s2, 1
        beqz    $t0, chk_vflip
        nop

        /* Fast word-at-a-time H-flip across every 8-byte chunk in [$s0 .. $s1) */
        move    $t1, $s0
        lui     $t8, 0x0f0f
        ori     $t8, $t8, 0x0f0f
        lui     $t9, 0x00ff
        ori     $t9, $t9, 0x00ff
hloop:  lw      $v0, 0($t1)
        lw      $v1, 4($t1)
        /* nibble-reverse $v0 -> $t3 */
        and     $t3, $v0, $t8
        sll     $t3, $t3, 4
        srl     $t4, $v0, 4
        and     $t4, $t4, $t8
        or      $t3, $t3, $t4
        and     $t4, $t3, $t9
        sll     $t4, $t4, 8
        srl     $t3, $t3, 8
        and     $t3, $t3, $t9
        or      $t3, $t3, $t4
        sll     $t4, $t3, 16
        srl     $t3, $t3, 16
        or      $t3, $t3, $t4
        /* nibble-reverse $v1 -> $t5 */
        and     $t5, $v1, $t8
        sll     $t5, $t5, 4
        srl     $t6, $v1, 4
        and     $t6, $t6, $t8
        or      $t5, $t5, $t6
        and     $t6, $t5, $t9
        sll     $t6, $t6, 8
        srl     $t5, $t5, 8
        and     $t5, $t5, $t9
        or      $t5, $t5, $t6
        sll     $t6, $t5, 16
        srl     $t5, $t5, 16
        or      $t5, $t5, $t6
        sw      $t5, 0($t1)
        sw      $t3, 4($t1)
        addiu   $t1, $t1, 8
        bne     $t1, $s1, hloop
        nop

chk_vflip:
        andi    $t0, $s2, 2
        beqz    $t0, done_all
        nop
        /* V-flip: XOR 0x780 swaps 128-byte rows r <-> (15 - r) inside each 2048-byte block */
        move    $t0, $s0            /* block ptr */
vblk:   sltu    $at, $t0, $s1
        beqz    $at, done_all
        move    $t1, $t0            /* top row (r = 0..7) */
        addiu   $t2, $t0, 0x780     /* bottom row (15 - r) */
        ori     $t3, $zero, 8       /* 8 row pairs per 2048B block */
vrow:   ori     $t4, $zero, 32      /* 32 words = 128 bytes per row */
        move    $t5, $t1
        move    $t6, $t2
vword:  lw      $v0, 0($t5)
        lw      $v1, 0($t6)
        addiu   $t4, $t4, -1
        sw      $v1, 0($t5)
        sw      $v0, 0($t6)
        addiu   $t5, $t5, 4
        bnez    $t4, vword
        addiu   $t6, $t6, 4
        addiu   $t1, $t1, 128
        addiu   $t2, $t2, -128
        addiu   $t3, $t3, -1
        bnez    $t3, vrow
        nop
        b       vblk
        addiu   $t0, $t0, 2048

done_all:
        lw      $ra, 24($sp)
        lw      $s0, 20($sp)
        lw      $s1, 16($sp)
        lw      $s2, 12($sp)
        lw      $s3, 8($sp)
        jr      $ra
        addiu   $sp, $sp, 28

fallback_stock:
        addiu   $sp, $sp, -16
        j       STOCK_CONT
        move    $t0, $a0

/* ================================================================ DSM1 single-tile decoder (128 B contiguous)
 * C-callable MIPS O32 ABI: void dsm_dec(const u8 *stream, u8 *dst, u32 nbytes, const u8 *model)
 */
dsm_dec:
        lbu     $t3, 0($a0)
        lbu     $v0, 1($a0)
        lbu     $v1, 2($a0)
        lbu     $t8, 3($a0)
        lbu     $t9, 4($a0)
        sll     $v0, $v0, 24
        sll     $v1, $v1, 16
        sll     $t8, $t8, 8
        or      $v0, $v0, $v1
        or      $t8, $t8, $t9
        lhu     $t9, 8($a3)
        or      $t0, $v0, $t8
        addiu   $a0, $a0, 5
        addu    $t5, $a1, $a2
        addu    $a2, $t9, $a3
        lui     $t2, 0x1f80
        ori     $t2, $t2, RB
        addu    $t6, $t2, $t3
        addiu   $v0, $zero, -1
        sw      $v0, 0($t2)
        sw      $v0, 4($t2)
        ori     $t1, $zero, 16
        ori     $t4, $zero, 0xff
        b       msym
        addiu   $t3, $a3, 0xf00

mesc:   srl     $v0, $t0, 24
        sll     $t0, $t0, 8
        addiu   $t1, $t1, -8
        b       mgot + 4
        sll     $v0, $v0, 4

msym:   lbu     $v0, 0($t2)
msym1:  srl     $t8, $t0, 25
        addu    $v0, $v0, $t3
        lbu     $t7, 76($v0)
        andi    $t8, $t8, 0x7e
        addu    $t8, $t8, $a3
        addiu   $a1, $a1, 1
        sll     $v0, $t7, 7
        addu    $v0, $v0, $t8
        lh      $v0, 4172($v0)
        addiu   $t2, $t2, 1
mgot:   bltz    $v0, mspecial
        andi    $v1, $v0, 15
        srl     $t4, $v0, 4
        sllv    $t0, $t0, $v1
        subu    $t1, $t1, $v1
        andi    $t3, $v0, 0xf00
        sb      $t4, -1($a1)
        sb      $t4, -1($t2)
        bltz    $t1, mrefill
        addu    $t3, $t3, $a3
mchk:   bne     $t2, $t6, msym1
        lbu     $v0, 0($t2)
mrow:   lui     $t2, 0x1f80
        bne     $a1, $t5, msym
        ori     $t2, $t2, RB
dret:   jr      $ra
        nop

mrefill:
        lbu     $v0, 0($a0)
        lbu     $v1, 1($a0)
        subu    $t9, $zero, $t1
        sll     $v0, $v0, 8
        or      $v0, $v0, $v1
        sllv    $v0, $v0, $t9
        or      $t0, $t0, $v0
        addiu   $a0, $a0, 2
        bne     $t2, $t6, msym
        addiu   $t1, $t1, 16
        b       mrow
        nop

mspecial:
        sll     $t9, $v0, 17
        bltz    $t9, mlong
        sll     $t9, $v0, 19
        sllv    $t0, $t0, $v1
        bltz    $t9, mesc
        subu    $t1, $t1, $v1
        srl     $t8, $v0, 3
        andi    $t8, $t8, 0x3e
        addu    $t8, $t8, $a3
        lhu     $t8, 12($t8)
        addiu   $a1, $a1, -1
        addiu   $t2, $t2, -1
        andi    $at, $v0, 0x2000
        sll     $t3, $t4, 8
        or      $t3, $t3, $t4
        sll     $v0, $t3, 16
        b       mseg
        or      $t3, $t3, $v0

mseg:   subu    $v1, $t6, $t2
        sltu    $v0, $t8, $v1
        beqz    $v0, 1f
        subu    $t9, $t8, $v1
        move    $v1, $t8
        move    $t9, $zero
1:      addu    $t7, $t2, $v1
        bnez    $at, mfill
        nop
2:      lbu     $t8, 0($t2)
        addiu   $t2, $t2, 1
        sb      $t8, 0($a1)
        bne     $t2, $t7, 2b
        addiu   $a1, $a1, 1
        b       mwrap
        lbu     $t4, -1($t2)

mfill:  sb      $t4, 0($t2)
        addiu   $t2, $t2, 1
        sb      $t4, 0($a1)
        bne     $t2, $t7, mfill
        addiu   $a1, $a1, 1

mwrap:  bne     $t2, $t6, 6f
        move    $t8, $t9
        lui     $t2, 0x1f80
        beq     $a1, $t5, dret
        ori     $t2, $t2, RB
6:      bnez    $t8, mseg
        nop
        andi    $t3, $t4, 0xf0
        sll     $t3, $t3, 4
        bltz    $t1, mrefill
        addu    $t3, $t3, $a3
        b       msym
        nop

mlong:  sll     $t9, $t7, 5
        addu    $t9, $t9, $a2
        lw      $v0, 0($t9)
        lw      $v1, 4($t9)
        srl     $t8, $t0, 20
        andi    $at, $v0, 0xffff
        sltu    $at, $t8, $at
        bnez    $at, mlf
        ori     $t7, $zero, 5
        andi    $at, $v1, 0xffff
        sltu    $at, $t8, $at
        move    $v0, $v1
        bnez    $at, mlf
        ori     $t7, $zero, 4
1:      lw      $v0, 8($t9)
        addiu   $t9, $t9, 4
        andi    $at, $v0, 0xffff
        sltu    $at, $t8, $at
        beqz    $at, 1b
        addiu   $t7, $t7, -1
mlf:    sra     $v0, $v0, 16
        srlv    $t8, $t8, $t7
        sll     $t8, $t8, 1
        addu    $v0, $v0, $t8
        addu    $v0, $v0, $a3
        lh      $v0, 0($v0)
        b       mgot
        nop

        .balign 16
sfa_dsm_calls:
        .word   0
