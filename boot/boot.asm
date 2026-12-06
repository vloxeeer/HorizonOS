; ============================================================================
; HorizonOS v1.0 "Aurora"
; boot/boot.asm — Точка входа ядра (Multiboot 1, GRUB2)
; ============================================================================
; Что здесь происходит, по шагам:
;
; 1. GRUB2 находит в первых 8 КБ файла ядра заголовок Multiboot
;    (секция .multiboot): magic 0x1BADB002 + flags + checksum.
;    Условие: (magic + flags + checksum) mod 2^32 == 0.
;    Флаги:
;      bit 0 (0x01) — выравнивание модулей по 4 КБ;
;      bit 1 (0x02) — передавать карту памяти (mem_* / mmap_*);
;      bit 2 (0x04) — запрос видеорежима (mode_type, width, height, depth).
;    ВАЖНО: bit 16 (AOUT_KLUDGE) НЕ выставлен, так как ядро собрано
;    в формате ELF32 — GRUB сам читает программные заголовки ELF.
;    Но при flags[2]=1 спецификация Multiboot требует присутствия 5
;    зарезервированных полей адресов (dd 0) перед полями видеорежима,
;    чтобы mode_type оказался строго по смещению +32.
;
; 2. GRUB загружает ELF32-ядро по адресу 0x100000 (1 МБ, см. linker.ld),
;    отключает прерывания (CLI), переводит CPU в 32-битный Protected Mode,
;    выставляет графический режим VBE (1024x768x32 с fallback в grub.cfg)
;    и передаёт управление на _start с:
;      EAX = 0x2BADB002  (MULTIBOOT_BOOTLOADER_MAGIC)
;      EBX = физический адрес структуры multiboot_info_t
;
; 3. _start сохраняет EAX/EBX, настраивает стек (16 КБ, см. ниже),
;    сбрасывает флаг направления (CLD — требование System V ABI для C),
;    выравнивает ESP по 16 байтам и вызывает kernel_main(magic, info).
;
; 4. Если kernel_main когда-либо вернётся, CPU уходит в вечный цикл
;    CLI + HLT.
;
; Синтаксис: NASM (Netwide Assembler), формат elf32 (-f elf32).
; ============================================================================

BITS 32

; ----------------------------------------------------------------------------
; Секция заголовка Multiboot. Должна быть в первых 8 КБ файла и align 4.
; ----------------------------------------------------------------------------
section .multiboot progbits alloc noexec nowrite align=4

MULTIBOOT_HEADER_MAGIC equ 0x1BADB002
; ALIGN (bit 0) | MEMINFO (bit 1) | VIDEO_MODE (bit 2) = 0x00000007
MULTIBOOT_FLAGS        equ 0x00000007
MULTIBOOT_CHECKSUM     equ -(MULTIBOOT_HEADER_MAGIC + MULTIBOOT_FLAGS)

    dd MULTIBOOT_HEADER_MAGIC  ; +0:  magic (0x1BADB002)
    dd MULTIBOOT_FLAGS         ; +4:  flags (0x00000007)
    dd MULTIBOOT_CHECKSUM      ; +8:  checksum
    dd 0                       ; +12: header_addr (не используется для ELF)
    dd 0                       ; +16: load_addr
    dd 0                       ; +20: load_end_addr
    dd 0                       ; +24: bss_end_addr
    dd 0                       ; +28: entry_addr
    dd 0                       ; +32: mode_type (0 = линейный графический режим)
    dd 1024                    ; +36: предпочтительная ширина (1024 px)
    dd 768                     ; +40: предпочтительная высота (768 px)
    dd 32                      ; +44: предпочтительная глубина цвета (32 bpp)

; ----------------------------------------------------------------------------
; Текстовая секция: точка входа _start
; ----------------------------------------------------------------------------
section .text

global _start
extern kernel_main

_start:
    ; --- Гарантируем выключенные прерывания и прямое направление строк ---
    cli
    cld

    ; --- Сохраняем аргументы Multiboot: EAX=magic (0x2BADB002), EBX=info* ---
    mov esi, eax        ; ESI = bootloader magic
    mov edi, ebx        ; EDI = указатель на multiboot_info_t

    ; --- Настраиваем стек ядра (16 КБ в .bss) ---
    mov esp, stack_top

    ; --- Выравниваем ESP по 16 байтам перед передачей аргументов ---
    ; Для System V i386 ABI перед CALL ESP желательно кратен 16
    ; (после push 2 аргументов по 4 байта вычтем 8 — значит выравниваем
    ; ESP до 16, затем sub esp, 8 для сохранения 16-байтного выравнивания).
    and esp, 0xFFFFFFF0
    sub esp, 8

    ; --- Вызываем kernel_main(magic, info) по соглашению cdecl ---
    push edi            ; второй аргумент: multiboot_info_t *info
    push esi            ; первый аргумент: uint32_t magic
    call kernel_main
    add esp, 16

    ; --- Если kernel_main вернулся: вечная остановка CPU ---
.hang:
    cli
    hlt
    jmp .hang

; ----------------------------------------------------------------------------
; Стек ядра: 16 КБ в .bss (не увеличивает размер файла ядра на диске)
; ----------------------------------------------------------------------------
section .bss
alignb 16

global stack_top
stack_bottom:
    resb 16384          ; 16 КБ
stack_top:

; ----------------------------------------------------------------------------
; Пометка неисполняемого стека для GNU ld (убирает предупреждение RWX/execstack)
; ----------------------------------------------------------------------------
section .note.GNU-stack noalloc noexec nowrite progbits
