; ============================================================================
; HorizonOS v1.0 "Aurora"
; boot/interrupts.asm — Низкоуровневые обработчики прерываний и переключение задач
; ============================================================================
; КОНТРАКТ: структура registers_t (include/idt.h, Фаза 2)
; ----------------------------------------------------------------------------
; Стек растёт вниз (к меньшим адресам), поэтому последний PUSH оказывается
; по смещению 0 структуры registers_t:
;
;   offset  field
;   ------  ---------------------------------------------------------
;    0      gs          <- push gs (последний push перед вызовом C)
;    4      fs          <- push fs
;    8      es          <- push es
;   12      ds          <- push ds
;   16      edi         <- pusha (EDI пушится последним)
;   20      esi         <- pusha
;   24      ebp         <- pusha
;   28      esp         <- pusha (значение ESP до pusha)
;   32      ebx         <- pusha
;   36      edx         <- pusha
;   40      ecx         <- pusha
;   44      eax         <- pusha (EAX пушится первым)
;   48      int_no      <- номер вектора IDT (пушится стабом ПОСЛЕ err_code)
;   52      err_code    <- код ошибки CPU или dummy 0 (пушится ПЕРВЫМ!)
;   56      eip         <- положен CPU при прерывании
;   60      cs          <- положен CPU
;   64      eflags      <- положен CPU
;   68      useresp     <- положен CPU только при смене привилегий CPL 3 -> 0
;   72      ss          <- положен CPU только при смене привилегий CPL 3 -> 0
;
; Итого registers_t = 19 * 4 = 76 байт.
; ВАЖНО: В ISR_NOERR и IRQ сначала пушится dummy 0 (err_code по +52),
; а затем номер вектора (int_no по +48) — точно так же, как в ISR_ERR
; (где CPU уже положил err_code по +52, а стаб пушит int_no по +48).
; ============================================================================

BITS 32

; ----------------------------------------------------------------------------
; Макросы для генерации ISR-стабов (исключения CPU 0..31)
; ----------------------------------------------------------------------------

; ISR_NOERR n — вектор n БЕЗ аппаратного кода ошибки:
; пушим dummy err_code = 0, затем int_no = n.
%macro ISR_NOERR 1
global isr%1
isr%1:
    push byte 0         ; err_code = 0 (offset +52)
    push byte %1        ; int_no = %1  (offset +48)
    jmp isr_common_stub
%endmacro

; ISR_ERR n — вектор n С аппаратным кодом ошибки (CPU уже положил err_code):
; пушим только int_no = n.
%macro ISR_ERR 1
global isr%1
isr%1:
    push byte %1        ; int_no = %1  (offset +48; err_code от CPU на +52)
    jmp isr_common_stub
%endmacro

; ----------------------------------------------------------------------------
; Все 32 исключения CPU (ISR 0..31) согласно Intel SDM / AMD APM
; ----------------------------------------------------------------------------

ISR_NOERR 0     ; #DE Division by Zero
ISR_NOERR 1     ; #DB Debug
ISR_NOERR 2     ; NMI (Non-Maskable Interrupt)
ISR_NOERR 3     ; #BP Breakpoint (INT3)
ISR_NOERR 4     ; #OF Overflow
ISR_NOERR 5     ; #BR Bound Range Exceeded
ISR_NOERR 6     ; #UD Invalid Opcode
ISR_NOERR 7     ; #NM Device Not Available (x87/SSE)
ISR_ERR   8     ; #DF Double Fault (err_code = 0 от CPU)
ISR_NOERR 9     ; Coprocessor Segment Overrun
ISR_ERR   10    ; #TS Invalid TSS
ISR_ERR   11    ; #NP Segment Not Present
ISR_ERR   12    ; #SS Stack-Segment Fault
ISR_ERR   13    ; #GP General Protection Fault
ISR_ERR   14    ; #PF Page Fault (CR2 содержит линейный адрес сбоя)
ISR_NOERR 15    ; Reserved
ISR_NOERR 16    ; #MF x87 FPU Floating-Point Error
ISR_ERR   17    ; #AC Alignment Check
ISR_NOERR 18    ; #MC Machine Check
ISR_NOERR 19    ; #XM SIMD Floating-Point Exception
ISR_NOERR 20    ; #VE Virtualization Exception
ISR_ERR   21    ; #CP Control Protection Exception
ISR_NOERR 22    ; Reserved
ISR_NOERR 23    ; Reserved
ISR_NOERR 24    ; Reserved
ISR_NOERR 25    ; Reserved
ISR_NOERR 26    ; Reserved
ISR_NOERR 27    ; Reserved
ISR_NOERR 28    ; #HV Hypervisor Injection Exception
ISR_ERR   29    ; #VC VMM Communication Exception
ISR_ERR   30    ; #SX Security Exception
ISR_NOERR 31    ; Reserved

; ----------------------------------------------------------------------------
; Макросы для генерации IRQ-стабов (векторы IDT 32..47)
; ----------------------------------------------------------------------------

%macro IRQ 1
global irq%1
irq%1:
    push byte 0             ; err_code = 0 (offset +52)
    push byte (32 + %1)     ; int_no = 32 + %1 (offset +48)
    jmp irq_common_stub
%endmacro

IRQ 0    ; PIT Timer (1000 Гц) — планировщик задач
IRQ 1    ; PS/2 Keyboard
IRQ 2    ; PIC Cascade
IRQ 3    ; COM2
IRQ 4    ; COM1
IRQ 5    ; LPT2 / Sound
IRQ 6    ; Floppy
IRQ 7    ; LPT1 / Spurious IRQ7
IRQ 8    ; RTC (CMOS)
IRQ 9    ; ACPI / PCI
IRQ 10   ; PCI / USB
IRQ 11   ; PCI / NIC / Video
IRQ 12   ; PS/2 Mouse
IRQ 13   ; x87 FPU
IRQ 14   ; ATA Primary
IRQ 15   ; ATA Secondary

; ----------------------------------------------------------------------------
; Общие стабы: сохранение контекста, вызов C-обработчика, восстановление
; ----------------------------------------------------------------------------

section .text

extern isr_handler
extern irq_handler

; --- ISR: исключения CPU ---
global isr_common_stub
isr_common_stub:
    pusha               ; eax, ecx, edx, ebx, esp, ebp, esi, edi
    push ds
    push es
    push fs
    push gs

    ; Сбрасываем DF (System V i386 ABI требует DF=0 при входе в C-функцию)
    ; и загружаем ядерный селектор данных 0x10 (GDT_KERNEL_DATA).
    cld
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    ; Передаём указатель на registers_t (текущий ESP).
    push esp
    call isr_handler
    add esp, 4

    pop gs
    pop fs
    pop es
    pop ds
    popa

    ; Снимаем int_no и err_code (8 байт) и возвращаемся через IRET.
    add esp, 8
    iret

; --- IRQ: аппаратные прерывания ---
global irq_common_stub
irq_common_stub:
    pusha
    push ds
    push es
    push fs
    push gs

    cld
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    push esp
    call irq_handler
    add esp, 4

    pop gs
    pop fs
    pop es
    pop ds
    popa

    add esp, 8
    iret

; ----------------------------------------------------------------------------
; task_switch — кооперативное/вытесняющее переключение стеков задач (Фаза 4)
; ----------------------------------------------------------------------------
; void task_switch(uint32_t **old_esp, uint32_t *new_esp);
;   [ESP+4]  = old_esp (куда сохранить текущий ESP, или NULL)
;   [ESP+8]  = new_esp (новый ESP, указывающий на сохранённый контекст задачи)
;
; После 4 PUSH (ebp, ebx, esi, edi) смещения от ESP:
;   [ESP+0]  = edi
;   [ESP+4]  = esi
;   [ESP+8]  = ebx
;   [ESP+12] = ebp
;   [ESP+16] = адрес возврата (RET)
;   [ESP+20] = old_esp
;   [ESP+24] = new_esp

global task_switch
task_switch:
    push ebp
    push ebx
    push esi
    push edi

    mov eax, [esp + 20]     ; EAX = old_esp
    test eax, eax
    jz .skip_save
    mov [eax], esp          ; *old_esp = текущий ESP
.skip_save:

    mov eax, [esp + 24]     ; EAX = new_esp
    mov esp, eax            ; переключаемся на стек новой задачи

    pop edi
    pop esi
    pop ebx
    pop ebp

    ret

; ----------------------------------------------------------------------------
; Пометка неисполняемого стека для GNU ld
; ----------------------------------------------------------------------------
section .note.GNU-stack noalloc noexec nowrite progbits
