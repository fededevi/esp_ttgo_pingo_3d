/*
 * 3D demo for the TTGO T-Display with the pingo software renderer.
 *
 * The work is in a pipeline on the two cores of the ESP32:
 *   core 1: render task, draws frame N into one frame buffer.
 *   core 0: display task, sends frame N-1 from the other buffer to the LCD.
 * Two semaphores for each buffer ("free" and "ready") pass the buffers
 * between the tasks, so no task writes a buffer that the other task uses.
 */
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "assets/pingo.h"
#include "math/mat4.h"
#include "render/entity.h"
#include "render/material.h"
#include "render/texture.h"
#include "render/object.h"
#include "render/renderer.h"

#include "display.h"
#include "ttgobackend.h"

#define GPIO_BTN_L 0  /* push to stop the rotation */
#define GPIO_BTN_R 35 /* push to change the color */

/* Colors of the logo. The pingo mesh has no texture coordinates, so the
 * renderer reads texel (0, 0) of the material: a 1 x 1 texture gives the
 * logo one solid color, which the light then shades. */
static const uint8_t colors[][3] = {
    {255, 140, 0}, {0, 200, 255}, {255, 40, 120}, {120, 255, 60}, {255, 255, 255},
};
#define COLOR_COUNT (sizeof(colors) / sizeof(colors[0]))

static const char *TAG = "esp3d";

static TTGOBackend backend;
static SemaphoreHandle_t buf_free[2];
static SemaphoreHandle_t buf_ready[2];

/* Render time and display time of the last frame, in microseconds. */
static volatile int64_t render_us;
static volatile int64_t display_us;

static void render_task(void *arg)
{
    Renderer renderer;
    Object logo;
    Entity root;
    Pixel texel;
    Texture texture;
    Material material;

    unsigned color = 0;
    texel = pixelFromRGBA(colors[0][0], colors[0][1], colors[0][2], 255);
    texture_init(&texture, (Vec2i){1, 1}, &texel);
    material_init(&material, &texture);
    object_init(&logo, &pingo_mesh, &material);
    entity_init(&root, (Renderable *)&logo, mat4Identity());
    renderer_init(&renderer, (Vec2i){DISPLAY_WIDTH, DISPLAY_HEIGHT}, &backend.backend);
    renderer_set_root_renderable(&renderer, (Renderable *)&root);

    /* The near plane must be 1 or more: with pingo 564e194, a smaller value
     * moves all depths out of [-1, 1] and the renderer draws no pixel. */
    renderer.camera_projection = mat4Perspective(1.0, 20.0, (float)DISPLAY_WIDTH / DISPLAY_HEIGHT, 0.12);
    renderer.camera_view = mat4Identity();

    float phi = 0;
    int i = 0;
    while (1) {
        xSemaphoreTake(buf_free[i], portMAX_DELAY);
        backend.current = i;

        int64_t t0 = esp_timer_get_time();

        if (gpio_get_level(GPIO_BTN_L))
            phi += 0.03f;

        /* Change the color one time each push (on the press edge). */
        static int btn_r_last = 1;
        int btn_r = gpio_get_level(GPIO_BTN_R);
        if (btn_r == 0 && btn_r_last == 1) {
            color = (color + 1) % COLOR_COUNT;
            texel = pixelFromRGBA(colors[color][0], colors[color][1], colors[color][2], 255);
        }
        btn_r_last = btn_r;
        Mat4 spin = mat4RotateY(phi);
        Mat4 tilt = mat4RotateX(0.3f);
        Mat4 move = mat4Translate((Vec3f){0, 0, -5.0f});
        Mat4 m = mat4MultiplyM(&spin, &tilt);
        root.transform = mat4MultiplyM(&m, &move);

        renderer_render(&renderer);

        render_us = esp_timer_get_time() - t0;
        xSemaphoreGive(buf_ready[i]);
        i ^= 1;
    }
}

static void display_task(void *arg)
{
    int i = 0;
    int frames = 0;
    int64_t t_report = esp_timer_get_time();
    while (1) {
        xSemaphoreTake(buf_ready[i], portMAX_DELAY);
        int64_t t0 = esp_timer_get_time();
        display_send_frame((const uint16_t *)backend.frame[i]);
        display_us = esp_timer_get_time() - t0;
        xSemaphoreGive(buf_free[i]);
        i ^= 1;

        frames++;
        int64_t now = esp_timer_get_time();
        if (now - t_report >= 1000000) {
            ESP_LOGI(TAG, "%.1f fps | render %lld us (core 1) | display %lld us (core 0)",
                     frames * 1e6 / (now - t_report), render_us, display_us);
            frames = 0;
            t_report = now;
        }
    }
}

void app_main(void)
{
    gpio_config_t btn = {
        .pin_bit_mask = (1ULL << GPIO_BTN_L) | (1ULL << GPIO_BTN_R),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE, /* GPIO 35 has no internal pull-up; the board has one */
    };
    ESP_ERROR_CHECK(gpio_config(&btn));

    display_init();

    if (ttgo_backend_init(&backend, DISPLAY_WIDTH, DISPLAY_HEIGHT) != 0) {
        ESP_LOGE(TAG, "not enough RAM for the frame buffers");
        return;
    }
    for (int i = 0; i < 2; i++) {
        buf_free[i] = xSemaphoreCreateBinary();
        buf_ready[i] = xSemaphoreCreateBinary();
        xSemaphoreGive(buf_free[i]); /* both buffers start free */
    }

    xTaskCreatePinnedToCore(display_task, "display", 4096, NULL, 5, NULL, 0);
    xTaskCreatePinnedToCore(render_task, "render", 8192, NULL, 5, NULL, 1);
}
