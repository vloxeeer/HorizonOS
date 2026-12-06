/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * drivers/sb16_audio.c — SoundBlaster 16 (ISA DMA / IRQ5) + AC'97 + PC Speaker + PCM Mixer
 */

#include "audio.h"
#include "idt.h"
#include "io.h"
#include "pci.h"
#include "timer.h"
#include "serial.h"
#include "string.h"

/* SoundBlaster 16 порты (база 0x220) */
#define SB16_RESET       0x226u
#define SB16_READ_DATA   0x22Au
#define SB16_WRITE_CMD   0x22Cu
#define SB16_WRITE_STAT  0x22Cu
#define SB16_READ_STAT   0x22Eu

/* ISA DMA контроллер 8237 (канал 1 — 8-bit PCM для SB16) */
#define DMA1_MASK        0x0Au
#define DMA1_MODE        0x0Bu
#define DMA1_CLEAR_FF    0x0Cu
#define DMA1_CH1_ADDR    0x02u
#define DMA1_CH1_COUNT   0x03u
#define DMA1_CH1_PAGE    0x83u

/* Выровненный буфер < 16 МБ, не пересекает границу 64 КБ */
#define SB16_BUF_SIZE    32768u
static uint8_t sb16_dma_buf[SB16_BUF_SIZE] __attribute__((aligned(32768)));

static audio_device_type_t active_device = AUDIO_DEV_NONE;
static bool ac97_detected = false;
static uint8_t master_volume = 75u;
static bool audio_muted = false;
static volatile bool sb16_playing = false;

/* Асинхронный таймер для PC Speaker */
static volatile uint32_t pcspk_ticks_left = 0u;

/* Таблица четверти синуса (0..90 градусов, 64 точки, амплитуда 0..127) */
static const int8_t sin_quarter[65] = {
      0,   3,   6,   9,  12,  16,  19,  22,  25,  28,  31,  34,  37,  40,  43,  46,
     49,  51,  54,  57,  60,  63,  65,  68,  71,  73,  76,  78,  81,  83,  85,  88,
     90,  92,  94,  96,  98, 100, 102, 104, 106, 107, 109, 111, 112, 114, 115, 116,
    118, 119, 120, 121, 122, 123, 124, 124, 125, 126, 126, 126, 127, 127, 127, 127, 127
};

static int32_t fast_sin_q8(uint32_t phase_0_255)
{
    uint32_t p = phase_0_255 & 0xFFu;
    if (p < 64u)  return sin_quarter[p];
    if (p < 128u) return sin_quarter[128u - p];
    if (p < 192u) return -sin_quarter[p - 128u];
    return -sin_quarter[256u - p];
}

static void sb16_dsp_write(uint8_t val)
{
    uint32_t guard = 50000u;
    while ((inb(SB16_WRITE_STAT) & 0x80u) != 0u && guard-- > 0u) {
        io_wait();
    }
    outb(SB16_WRITE_CMD, val);
}

static bool sb16_dsp_reset(void)
{
    uint32_t guard = 50000u;
    outb(SB16_RESET, 1u);
    io_wait(); io_wait(); io_wait(); io_wait();
    outb(SB16_RESET, 0u);

    while ((inb(SB16_READ_STAT) & 0x80u) == 0u && guard-- > 0u) {
        io_wait();
    }
    if (guard == 0u) return false;
    return (inb(SB16_READ_DATA) == 0xAAu);
}

static void sb16_irq_handler(registers_t *regs)
{
    (void)regs;
    (void)inb(SB16_READ_STAT); /* Подтверждение 8-bit IRQ на SB16 */
    sb16_playing = false;
}

/* PC Speaker аппаратный вывод */
static void pcspk_start_freq(uint32_t freq)
{
    uint32_t div;
    uint8_t tmp;
    if (freq < 20u) return;
    div = 1193182u / freq;
    outb(0x43u, 0xB6u);
    outb(0x42u, (uint8_t)(div & 0xFFu));
    outb(0x42u, (uint8_t)((div >> 8) & 0xFFu));
    tmp = inb(0x61u);
    if ((tmp & 0x03u) != 0x03u) {
        outb(0x61u, (uint8_t)(tmp | 0x03u));
    }
}

static void pcspk_stop(void)
{
    outb(0x61u, (uint8_t)(inb(0x61u) & 0xFCu));
}

void audio_init(void)
{
    uint32_t i;
    uint32_t pci_cnt = pci_get_device_count();

    for (i = 0u; i < pci_cnt; i++) {
        const pci_device_t *d = pci_get_device(i);
        if (d->class_code == 0x04u && (d->subclass == 0x01u || d->subclass == 0x03u)) {
            ac97_detected = true;
            klog("[AUDIO] Found PCI Audio device [%04X:%04X] (%s)\n",
                 d->vendor_id, d->device_id, pci_class_name(d->class_code, d->subclass));
        }
    }

    if (sb16_dsp_reset()) {
        uint8_t major, minor;
        sb16_dsp_write(0xE1u); /* Get DSP Version */
        major = inb(SB16_READ_DATA);
        minor = inb(SB16_READ_DATA);
        register_interrupt_handler(IRQ5, sb16_irq_handler);
        pic_clear_mask(5u);
        sb16_dsp_write(0xD1u); /* Enable Speaker */
        active_device = AUDIO_DEV_SB16;
        klog("[AUDIO] SoundBlaster 16 DSP v%u.%u initialized (DMA ch1, IRQ5)\n",
             major, minor);
    } else {
        active_device = AUDIO_DEV_PCSPK;
        klog("[AUDIO] SB16 not found; using PC Speaker PWM fallback\n");
    }
}

void audio_tick(void)
{
    if (pcspk_ticks_left > 0u) {
        pcspk_ticks_left--;
        if (pcspk_ticks_left == 0u) {
            pcspk_stop();
        }
    }
}

audio_device_type_t audio_get_device_type(void) { return active_device; }
bool audio_is_ac97_present(void) { return ac97_detected; }

const char *audio_get_device_name(void)
{
    if (active_device == AUDIO_DEV_SB16) return "SoundBlaster 16 (ISA DMA)";
    if (ac97_detected) return "PC Speaker (+ AC'97 PCI)";
    return "PC Speaker (PIT Ch2)";
}

void audio_set_volume(uint8_t vol_0_100)
{
    if (vol_0_100 > 100u) vol_0_100 = 100u;
    master_volume = vol_0_100;
}

uint8_t audio_get_volume(void) { return master_volume; }
void audio_set_muted(bool muted) { audio_muted = muted; if (muted) pcspk_stop(); }
bool audio_is_muted(void) { return audio_muted; }
void audio_toggle_mute(void) { audio_set_muted(!audio_muted); }

void audio_play_pcm_u8(const uint8_t *samples, uint32_t count, uint32_t rate)
{
    uint32_t phys;
    uint32_t len_m1;
    uint32_t i;

    if (audio_muted || master_volume == 0u || samples == NULL || count == 0u) return;
    if (active_device != AUDIO_DEV_SB16) return;

    if (count > SB16_BUF_SIZE) count = SB16_BUF_SIZE;
    phys = (uint32_t)(uintptr_t)sb16_dma_buf;
    if (phys >= 0x01000000u) return; /* ISA DMA только < 16 МБ */

    /* Программный микшер с учётом master_volume */
    for (i = 0u; i < count; i++) {
        int32_t centered = (int32_t)samples[i] - 128;
        int32_t scaled = (centered * (int32_t)master_volume) / 100;
        sb16_dma_buf[i] = (uint8_t)(scaled + 128);
    }

    len_m1 = count - 1u;

    /* Настраиваем ISA DMA канал 1 (Single-cycle, Read from RAM -> DSP) */
    outb(DMA1_MASK, 0x05u);      /* Mask channel 1 */
    outb(DMA1_CLEAR_FF, 0x00u);  /* Reset flip-flop */
    outb(DMA1_MODE, 0x49u);      /* Single mode, increment, read (0x48 | ch 1) */
    outb(DMA1_CH1_PAGE, (uint8_t)((phys >> 16) & 0xFFu));
    outb(DMA1_CH1_ADDR, (uint8_t)(phys & 0xFFu));
    outb(DMA1_CH1_ADDR, (uint8_t)((phys >> 8) & 0xFFu));
    outb(DMA1_CH1_COUNT, (uint8_t)(len_m1 & 0xFFu));
    outb(DMA1_CH1_COUNT, (uint8_t)((len_m1 >> 8) & 0xFFu));
    outb(DMA1_MASK, 0x01u);      /* Unmask channel 1 */

    sb16_playing = true;
    sb16_dsp_write(0x41u); /* Set Output Sample Rate */
    sb16_dsp_write((uint8_t)((rate >> 8) & 0xFFu));
    sb16_dsp_write((uint8_t)(rate & 0xFFu));

    sb16_dsp_write(0xC0u); /* 8-bit single-cycle output */
    sb16_dsp_write(0x00u); /* Unsigned mono */
    sb16_dsp_write((uint8_t)(len_m1 & 0xFFu));
    sb16_dsp_write((uint8_t)((len_m1 >> 8) & 0xFFu));
}

/* Процедурный синтезатор аккорда/звука с ADSR-огибающей */
static void synth_play_chord(uint32_t f1, uint32_t f2, uint32_t f3, uint32_t dur_ms)
{
    uint32_t rate = 22050u;
    uint32_t count = (rate * dur_ms) / 1000u;
    uint32_t i;
    uint32_t p1 = 0u, p2 = 0u, p3 = 0u;
    uint32_t step1 = (f1 * 256u * 256u) / rate;
    uint32_t step2 = (f2 * 256u * 256u) / rate;
    uint32_t step3 = (f3 * 256u * 256u) / rate;
    static uint8_t pcm[24000];

    if (count > sizeof(pcm)) count = sizeof(pcm);
    if (count == 0u) return;

    for (i = 0u; i < count; i++) {
        int32_t v = fast_sin_q8(p1 >> 8);
        uint32_t voices = 1u;
        int32_t env;

        p1 += step1;
        if (f2 > 0u) { v += fast_sin_q8(p2 >> 8); p2 += step2; voices++; }
        if (f3 > 0u) { v += fast_sin_q8(p3 >> 8); p3 += step3; voices++; }
        v /= (int32_t)voices;

        /* ADSR-огибающая: мягкая атака и плавное затухание */
        if (i < count / 10u) {
            env = (int32_t)((i * 255u) / (count / 10u + 1u));
        } else {
            uint32_t rem = count - i;
            env = (int32_t)((rem * 255u) / (count - count / 10u + 1u));
        }
        v = (v * env) / 255;
        pcm[i] = (uint8_t)(v + 128);
    }

    audio_play_pcm_u8(pcm, count, rate);
}

void audio_play_tone(uint32_t freq_hz, uint32_t duration_ms)
{
    if (audio_muted || master_volume == 0u || freq_hz == 0u) return;
    if (active_device == AUDIO_DEV_SB16) {
        synth_play_chord(freq_hz, 0u, 0u, duration_ms);
    } else {
        pcspk_start_freq(freq_hz);
        pcspk_ticks_left = (duration_ms > 0u) ? duration_ms : 1u;
    }
}

void audio_play_melody_note(uint32_t freq_hz, uint32_t duration_ms)
{
    audio_play_tone(freq_hz, duration_ms);
}

void audio_play_sfx(audio_sfx_t sfx)
{
    if (audio_muted || master_volume == 0u) return;

    if (active_device == AUDIO_DEV_SB16) {
        switch (sfx) {
            case AUDIO_SND_STARTUP:
                /* Тёплый мажорный аккорд C5-E5-G5-B5 */
                synth_play_chord(523u, 659u, 784u, 650u);
                break;
            case AUDIO_SND_NOTIFY:
                synth_play_chord(880u, 1318u, 0u, 220u);
                break;
            case AUDIO_SND_CLICK:
                synth_play_chord(1200u, 0u, 0u, 25u);
                break;
            case AUDIO_SND_ERROR:
                synth_play_chord(220u, 233u, 0u, 320u);
                break;
            case AUDIO_SND_CHIME_NOTE:
                synth_play_chord(659u, 988u, 0u, 260u);
                break;
        }
    } else {
        switch (sfx) {
            case AUDIO_SND_STARTUP:
                pcspk_start_freq(523u); pcspk_ticks_left = 110u;
                break;
            case AUDIO_SND_NOTIFY:
                pcspk_start_freq(880u); pcspk_ticks_left = 80u;
                break;
            case AUDIO_SND_CLICK:
                pcspk_start_freq(1100u); pcspk_ticks_left = 12u;
                break;
            case AUDIO_SND_ERROR:
                pcspk_start_freq(220u); pcspk_ticks_left = 160u;
                break;
            default:
                pcspk_start_freq(660u); pcspk_ticks_left = 90u;
                break;
        }
    }
}
