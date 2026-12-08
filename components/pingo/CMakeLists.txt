# ESP-IDF component that wraps the pingo software renderer.
# The sources come from GitHub with FetchContent at configure time.

# ESP-IDF runs this file once in script mode to collect the component
# requirements. FetchContent cannot run in script mode, and pingo has no
# ESP-IDF requirements, so register an empty component and stop here.
if(CMAKE_BUILD_EARLY_EXPANSION)
    idf_component_register()
    return()
endif()

include(FetchContent)

# Pinned to a commit so that the build is reproducible.
# To update pingo, change the hash and run "idf.py fullclean build".
FetchContent_Declare(pingo
    GIT_REPOSITORY https://github.com/fededevi/pingo.git
    # master: RGB565, selectable formats, 1/w depth, faster rendering.
    GIT_TAG        b31ae1db445e6bd5f8636e55e5a21fd38bbe4dfc
    GIT_SHALLOW    FALSE
    # Download only. pingo's own CMakeLists.txt builds shared libraries,
    # tests and desktop examples, which do not apply to the ESP32.
    SOURCE_SUBDIR  do-not-add-subdirectory
)
FetchContent_MakeAvailable(pingo)

file(GLOB pingo_math_src   ${pingo_SOURCE_DIR}/math/*.c)
file(GLOB pingo_render_src ${pingo_SOURCE_DIR}/render/*.c)
set(pingo_asset_src
    ${pingo_SOURCE_DIR}/assets/cube.c
    ${pingo_SOURCE_DIR}/assets/pingo.c
    ${pingo_SOURCE_DIR}/assets/teapot.c
    ${pingo_SOURCE_DIR}/assets/viking.c)

# The viking texture is 1024 x 1024 RGBA (4 MB), larger than the app partition.
# At build time, gen_texture.py scales it down and converts it to a const
# array of RGB565 pixels in LCD byte order, which stays in flash.
# 256 x 256 = 128 KB.
set(PINGO_VIKING_TEXTURE_SIZE 256 CACHE STRING "Size of the viking texture (1024 divided by a power of 2)")
idf_build_get_property(python PYTHON)
set(viking_tex_c ${CMAKE_CURRENT_BINARY_DIR}/viking_texture.c)
set(viking_tex_h ${CMAKE_CURRENT_BINARY_DIR}/viking_texture.h)
add_custom_command(
    OUTPUT ${viking_tex_c} ${viking_tex_h}
    COMMAND ${python} ${CMAKE_CURRENT_LIST_DIR}/gen_texture.py
            ${pingo_SOURCE_DIR}/assets/viking.rgba 1024 ${PINGO_VIKING_TEXTURE_SIZE}
            viking_texture ${viking_tex_c} ${viking_tex_h} --big-endian
    DEPENDS ${CMAKE_CURRENT_LIST_DIR}/gen_texture.py ${pingo_SOURCE_DIR}/assets/viking.rgba
    COMMENT "Converting the viking texture to ${PINGO_VIKING_TEXTURE_SIZE} x ${PINGO_VIKING_TEXTURE_SIZE} RGB565"
    VERBATIM)
list(APPEND pingo_asset_src ${viking_tex_c})

# Put the renderer code in IRAM, so that it does not run from the flash cache.
# Off: it gave no measurable gain (the render loop stays in the cache).
option(PINGO_IN_IRAM "Place the pingo render and math code in IRAM" OFF)
set(pingo_ldfragments "")
if(PINGO_IN_IRAM)
    set(pingo_ldfragments "iram.lf")
endif()

idf_component_register(
    LDFRAGMENTS ${pingo_ldfragments}
    SRCS ${pingo_math_src} ${pingo_render_src} ${pingo_asset_src}
    # Sources include each other both as "pixel.h" and as "render/pixel.h".
    INCLUDE_DIRS ${pingo_SOURCE_DIR} ${pingo_SOURCE_DIR}/render ${pingo_SOURCE_DIR}/math
                 ${CMAKE_CURRENT_BINARY_DIR})

# RGB565 in LCD byte order, so a frame goes to the LCD with DMA and no
# conversion, and a 16-bit depth buffer. Two frames and the depth buffer use
# 194 KB. The defaults (BGRA8888, 32-bit depth) need 260 KB for one frame.
# PUBLIC: struct Pixel and struct PingoDepth must have the same layout in the
# application code.
target_compile_definitions(${COMPONENT_LIB} PUBLIC
    PINGO_PIXEL_RGB565 PINGO_PIXEL_RGB565_BIG_ENDIAN ZBUFFER16)

# Optimization flags for the renderer, selected by measurement on the board
# (render time of one frame, pingo logo, 240 x 135, RGB565, measured with
# pingo c5d9a06, before the renderer itself was optimized):
#   -O2                                              26.0 ms
#   -O3                                              26.0 ms
#   -O2 -fsingle-precision-constant                  24.4 ms
#   -O3 -fsingle-precision-constant -ffast-math      22.1 ms
#   the same + -funroll-loops                        21.9 ms
#   the same, no unrolling + PINGO_UNITY             16.8 ms  <- default
#   the same + PINGO_IN_IRAM                         16.7 ms
#   -Os                                              28.7 ms
# -fsingle-precision-constant: pingo writes constants such as 1.0 and 0.5 as
# double. The ESP32 FPU is single precision only, so double math runs in
# software. -ffast-math: the pingo golden-image tests pass with it.
# Override with idf.py -DPINGO_OPT_FLAGS="..." reconfigure build.
set(PINGO_OPT_FLAGS "-O3;-fsingle-precision-constant;-ffast-math" CACHE STRING
    "Compiler flags for the pingo sources")
target_compile_options(${COMPONENT_LIB} PRIVATE ${PINGO_OPT_FLAGS} -Wno-error)

# Unity build: all pingo sources in one translation unit, so the compiler can
# inline the small functions that the rasterizer calls for each pixel
# (depth_check, texture_draw, pixelMul), which are in other files.
option(PINGO_UNITY "Compile pingo as one translation unit" ON)
if(PINGO_UNITY)
    set_target_properties(${COMPONENT_LIB} PROPERTIES UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE 0)
    # The assets are only data, and their static array names can be the same.
    set_source_files_properties(${pingo_asset_src} PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
endif()
