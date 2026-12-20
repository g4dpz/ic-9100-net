#include "audio/i2s_rp2040.h"
#include "audio/audio_codec_hal.h"
#include "board_config.h"
#include "i2s_rp2040.pio.h"

#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/pio.h"
#include "hardware/pwm.h"
#include "hardware/sync.h"

#include <string.h>

static i2s_rp2040_t *g_i2s = NULL;

static void start_mclk_pwm(uint32_t sample_rate_hz) {
    /* Generate 256 * Fs master clock on GP6 (e.g., 4.096 MHz for 16 kHz) */
    uint32_t mclk_hz = sample_rate_hz * 256u;
    uint32_t sys_hz = clock_get_hz(clk_sys);

    gpio_set_function(I2S_PIN_MCLK, GPIO_FUNC_PWM);
    uint slice = pwm_gpio_to_slice_num(I2S_PIN_MCLK);
    pwm_config cfg = pwm_get_default_config();
    pwm_config_set_wrap(&cfg, 1u); /* 50% duty cycle toggle every 2 PWM ticks */
    float div = (float)sys_hz / (float)(mclk_hz * 2u);
    if (div < 1.0f) div = 1.0f;
    pwm_config_set_clkdiv(&cfg, div);
    pwm_init(slice, &cfg, true);
    pwm_set_gpio_level(I2S_PIN_MCLK, 1u);
}

static void __isr i2s_dma_irq_handler(void) {
    if (!g_i2s) {
        return;
    }
    uint32_t mask = 1u << (uint)g_i2s->dma_rx_ch;
    if (dma_hw->ints0 & mask) {
        dma_hw->ints0 = mask;
        if (g_i2s->frame_ready) {
            g_i2s->dma_overruns++;
        }
        uint8_t finished = g_i2s->active_buf;
        uint8_t next = finished ^ 1u;
        g_i2s->active_buf = next;
        g_i2s->finished_buf = finished;

        /* Re-arm ping-pong TX & RX DMA simultaneously for zero-gap streaming */
        dma_channel_set_read_addr((uint)g_i2s->dma_tx_ch, g_i2s->tx_buf[next], false);
        dma_channel_set_write_addr((uint)g_i2s->dma_rx_ch, g_i2s->rx_buf[next], false);
        dma_start_channel_mask((1u << (uint)g_i2s->dma_tx_ch) | (1u << (uint)g_i2s->dma_rx_ch));
        __dmb();
        g_i2s->frame_ready = true;
    }
}

bool i2s_rp2040_init(i2s_rp2040_t *i2s, uint32_t sample_rate_hz) {
    if (!i2s) {
        return false;
    }
    memset(i2s, 0, sizeof(*i2s));
    i2s->sample_rate_hz = sample_rate_hz;
    g_i2s = i2s;

    start_mclk_pwm(sample_rate_hz);
    audio_codec_init(sample_rate_hz);

    PIO pio = pio0;
    uint offset = pio_add_program(pio, &i2s_duplex_16bit_program);
    i2s->pio_sm = pio_claim_unused_sm(pio, true);

    pio_gpio_init(pio, I2S_PIN_BCLK);
    pio_gpio_init(pio, I2S_PIN_LRCLK);
    pio_gpio_init(pio, I2S_PIN_DOUT);
    pio_gpio_init(pio, I2S_PIN_DIN);

    pio_sm_config c = i2s_duplex_16bit_program_get_default_config(offset);
    sm_config_set_out_pins(&c, I2S_PIN_DOUT, 1);
    sm_config_set_in_pins(&c, I2S_PIN_DIN);
    sm_config_set_sideset_pins(&c, I2S_PIN_BCLK); /* GP7=BCLK, GP8=LRCLK */
    sm_config_set_out_shift(&c, false, true, 32); /* MSB-first, autopull 32-bit stereo */
    sm_config_set_in_shift(&c, false, true, 32);  /* MSB-first, autopush 32-bit stereo */

    /* 4 PIO instructions per BCLK * 32 BCLKs/frame = 128 PIO cycles per sample */
    float clkdiv = (float)clock_get_hz(clk_sys) / (float)(sample_rate_hz * 128u);
    sm_config_set_clkdiv(&c, clkdiv);

    pio_sm_set_consecutive_pindirs(pio, i2s->pio_sm, I2S_PIN_BCLK, 3, true);  /* BCLK, LRCLK, DOUT */
    pio_sm_set_consecutive_pindirs(pio, i2s->pio_sm, I2S_PIN_DIN, 1, false);  /* DIN */

    pio_sm_init(pio, i2s->pio_sm, offset, &c);

    i2s->dma_tx_ch = dma_claim_unused_channel(true);
    i2s->dma_rx_ch = dma_claim_unused_channel(true);

    dma_channel_config tx_cfg = dma_channel_get_default_config((uint)i2s->dma_tx_ch);
    channel_config_set_transfer_data_size(&tx_cfg, DMA_SIZE_32);
    channel_config_set_read_increment(&tx_cfg, true);
    channel_config_set_write_increment(&tx_cfg, false);
    channel_config_set_dreq(&tx_cfg, pio_get_dreq(pio, i2s->pio_sm, true));
    dma_channel_configure((uint)i2s->dma_tx_ch, &tx_cfg,
                          &pio->txf[i2s->pio_sm], i2s->tx_buf[0], AUDIO_FRAME_SAMPLES, false);

    dma_channel_config rx_cfg = dma_channel_get_default_config((uint)i2s->dma_rx_ch);
    channel_config_set_transfer_data_size(&rx_cfg, DMA_SIZE_32);
    channel_config_set_read_increment(&rx_cfg, false);
    channel_config_set_write_increment(&rx_cfg, true);
    channel_config_set_dreq(&rx_cfg, pio_get_dreq(pio, i2s->pio_sm, false));
    dma_channel_configure((uint)i2s->dma_rx_ch, &rx_cfg,
                          i2s->rx_buf[0], &pio->rxf[i2s->pio_sm], AUDIO_FRAME_SAMPLES, false);

    dma_channel_set_irq0_enabled((uint)i2s->dma_rx_ch, true);
    irq_set_exclusive_handler(DMA_IRQ_0, i2s_dma_irq_handler);
    irq_set_enabled(DMA_IRQ_0, true);

    pio_sm_set_enabled(pio, i2s->pio_sm, true);
    dma_start_channel_mask((1u << (uint)i2s->dma_tx_ch) | (1u << (uint)i2s->dma_rx_ch));
    return true;
}

bool i2s_rp2040_poll_frame(i2s_rp2040_t *i2s,
                           int16_t adc_out[AUDIO_FRAME_SAMPLES],
                           const int16_t dac_in[AUDIO_FRAME_SAMPLES]) {
    if (!i2s) {
        return false;
    }

    /* Mask DMA_IRQ_0 across snapshot, flag clear, and 320-sample copy (~15 us)
     * so ISR re-arming cannot switch DMA onto ready_buf mid-copy or erase a completion. */
    irq_set_enabled(DMA_IRQ_0, false);
    if (!i2s->frame_ready) {
        irq_set_enabled(DMA_IRQ_0, true);
        return false;
    }
    uint8_t ready_buf = i2s->finished_buf;
    i2s->frame_ready = false;

    const uint32_t *rx_words = i2s->rx_buf[ready_buf];
    uint32_t *tx_words = i2s->tx_buf[ready_buf];

    for (size_t i = 0; i < AUDIO_FRAME_SAMPLES; ++i) {
        /* Left channel sits in upper 16 bits */
        adc_out[i] = (int16_t)(rx_words[i] >> 16);
        uint16_t s = (uint16_t)dac_in[i];
        /* Duplicate mono TX audio to both Left and Right DAC channels */
        tx_words[i] = ((uint32_t)s << 16) | (uint32_t)s;
    }
    irq_set_enabled(DMA_IRQ_0, true);
    return true;
}
