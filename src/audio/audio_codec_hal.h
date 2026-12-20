#ifndef IC9100_AUDIO_CODEC_HAL_H
#define IC9100_AUDIO_CODEC_HAL_H

#include <stdbool.h>
#include <stdint.h>

/* Initialize external I2S audio codec (WM8960 via I2C1, or no-op for PCM1808+PCM5102A) */
bool audio_codec_init(uint32_t sample_rate_hz);

/* Set optional hardware analog mute (for DAC click suppression) */
void audio_codec_set_dac_mute(bool muted);

#endif /* IC9100_AUDIO_CODEC_HAL_H */
