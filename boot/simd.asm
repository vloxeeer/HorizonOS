; ============================================================================
; HorizonOS 2.0.0 "Aurora Fluent Edition"
; boot/simd.asm — 128-bit SSE2 Accelerated Memory & Alpha Blending Primitives
; ============================================================================

BITS 32
section .text

global simd_is_sse2_supported
global fast_memcpy_sse2
global fast_memcpy_wc_sse2
global fast_memset32_sse2
global fast_alpha_blend_sse2

; bool simd_is_sse2_supported(void)
simd_is_sse2_supported:
    push ebx
    mov eax, 1
    cpuid
    test edx, (1 << 26)         ; Bit 26: SSE2
    jz .no
    mov eax, 1
    pop ebx
    ret
.no:
    xor eax, eax
    pop ebx
    ret

; void fast_memcpy_sse2(void *dst, const void *src, uint32_t bytes)
fast_memcpy_sse2:
    push edi
    push esi
    mov edi, [esp + 12]         ; dst
    mov esi, [esp + 16]         ; src
    mov ecx, [esp + 20]         ; bytes

    cmp ecx, 64
    jb .tail_bytes

    ; Выравниваем dst до 16 байт
.align_loop:
    test edi, 15
    jz .aligned
    mov al, [esi]
    mov [edi], al
    inc esi
    inc edi
    dec ecx
    jnz .align_loop
    jmp .done

.aligned:
    mov edx, ecx
    shr ecx, 6                  ; блоков по 64 байта
    jz .rem16
.loop64:
    movdqu xmm0, [esi]
    movdqu xmm1, [esi + 16]
    movdqu xmm2, [esi + 32]
    movdqu xmm3, [esi + 48]
    movdqa [edi], xmm0
    movdqa [edi + 16], xmm1
    movdqa [edi + 32], xmm2
    movdqa [edi + 48], xmm3
    add esi, 64
    add edi, 64
    dec ecx
    jnz .loop64

.rem16:
    mov ecx, edx
    and ecx, 63
.tail_bytes:
    mov edx, ecx
    shr ecx, 2
    rep movsd
    mov ecx, edx
    and ecx, 3
    rep movsb

.done:
    pop esi
    pop edi
    ret

; void fast_memcpy_wc_sse2(void *lfb_dst, const void *src, uint32_t bytes)
; Использует non-temporal stores (movntdq) + sfence для Write-Combining LFB
fast_memcpy_wc_sse2:
    push edi
    push esi
    mov edi, [esp + 12]
    mov esi, [esp + 16]
    mov ecx, [esp + 20]

    cmp ecx, 64
    jb .wc_tail

.wc_align:
    test edi, 15
    jz .wc_aligned
    mov al, [esi]
    mov [edi], al
    inc esi
    inc edi
    dec ecx
    jnz .wc_align
    jmp .wc_done

.wc_aligned:
    mov edx, ecx
    shr ecx, 6
    jz .wc_rem
.wc_loop64:
    movdqu xmm0, [esi]
    movdqu xmm1, [esi + 16]
    movdqu xmm2, [esi + 32]
    movdqu xmm3, [esi + 48]
    movntdq [edi], xmm0
    movntdq [edi + 16], xmm1
    movntdq [edi + 32], xmm2
    movntdq [edi + 48], xmm3
    add esi, 64
    add edi, 64
    dec ecx
    jnz .wc_loop64
    sfence

.wc_rem:
    mov ecx, edx
    and ecx, 63
.wc_tail:
    mov edx, ecx
    shr ecx, 2
    rep movsd
    mov ecx, edx
    and ecx, 3
    rep movsb

.wc_done:
    pop esi
    pop edi
    ret

; void fast_memset32_sse2(uint32_t *dst, uint32_t val, uint32_t count)
fast_memset32_sse2:
    push edi
    mov edi, [esp + 8]          ; dst
    mov eax, [esp + 12]         ; val (32-bit ARGB)
    mov ecx, [esp + 16]         ; pixel count

    cmp ecx, 8
    jb .ms_tail

.ms_align:
    test edi, 15
    jz .ms_aligned
    mov [edi], eax
    add edi, 4
    dec ecx
    jnz .ms_align
    jmp .ms_done

.ms_aligned:
    movd xmm0, eax
    pshufd xmm0, xmm0, 0x00     ; 4 одинаковых 32-битных пикселя в xmm0
    mov edx, ecx
    shr ecx, 4                  ; по 16 пикселей (64 байта) за итерацию
    jz .ms_rem
.ms_loop16:
    movdqa [edi], xmm0
    movdqa [edi + 16], xmm0
    movdqa [edi + 32], xmm0
    movdqa [edi + 48], xmm0
    add edi, 64
    dec ecx
    jnz .ms_loop16

.ms_rem:
    mov ecx, edx
    and ecx, 15
.ms_tail:
    rep stosd

.ms_done:
    pop edi
    ret

; void fast_alpha_blend_sse2(uint32_t *dst, const uint32_t *src, uint32_t count)
; Смешивает count пикселей src (ARGB) поверх dst:
;   out_ch = (src_ch * a + dst_ch * (255 - a) + 128) >> 8
fast_alpha_blend_sse2:
    push edi
    push esi
    push ebx
    mov edi, [esp + 16]         ; dst
    mov esi, [esp + 20]         ; src
    mov ecx, [esp + 24]         ; count

    test ecx, ecx
    jz .ab_done

    pxor xmm7, xmm7             ; xmm7 = 0
    mov eax, 0x00FF00FF
    movd xmm6, eax
    pshufd xmm6, xmm6, 0x00     ; xmm6 = 8 x 0x00FF (255)
    mov eax, 0x00800080
    movd xmm5, eax
    pshufd xmm5, xmm5, 0x00     ; xmm5 = 8 x 128 (округление)

    ; Обрабатываем по 2 пикселя (64 бита) за итерацию через 16-битные слова в xmm
    mov edx, ecx
    shr ecx, 1
    jz .ab_tail

.ab_loop2:
    movq xmm0, [esi]            ; src[0..1]
    movq xmm1, [edi]            ; dst[0..1]

    punpcklbw xmm0, xmm7        ; xmm0 = [a1,r1,g1,b1, a0,r0,g0,b0] (words)
    punpcklbw xmm1, xmm7        ; xmm1 = dst unpacked

    ; Размножаем alpha каждого пикселя в 4 слова:
    ; low pixel alpha = word 3, high pixel alpha = word 7
    pshuflw xmm2, xmm0, 0xFF    ; low 4 words = a0
    pshufhw xmm2, xmm2, 0xFF    ; high 4 words = a1

    movdqa xmm3, xmm6
    psubw  xmm3, xmm2           ; xmm3 = 255 - alpha

    pmullw xmm0, xmm2           ; src * alpha
    pmullw xmm1, xmm3           ; dst * (255 - alpha)
    paddusw xmm0, xmm1
    paddusw xmm0, xmm5          ; + 128
    psrlw  xmm0, 8              ; / 256

    packuswb xmm0, xmm7         ; обратно в байты (low 8 bytes)
    movq [edi], xmm0

    add esi, 8
    add edi, 8
    dec ecx
    jnz .ab_loop2

.ab_tail:
    test edx, 1
    jz .ab_done

    ; Хвостовой 1 пиксель
    movd xmm0, [esi]
    movd xmm1, [edi]
    punpcklbw xmm0, xmm7
    punpcklbw xmm1, xmm7
    pshuflw xmm2, xmm0, 0xFF
    movdqa xmm3, xmm6
    psubw xmm3, xmm2
    pmullw xmm0, xmm2
    pmullw xmm1, xmm3
    paddusw xmm0, xmm1
    paddusw xmm0, xmm5
    psrlw xmm0, 8
    packuswb xmm0, xmm7
    movd [edi], xmm0

.ab_done:
    pop ebx
    pop esi
    pop edi
    ret

section .note.GNU-stack noalloc noexec nowrite progbits
