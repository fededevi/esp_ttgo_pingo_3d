#include "display.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

/* TTGO T-Display pins (the same as Setup25_TTGO_T_Display in TFT_eSPI). */
#define PIN_MOSI 19
#define PIN_SCLK 18
#define PIN_CS   5
#define PIN_DC   16
#define PIN_RST  23
#define PIN_BL   4

/* MOSI 19 goes through the GPIO matrix, so 40 MHz is the safe limit.
 * One full frame then takes about 13 ms on the bus. */
#define SPI_CLOCK_HZ (40 * 1000 * 1000)

#define FRAME_BYTES (DISPLAY_WIDTH * DISPLAY_HEIGHT * 2)

static esp_lcd_panel_handle_t panel;
static SemaphoreHandle_t frame_sent;

static bool IRAM_ATTR on_frame_sent(esp_lcd_panel_io_handle_t io,
                                    esp_lcd_panel_io_event_data_t *edata,
                                    void *ctx)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(frame_sent, &woken);
    return woken == pdTRUE;
}

void display_init(void)
{
    gpio_config_t bl = {.pin_bit_mask = 1ULL << PIN_BL, .mode = GPIO_MODE_OUTPUT};
    ESP_ERROR_CHECK(gpio_config(&bl));
    gpio_set_level(PIN_BL, 0);

    spi_bus_config_t bus = {
        .mosi_io_num = PIN_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = PIN_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = FRAME_BYTES,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));

    frame_sent = xSemaphoreCreateBinary();

    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = PIN_DC,
        .cs_gpio_num = PIN_CS,
        .pclk_hz = SPI_CLOCK_HZ,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 4,
        .on_color_trans_done = on_frame_sent,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io_cfg, &io));

    esp_lcd_panel_dev_config_t dev_cfg = {
        .reset_gpio_num = PIN_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &dev_cfg, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, true)); /* IPS panel */
    /* Landscape with the rows upside down (MADCTL = MV only), because pingo
     * puts row 0 at the bottom of the image. This is TFT_eSPI rotation 1
     * (MX | MV, offsets 40, 53) with the 135-pixel axis mirrored, so the
     * offset on that axis changes from 53 to 52. */
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, false, false));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel, 40, 52));

    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));
    gpio_set_level(PIN_BL, 1);
}

void display_send_frame(const uint16_t *frame)
{
    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, frame));
    xSemaphoreTake(frame_sent, portMAX_DELAY);
}
