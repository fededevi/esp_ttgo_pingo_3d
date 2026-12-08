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
#include "assets/viking.h"
#include "viking_texture.h"
#include "math/mat4.h"
#include "render/entity.h"
#include "render/material.h"
#include "render/texture.h"
#include "render/object.h"
#include "render/renderer.h"

#include "display.h"
#include "ttgobackend.h"

#define GPIO_BTN_L 0  /* push to stop the rotation */
#define GPIO_BTN_R 35 /* push to change the scene */

/* One model with its camera. The two models have different scales: the
 * logo fits in [-1, 1], the viking room is about 30 units wide. */
typedef struct {
    const char *name;
    Object object;
    Entity entity;
    Mat4 projection;
    Vec3f position; /* where the model is, in front of the camera */
} Scene;

static const char *TAG = "esp3d";

static TTGOBackend backend;
static SemaphoreHandle_t buf_free[2];
static SemaphoreHandle_t buf_ready[2];

/* Render time and display time of the last frame, in microseconds. */
static volatile int64_t render_us;
static volatile int64_t display_us;

static void render_task(void *arg)
{
    const float aspect = (float)DISPLAY_WIDTH / DISPLAY_HEIGHT;

    /* Viking room: a 256 x 256 RGB565 texture in flash, made at build time
     * from pingo's 1024 x 1024 viking.rgba. */
    static Texture viking_tex;
    static Material viking_mat;
    texture_init(&viking_tex, (Vec2i){VIKING_TEXTURE_SIZE, VIKING_TEXTURE_SIZE}, (Pixel *)viking_texture);
    material_init(&viking_mat, &viking_tex);

    /* Logo: the pingo mesh has no texture coordinates, so the renderer reads
     * texel (0, 0) of the material. A 1 x 1 texture gives one solid color. */
    static Pixel logo_texel;
    static Texture logo_tex;
    static Material logo_mat;
    logo_texel = pixelFromRGBA(255, 140, 0, 255);
    texture_init(&logo_tex, (Vec2i){1, 1}, &logo_texel);
    material_init(&logo_mat, &logo_tex);

    /* The near plane must be 1 or more: with pingo c5d9a06 and later, a smaller value
     * moves all depths out of [-1, 1] and the renderer draws no pixel. */
    static Scene scenes[2];
    scenes[0].name = "viking";
    object_init(&scenes[0].object, &viking_mesh, &viking_mat);
    scenes[0].projection = mat4Perspective(3.0, 200.0, aspect, 0.1);
    scenes[0].position = (Vec3f){0, -6.0f, -55.0f};
    scenes[1].name = "logo";
    object_init(&scenes[1].object, &pingo_mesh, &logo_mat);
    scenes[1].projection = mat4Perspective(1.0, 20.0, aspect, 0.12);
    scenes[1].position = (Vec3f){0, 0, -5.0f};
    for (int k = 0; k < 2; k++)
        entity_init(&scenes[k].entity, (Renderable *)&scenes[k].object, mat4Identity());

    Renderer renderer;
    renderer_init(&renderer, (Vec2i){DISPLAY_WIDTH, DISPLAY_HEIGHT}, &backend.backend);
    renderer.camera_view = mat4Identity();

    int current = 0;
    int btn_r_last = 1;
    float phi = 0;
    int i = 0;
    while (1) {
        xSemaphoreTake(buf_free[i], portMAX_DELAY);
        backend.current = i;

        int64_t t0 = esp_timer_get_time();

        if (gpio_get_level(GPIO_BTN_L))
            phi += 0.02f;

        /* Change the scene one time each push (on the press edge). */
        int btn_r = gpio_get_level(GPIO_BTN_R);
        if (btn_r == 0 && btn_r_last == 1) {
            current ^= 1;
            ESP_LOGI(TAG, "scene: %s", scenes[current].name);
        }
        btn_r_last = btn_r;

        Scene *sc = &scenes[current];
        Mat4 spin = mat4RotateY(phi);
        Mat4 tilt = mat4RotateX(0.3f);
        Mat4 move = mat4Translate(sc->position);
        Mat4 m = mat4MultiplyM(&spin, &tilt);
        sc->entity.transform = mat4MultiplyM(&m, &move);
        renderer.camera_projection = sc->projection;
        renderer_set_root_renderable(&renderer, (Renderable *)&sc->entity);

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
