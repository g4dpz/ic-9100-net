#include "audio/audio_codec_hal.h"
#include "board_config.h"

#ifdef IC9100_CODEC_WM8960

#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "pico/stdlib.h"

#define WM8960_I2C_ADDR 0x1Au

static bool wm8960_write_reg(uint8_t reg, uint16_t val) {
    uint8_t buf[2];
    buf[0] = (uint8_t)((reg << 1) | ((val >> 8) & 0x01u));
    buf[1] = (uint8_t)(val & 0xFFu);
    int ret = i2c_write_blocking(CODEC_I2C_ID, WM8960_I2C_ADDR, buf, 2, false);
    return ret == 2;
}

bool audio_codec_init(uint32_t sample_rate_hz) {
    (void)sample_rate_hz;
    i2c_init(CODEC_I2C_ID, 100u * 1000u);
    gpio_set_function(CODEC_PIN_SDA, GPIO_FUNC_I2C);
    gpio_set_function(CODEC_PIN_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(CODEC_PIN_SDA);
    gpio_pull_up(CODEC_PIN_SCL);

    /* Reset WM8960 */
    if (!wm8960_write_reg(0x0F, 0x000)) {
        return false;
    }
    sleep_ms(10);

    /* Power management: VREF, VMID=50k, AINL, ADCL, DACL, LOUT1 */
    wm8960_write_reg(0x19, 0x0E8); /* PWR1: VMIDSEL=01, VREF, AINL, ADCL */
    wm8960_write_reg(0x1A, 0x140); /* PWR2: DACL, LOUT1 */
    wm8960_write_reg(0x2F, 0x028); /* PWR3: LMIC, LOMIX */
    sleep_ms(50);

    /* Audio interface: 16-bit Philips I2S slave mode */
    wm8960_write_reg(0x07, 0x002);
    /* Clocking: SYSCLK = MCLK, DACDIV/ADCDIV = 1 */
    wm8960_write_reg(0x04, 0x000);
    /* Left input boost & unmute LINPUT1 (0 dB) */
    wm8960_write_reg(0x00, 0x117);
    wm8960_write_reg(0x20, 0x108);
    /* Route DACL to Left Output Mixer & set LOUT1 to 0 dB */
    wm8960_write_reg(0x22, 0x100);
    wm8960_write_reg(0x02, 0x179);
    /* Unmute ADC & DAC digital paths */
    wm8960_write_reg(0x05, 0x000);
    return true;
}

void audio_codec_set_dac_mute(bool muted) {
    wm8960_write_reg(0x05, muted ? 0x008 : 0x000);
}

#else

/* Generic hardware-strapped I2S codec (e.g. PCM1808 ADC + PCM5102A DAC) */
bool audio_codec_init(uint32_t sample_rate_hz) {
    (void)sample_rate_hz;
    return true;
}

void audio_codec_set_dac_mute(bool muted) {
    (void)muted;
}

#endif
