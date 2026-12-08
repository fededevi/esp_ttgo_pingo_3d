#pragma once
/*
 * ST7789 LCD of the TTGO T-Display (135 x 240), used in landscape (240 x 135).
 * The renderer writes RGB565 in the byte order of the LCD, so the display
 * task sends the frame buffer directly with SPI DMA.
 */
#include <stdint.h>

#define DISPLAY_WIDTH  240
#define DISPLAY_HEIGHT 135

void display_init(void);

/* Sends one RGB565 frame (DISPLAY_WIDTH * DISPLAY_HEIGHT pixels, high byte
 * first, row 0 at the bottom as pingo writes it) with one DMA transfer.
 * The frame must be in DMA-capable memory. Returns when all of the frame is
 * on the LCD, so the caller can give the buffer back to the renderer. */
void display_send_frame(const uint16_t *frame);
