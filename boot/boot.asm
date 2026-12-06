; ============================================================================
; HorizonOS 2.0.0 "Aurora Fluent Edition"
; boot/boot.asm — Multiboot 1 Entry Point & SSE2 Hardware Activation
; ============================================================================

BITS 32

section .multiboot progbits alloc noexec nowrite align=4

MULTIBOOT_HEADER_MAGIC equ 0x1BADB002
MULTIBOOT_FLAGS        equ 0x00000007 ; ALIGN | MEMINFO | VIDEO_MODE
MULTIBOOT_CHECKSUM     equ -(MULTIBOOT_HEADER_MAGIC + MULTIBOOT_FLAGS)

    dd MULTIBOOT_HEADER_MAGIC
    dd MULTIBOOT_FLAGS
    dd MULTIBOOT_CHECKSUM
    dd 0
    dd 0
    dd 0
    dd 0
    dd 0
    dd 0        ; mode_type = 0 (Linear Graphics)
    dd 1280     ; width
    dd 720      ; height
    dd 32       ; bpp

section .text

global _start
extern kernel_main

; Включаем FPU, SSE и SSE2 на уровне CR0/CR4 при наличии поддержки CPU
enable_sse2:
    mov eax, 1
    cpuid
    test edx, (1 << 25)         ; Bit 25: SSE
    jz .no_sse

    mov eax, cr0
    and eax, ~(1 << 2)          ; CR0.EM = 0 (разрешить x87/SSE)
    or  eax, (1 << 1) | (1 << 5); CR0.MP = 1, CR0.NE = 1
    mov cr0, eax

    mov eax, cr4
    or  eax, (1 << 9) | (1 << 10) ; CR4.OSFXSR = 1, CR4.OSXMMEXCPT = 1
    mov cr4, eax

    fninit
.no_sse:
    ret

_start:
    cli
    cld

    mov esi, eax                ; Multiboot magic
    mov edi, ebx                ; Multiboot info pointer

    mov esp, stack_top
    and esp, 0xFFFFFFF0

    call enable_sse2

    sub esp, 8
    push edi
    push esi
    call kernel_main
    add esp, 16

.hang:
    cli
    hlt
    jmp .hang

section .bss
alignb 16

global stack_top
stack_bottom:
    resb 32768                  ; 32 КБ стек ядра
stack_top:

section .note.GNU-stack noalloc noexec nowrite progbits
