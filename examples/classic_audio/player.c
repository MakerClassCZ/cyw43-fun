// DMA copies the buffer into the PWM level in an endless circle, two values for every sample. The
// clocks of two boards differ by some millionths. When the buffer slowly fills or empties because
// of that, one value is left out or added.
#include "player.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/pwm.h"

enum { FINE = 2, SIZE = 8192, AHEAD = 4800, SPARE = 400, MIDDLE = 512 };
static uint16_t __attribute__((aligned(SIZE * 2))) buffer[SIZE];
static uint32_t speaker, values_a_second, filled = AHEAD;
static float average = AHEAD;  // of the values waiting
static int before = MIDDLE, dma;
uint32_t player_skips;

static uint32_t played(void) {  // has to be called at least every 0.1 s
    static uint32_t total, was;
    uint32_t now = (dma_hw->ch[dma].read_addr - (uintptr_t)buffer) / 2;
    total += (now - was) % SIZE;
    was = now;
    return total;
}

void player_start(uint32_t pin, uint32_t rate) {
    speaker = pin;
    values_a_second = rate * FINE;
    uint slice = pwm_gpio_to_slice_num(pin);
    pwm_config p = pwm_get_default_config();
    pwm_config_set_wrap(&p, 2 * MIDDLE - 1);
    pwm_init(slice, &p, true);

    // The DMA timer runs at clock * x / y; the smallest x with a small error
    uint32_t clock = clock_get_hz(clk_sys), x = 1;
    while (x < 20 && clock % values_a_second * x % values_a_second > values_a_second / 50)
        x++;
    int timer = dma_claim_unused_timer(true);
    dma_timer_set_fraction(timer, x, (uint64_t)clock * x / values_a_second);

    dma = dma_claim_unused_channel(true);
    dma_channel_config c = dma_channel_get_default_config(dma);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_16);
    channel_config_set_ring(&c, false, 14);  // 2^14 bytes, the whole buffer
    channel_config_set_dreq(&c, dma_get_timer_dreq(timer));
    player_clear();
    dma_channel_configure(dma, &c, (uint16_t *)&pwm_hw->slice[slice].cc + pwm_gpio_to_channel(pin),
                          buffer, 0xffffffff, true);
    player_switch(true);
}

void player_switch(bool on) {
    gpio_put(speaker, 0);
    gpio_set_dir(speaker, GPIO_OUT);
    gpio_set_function(speaker, on ? GPIO_FUNC_PWM : GPIO_FUNC_SIO);
}

void player_clear(void) {
    for (int i = 0; i < SIZE; i++)
        buffer[i] = MIDDLE;
    before = MIDDLE;
    average = AHEAD;
    filled = played() + AHEAD;
}

int32_t player_waiting_ms(void) {
    return (int32_t)(filled - played()) * 1000 / (int32_t)values_a_second;
}

void player_add(const uint8_t *samples, uint32_t count) {
    if (!dma_channel_is_busy(dma))  // on the RP2040 it ends after 2^32 values, 24 hours
        dma_channel_set_trans_count(dma, 0xffffffff, true);
    int32_t waiting = filled - played();
    if (waiting < SPARE) {
        filled = played() + AHEAD;
        average = AHEAD;
        player_skips++;
    } else if (waiting > SIZE - SPARE) {
        player_skips++;
        return;
    }
    average += (waiting - average) / 256;
    if (average > AHEAD + 150) {
        filled--;
        average--;
    } else if (average < AHEAD - 150) {
        buffer[filled++ % SIZE] = before;
        average++;
    }
    for (uint32_t i = 0; i < count; i++) {
        int now = samples[i] * 4;
        for (int k = 1; k <= FINE; k++)
            buffer[filled++ % SIZE] = before + (now - before) * k / FINE;
        before = now;
    }
}
