#ifndef IC9100_CIV_UART_RP2040_H
#define IC9100_CIV_UART_RP2040_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t baud;
} civ_uart_rp2040_t;

void civ_uart_rp2040_init(civ_uart_rp2040_t *u, uint32_t baud);
size_t civ_uart_rp2040_write(void *ctx, const uint8_t *data, size_t len);
size_t civ_uart_rp2040_read(void *ctx, uint8_t *out, size_t max_len);

#endif /* IC9100_CIV_UART_RP2040_H */
