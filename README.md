A simple 3D renderer tested and developed for the TTGO T-Display ESP32 board.

The 3D renderer is pingo (pure C): https://github.com/fededevi/pingo

## How it works

- The `components/pingo` component downloads pingo with CMake `FetchContent`, at a pinned commit.
- pingo renders in RGB565, in the byte order of the LCD, with a 16-bit depth buffer.
- The work uses the two cores of the ESP32:
  - Core 1 renders a frame into one of two frame buffers.
  - At the same time, core 0 sends the other frame buffer to the ST7789 LCD with SPI DMA.
- The LCD driver is the ESP-IDF `esp_lcd` ST7789 driver.

There are two scenes:

- The viking room from the pingo examples (3828 triangles). At build time, `components/pingo/gen_texture.py` converts its 1024 x 1024 RGBA texture to a 256 x 256 RGB565 array in flash.
- The pingo logo in orange.

Left button (GPIO 0): push to stop the rotation. Right button (GPIO 35): push to change the scene.

## Build and flash

You need ESP-IDF v5.3. With Docker, you do not need a local installation:

```
docker run --rm -u $(id -u):$(id -g) -e HOME=/tmp -v $PWD:/project -w /project espressif/idf:v5.3.2 idf.py build
cd build && python -m esptool --chip esp32 -p /dev/ttyUSB0 -b 921600 write_flash @flash_args
```

The serial log (115200 baud) shows the frame rate and the render and display times.

## Performance

| Scene | fps | Render | Display |
|---|---|---|---|
| Viking room | 34 | 30 ms | 14 ms |
| pingo logo | 60 | 17 ms | 14 ms |

The viking room was 19 fps (52 ms) before the pingo renderer optimization in pingo commit `b31ae1d`.
The logo was measured before that optimization.
`components/pingo/CMakeLists.txt` gives the measured effect of each compiler option.
To update pingo, change `GIT_TAG` in that file, then run `idf.py fullclean build`.
