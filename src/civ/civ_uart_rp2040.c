#include "civ/civ_uart_rp2040.h"
#include "board_config.h"

#include "hardware/gpio.h"
#include "hardware/uart.h"

void civ_uart_rp2040_init(civ_uart_rp2040_t *u, uint32_t baud) {
    if (!u) {
        return;
    }
    u->baud = baud;
    uart_init(CIV_UART_ID, baud);
    uart_set_format(CIV_UART_ID, 8, 1, UART_PARITY_NONE);
    uart_set_hw_flow(CIV_UART_ID, false, false);
    uart_set_fifo_enabled(CIV_UART_ID, true);

    gpio_set_function(CIV_PIN_TX, GPIO_FUNC_UART);
    gpio_set_function(CIV_PIN_RX, GPIO_FUNC_UART);
    /* Pull-up keeps RX idle HIGH if REMOTE cable is unplugged */
    gpio_pull_up(CIV_PIN_RX);
}

size_t civ_uart_rp2040_write(void *ctx, const uint8_t *data, size_t len) {
    (void)ctx;
    if (!data || len == 0) {
        return 0;
    }
    uart_write_blocking(CIV_UART_ID, data, len);
    return len;
}

size_t civ_uart_rp2040_read(void *ctx, uint8_t *out, size_t max_len) {
    (void)ctx;
    size_t count = 0;
    while (count < max_len && uart_is_readable(CIV_UART_ID)) {
        out[count++] = uart_getc(CIV_UART_ID);
    }
    return count;
}
