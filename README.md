# HorizonOS 2.0.0 — Aurora Fluent Edition

**HorizonOS 2.0.0 ("Aurora Fluent Edition")** — 32-битная bare-metal операционная система для архитектуры x86 (i686), загружаемая через GRUB2 Multiboot, с Fluent Design / Windows 10X композитором, поддержкой SSE2 + PAT Write-Combining, звуковым движком, сетевым стеком TCP/IP/HTTP и средой восстановления Horizon Recovery (WinRE).

## Основные возможности v2.0.0
- **Ядро и память**: GDT, IDT/ISR/IRQ, PIC 8259, PIT 1000 Гц, RTC, PMM (Bitmap), VMM (Paging + `IA32_PAT` Write-Combining для LFB), KHeap, вытесняющая многозадачность, BSOD с дампом регистров и QR-кодом.
- **Графика 60–120+ FPS**: Linear Framebuffer `1280x720x32` (фоллбэк `1024x768x32`), V-Sync с таймаутом, SSE2 `fast_memcpy_wc_sse2` / `fast_memset32_sse2` / `fast_alpha_blend_sse2`, Dirty Rectangles, сглаженные линии Сяолиня Ву, SDF-скругления, StackBlur (Acrylic), тени, 4-bit сглаженный шрифт `10x18` (EN + RU кириллица), 120 Гц курсор.
- **Восстановление и загрузка**: Анимированный Boot Splash + перехват `Shift` / `F8` или пункт GRUB для входа в **Horizon Recovery (WinRE)** с 6 плитками (продолжение, безопасный режим, Recovery Shell, SFC/Сброс, диагностика RAM/PCI/звука/сети, питание).
- **Звук и сеть**: SoundBlaster 16 (ISA DMA/IRQ5), Intel AC'97, PC Speaker fallback, программный ADSR-синтезатор; сетевой драйвер Realtek RTL8139 + стек Ethernet II / ARP / IPv4 / ICMP (`ping`) / UDP / DHCP / DNS / TCP / HTTP/1.1.
- **Экосистема приложений**: Horizon Browser, Horizon Store (`.hpkg`), Проводник, Терминал (28+ команд, история, `Tab`), Параметры, Диспетчер задач (графики FPS/RAM/сети), Horizon Pad, Paint (`.bmp`), Калькулятор, Сапёр, Аудиоплеер.

## Сборка ISO-образа
```bash
sudo apt install nasm gcc-multilib binutils grub-pc-bin grub-common xorriso mtools
make iso
```
Выходной загрузочный образ: `HorizonOS-2.0.0.iso`.

## Горячие клавиши
- `Win` — Меню «Пуск»
- `Alt + Tab` — Переключение окон
- `Alt + F4` — Закрыть активное окно
- `Ctrl + Shift + Esc` — Диспетчер задач
- `Win + E` / `Win + R` — Проводник / Терминал
- `Alt + Shift` / `Ctrl + Shift` — Переключение раскладки `EN / RU`
- `PrtSc` — Снимок экрана в `/home/Pictures/`
- `Shift` / `F8` при загрузке — Horizon Recovery (WinRE)

## Лицензия
MIT License — см. `LICENSE`.
