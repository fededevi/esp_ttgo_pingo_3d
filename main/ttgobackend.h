#pragma once
/*
 * pingo backend with two frame buffers. The render task draws into one buffer
 * while the display task sends the other buffer to the LCD.
 */
#include "render/backend.h"
#include "render/depth.h"
#include "render/pixel.h"

typedef struct {
    Backend backend;
    Pixel *frame[2];
    PingoDepth *depth;
    int current; /* the buffer that the renderer draws into now */
} TTGOBackend;

/* Allocates the buffers. Returns 0 if successful. */
int ttgo_backend_init(TTGOBackend *b, int width, int height);
