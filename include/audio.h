/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * include/audio.h — SoundBlaster 16 + AC'97 + PC Speaker + PCM Mixer
 */

#ifndef HORIZON_AUDIO_H
#define HORIZON_AUDIO_H

#include "types.h"

typedef enum {
    AUDIO_SND_STARTUP = 0,
    AUDIO_SND_NOTIFY,
    AUDIO_SND_CLICK,
    AUDIO_SND_ERROR,
    AUDIO_SND_CHIME_NOTE
} audio_sfx_t;

typedef enum {
    AUDIO_DEV_NONE = 0,
    AUDIO_DEV_SB16,
    AUDIO_DEV_PCSPK
} audio_device_type_t;

void audio_init(void);
void audio_tick(void);

audio_device_type_t audio_get_device_type(void);
const char *audio_get_device_name(void);
bool audio_is_ac97_present(void);

void audio_set_volume(uint8_t vol_0_100);
uint8_t audio_get_volume(void);
void audio_set_muted(bool muted);
bool audio_is_muted(void);
void audio_toggle_mute(void);

/* Воспроизведение PCM-буфера (8-bit unsigned mono @ 22050 Hz) или тона */
void audio_play_pcm_u8(const uint8_t *samples, uint32_t count, uint32_t rate);
void audio_play_tone(uint32_t freq_hz, uint32_t duration_ms);
void audio_play_sfx(audio_sfx_t sfx);
void audio_play_melody_note(uint32_t freq_hz, uint32_t duration_ms);

#endif /* HORIZON_AUDIO_H */
