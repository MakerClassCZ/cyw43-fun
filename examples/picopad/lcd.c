#include <stdio.h>
#include <string.h>
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"
#include "lcd.h"

enum { LIGHT = 16, DC = 17, SCK = 18, MOSI = 19, RESET = 20, CS = 21 };

uint8_t lcd[LCD_H][LCD_W];
static uint16_t palette[256];
static int line = LCD_H;  // the next one to send
static int channel;       // of the DMA

static uint16_t rgb(int r, int g, int b) {
    return (r & 0xf8) << 8 | (g & 0xfc) << 3 | b >> 3;
}

static void command(uint8_t c, const uint8_t *data, int n) {
    spi_set_format(spi0, 8, 0, 0, SPI_MSB_FIRST);
    gpio_put(DC, 0);
    gpio_put(CS, 0);
    spi_write_blocking(spi0, &c, 1);
    gpio_put(DC, 1);
    if (n)
        spi_write_blocking(spi0, data, n);
    gpio_put(CS, 1);
}

static void make_palette(void) {
    static const uint8_t heat[][4] = {{0, 6, 8, 20},       {24, 20, 30, 110},   {52, 20, 130, 170},
                                      {76, 60, 200, 80},   {100, 250, 210, 40}, {116, 250, 80, 30},
                                      {127, 255, 255, 255}};
    for (int k = 0; k < 6; k++) {
        const uint8_t *a = heat[k], *b = heat[k + 1];
        int n = b[0] - a[0];
        for (int j = 0; j <= n; j++)
            palette[a[0] + j] = rgb(a[1] + (b[1] - a[1]) * j / n, a[2] + (b[2] - a[2]) * j / n,
                                    a[3] + (b[3] - a[3]) * j / n);
    }
    palette[GRID] = rgb(36, 44, 70);
    palette[WHITE] = 0xffff;
    palette[GREY] = rgb(130, 140, 165);
    palette[BLUE] = rgb(30, 130, 200);
    palette[SKY] = rgb(110, 210, 255);
    palette[YELLOW] = rgb(250, 190, 40);
    palette[RED] = rgb(255, 80, 60);
    palette[SELECTED] = rgb(24, 40, 84);
}

void lcd_init(void) {
    static const uint8_t pins[] = {LIGHT, DC, RESET, CS};

    static const struct {
        uint8_t c, n, data[14];
    } setup[] = {
        {0x36, 1, {0x60}},  // landscape
        {0x35, 1, {0}},
        {0xb2, 5, {0x0c, 0x0c, 0, 0x33, 0x33}},
        {0x3a, 1, {5}},  // 16 bits per pixel
        {0xb7, 1, {0x14}},
        {0xbb, 1, {0x37}},
        {0xc0, 1, {0x2c}},
        {0xc2, 1, {1}},
        {0xc3, 1, {0x12}},
        {0xc4, 1, {0x20}},
        {0xd0, 2, {0xa4, 0xa1}},
        {0xc6, 1, {0x0f}},
        {0xe0,
         14,
         {0xd0, 0x04, 0x0d, 0x11, 0x13, 0x2b, 0x3f, 0x54, 0x4c, 0x18, 0x0d, 0x0b, 0x1f, 0x23}},
        {0xe1,
         14,
         {0xd0, 0x04, 0x0c, 0x11, 0x13, 0x2c, 0x3f, 0x44, 0x51, 0x2f, 0x1f, 0x1f, 0x20, 0x23}},
        {0x2a, 4, {0, 0, 319 >> 8, 319 & 255}},
        {0x2b, 4, {0, 0, 0, 239}}};

    clock_configure(clk_peri, 0, CLOCKS_CLK_PERI_CTRL_AUXSRC_VALUE_CLK_SYS, clock_get_hz(clk_sys),
                    clock_get_hz(clk_sys));
    spi_init(spi0, 50000000);
    gpio_set_function(SCK, GPIO_FUNC_SPI);
    gpio_set_function(MOSI, GPIO_FUNC_SPI);
    for (int i = 0; i < 4; i++) {
        gpio_init(pins[i]);
        gpio_set_dir(pins[i], true);
    }
    gpio_put(CS, 1);
    sleep_ms(20);
    gpio_put(RESET, 1);
    sleep_ms(120);
    for (unsigned i = 0; i < count_of(setup); i++)
        command(setup[i].c, setup[i].data, setup[i].n);
    command(0x21, 0, 0);  // inverted
    command(0x11, 0, 0);  // awake
    sleep_ms(120);
    command(0x29, 0, 0);  // on
    make_palette();
    channel = dma_claim_unused_channel(true);
    dma_channel_config c = dma_channel_get_default_config(channel);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_16);
    channel_config_set_dreq(&c, spi_get_dreq(spi0, true));
    dma_channel_configure(channel, &c, &spi_get_hw(spi0)->dr, NULL, 0, false);
}

void lcd_light(bool on) {
    gpio_put(LIGHT, on);
}

void lcd_show(void) {
    command(0x2c, 0, 0);
    spi_set_format(spi0, 16, 0, 0, SPI_MSB_FIRST);
    gpio_put(CS, 0);
    line = 0;
}

static bool sending(void) {
    return dma_channel_is_busy(channel) || spi_is_busy(spi0);
}

bool lcd_busy(void) {
    return line < LCD_H || sending();
}

void lcd_step(void) {  // the DMA sends 8 lines while the program does something else
    static uint16_t out[8 * LCD_W];
    if (line == LCD_H || sending())
        return;
    const uint8_t *from = lcd[line];
    for (int i = 0; i < 8 * LCD_W; i++)
        out[i] = palette[from[i]];
    line += 8;
    dma_channel_transfer_from_buffer_now(channel, out, 8 * LCD_W);
}

void lcd_dump(void) {  // the palette, then each line as pairs of colour and count
    printf("SHOT\n");
    for (int i = 0; i < 256; i++)
        printf("%04x", palette[i]);
    for (int y = 0; y < LCD_H; y++) {
        printf("\n");
        for (int x = 0, n; x < LCD_W; x += n) {
            for (n = 1; x + n < LCD_W && n < 255 && lcd[y][x + n] == lcd[y][x]; n++) {
            }
            printf("%02x%02x", lcd[y][x], n);
        }
    }
    printf("\nEND\n");
}

void fill(int x, int y, int w, int h, int colour) {
    for (int j = y; j < y + h; j++)
        memset(&lcd[j][x], colour, w);
}

int text(int x, int y, const char *s, int colour) {
    for (; *s; s++, x += FONT_W) {
        const unsigned char *shape = font[*s >= 32 && *s < 127 ? *s - 32 : '?' - 32];
        for (int j = 0; j < FONT_H; j++)
            for (int i = 0; i < FONT_W; i++)
                if (shape[j] >> i & 1 && x + i < LCD_W)
                    lcd[y + j][x + i] = colour;
    }
    return x;
}

void text_right(int x, int y, const char *s, int colour) {
    text(x - (int)strlen(s) * FONT_W, y, s, colour);
}

void header(const char *name, const char *right, int colour) {
    text(4, 2, name, WHITE);
    text_right(LCD_W - 4, 2, right, colour);
}

void bar(int x, int y, int w, int value, int most, int colour) {
    int n = value * w / most;
    fill(x, y, w, 7, GRID);
    fill(x, y, n < 2 ? 2 : n > w ? w : n, 7, colour);
}
