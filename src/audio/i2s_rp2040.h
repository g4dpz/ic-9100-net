#ifndef IC9100_I2S_RP2040_H
#define IC9100_I2S_RP2040_H

#include "board_config.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t     sample_rate_hz;
    unsigned int pio_sm;
    int          dma_tx_ch;
    int      dma_rx_ch;
    uint32_t tx_buf[2][AUDIO_FRAME_SAMPLES];
    uint32_t rx_buf[2][AUDIO_FRAME_SAMPLES];
    volatile uint8_t  active_buf;
    volatile uint8_t  finished_buf;
    volatile bool     frame_ready;
    volatile uint32_t dma_overruns;
} i2s_rp2040_t;

bool i2s_rp2040_init(i2s_rp2040_t *i2s, uint32_t sample_rate_hz);

/* Poll from Core 1: when a 20ms DMA half-buffer completes, unpacks mono RX samples
 * into adc_out and packs mono TX samples from dac_in into the next DMA TX buffer. */
bool i2s_rp2040_poll_frame(i2s_rp2040_t *i2s,
                           int16_t adc_out[AUDIO_FRAME_SAMPLES],
                           const int16_t dac_in[AUDIO_FRAME_SAMPLES]);

#endif /* IC9100_I2S_RP2040_H */
