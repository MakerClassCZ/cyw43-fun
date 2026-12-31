// Shared by the host sources, not for programs.
#pragma once
#include <stdint.h>
#include "pico/platform.h"
#include "cyw/program.h"

enum { CYW_BT_FREE, CYW_BT_PROGRAM, CYW_BT_STARTING, CYW_BT_FIRMWARE };

enum { CYW_WIFI_CPU, CYW_BT_CPU };

extern uint32_t cyw_box_at[2], cyw_log_at[2];
extern bool cyw_stopped[2];  // cyw_running[] is not cleared then, its text can still be printed
void cyw_bus_read(uint32_t address, void *to, size_t bytes);  // address: a multiple of 4
void cyw_bus_write(uint32_t address, const void *from, size_t bytes);
// Starts a read and returns; `to` and bytes: multiples of 4. Every other bus function waits for
// its end first. With cyw_wifi it reads at once.
enum { CYW_BUS_RUN = 1600 };  // bytes at most
void cyw_bus_read_start(uint32_t address, void *to, size_t bytes);
bool cyw_bus_busy(void);
void cyw_box_init(int cpu, uint32_t mhz, const cyw_program_t *program);
int cyw_wait_state(int cpu, uint32_t want);
void cyw_cancel_pop(void);  // only the Wi-Fi CPU can own queues
void cyw_bt_air_reset(void);
void cyw_ring(void);  // wakes a program or the loader that sleeps next to the firmware
// Failed accesses. The chip keeps a flag; library functions look at it when they begin and end.
bool cyw_bus_failed(void);  // since the last call of it
bool cyw_chip_reset(void);  // it started again by itself and the bus must be set up

int cyw_bt_run(const cyw_program_t *program);

extern uint8_t cyw_bt_owner;  // who has the Bluetooth CPU since cyw_up()

// By CPU, 0 = Wi-Fi, 1 = Bluetooth
extern const cyw_program_t *cyw_running[2];  // NULL: nothing started since cyw_up()
void cyw_log_reset(int cpu);
