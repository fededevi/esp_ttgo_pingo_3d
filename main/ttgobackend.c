#include "ttgobackend.h"

#include "esp_heap_caps.h"

static void be_init(Renderer *r, Backend *b, Vec4i rect) {}
static void be_before(Renderer *r, Backend *b) {}
static void be_after(Renderer *r, Backend *b) {}

static Pixel *be_frame(Renderer *r, Backend *b)
{
    TTGOBackend *t = (TTGOBackend *)b;
    return t->frame[t->current];
}

static PingoDepth *be_depth(Renderer *r, Backend *b)
{
    return ((TTGOBackend *)b)->depth;
}

int ttgo_backend_init(TTGOBackend *b, int width, int height)
{
    size_t n = (size_t)width * height;
    b->backend.init = be_init;
    b->backend.beforeRender = be_before;
    b->backend.afterRender = be_after;
    b->backend.getFrameBuffer = be_frame;
    b->backend.getZetaBuffer = be_depth;
    b->current = 0;
    /* 64 KB each. DMA-capable: the display sends the frames directly. */
    b->frame[0] = heap_caps_malloc(n * sizeof(Pixel), MALLOC_CAP_DMA);
    b->frame[1] = heap_caps_malloc(n * sizeof(Pixel), MALLOC_CAP_DMA);
    b->depth = heap_caps_malloc(n * sizeof(PingoDepth), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return (b->frame[0] && b->frame[1] && b->depth) ? 0 : -1;
}
