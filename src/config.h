#ifndef CONFIG_H_INCLUDED
#define CONFIG_H_INCLUDED

#include "pico/unique_id.h"
#include "protocol.h"

#define FLASH_SIZE 0x1000
#define SECURE_FLASH_SIZE 0x100

#define FLASH_TARGET_OFFSET (PICO_FLASH_SIZE_BYTES - FLASH_SIZE)
#define SECURE_FLASH_TARGET_OFFSET (PICO_FLASH_SIZE_BYTES - FLASH_SIZE - SECURE_FLASH_SIZE)

// polyverse's device token (src/polyverse.c), a sector of its own. Flash is erased a
// 4 KB sector at a time, and erasing the secrets clears the whole sector below the
// config's, so it goes in the sector below that.
#define PV_FLASH_SIZE 0x1000
#define PV_FLASH_TARGET_OFFSET (PICO_FLASH_SIZE_BYTES - 3 * 0x1000)

_Static_assert(PKT_CONFIG_MAX == FLASH_SIZE, "the largest config packet is the flash config region");

static const char ALPHABET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
static const char LETTERS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";

typedef struct {
    uint16_t id;
    uint8_t did[PICO_UNIQUE_BOARD_ID_SIZE_BYTES];
    char name[32];
    uint16_t network;
    uint8_t opts;               // DEV_OPT_ bits (FIELD_DEVICE_OPTIONS); 0 without the field
} device_config;

typedef struct {
    uint16_t id;
    uint8_t opts;
    char name[32];
    char ssid[32];
    char pass[32];
    uint8_t ap_address[4];      // 0.0.0.0: not set (FIELD_NETWORK_AP_ADDRESS and the others)
    uint8_t static_address[4];
    uint8_t gateway[4];
} network_config;

typedef struct {
    device_config device;
    network_config network;
} network_setup;

void retrieve_networking_config(network_setup *out);
void apply_config(const uint8_t* data, size_t length);
void update_config(const uint8_t* new_val, size_t new_len);
void update_secrets(const uint8_t* new_val, size_t new_len);
// The stored config's options for this device (DEV_OPT_ bits); 0 if it has none.
uint8_t stored_device_options(void);
// Read the stored config packet into data_buffer (FLASH_SIZE bytes) and return
// its payload length, 0 if none is stored. It is not applied.
uint16_t retrieve_store(uint8_t* data_buffer);
// Set up core 1 (and the USB keyboards) from the stored config, if there is one.
// Called once at boot, after core 1 is launched, so the graph runs without a browser.
void apply_stored_config(void);
// polyverse's flash sector: read len bytes, or write a record (at most PV_FLASH_SIZE).
void read_polyverse(uint8_t *buffer, size_t len);
bool write_polyverse(const uint8_t *data, size_t length);

#endif