#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Default Matter endpoint ID for Tapo P110M smart plug. */
#define MATTER_PLUG_DEFAULT_ENDPOINT_ID 1

/** Matter OnOff cluster & command IDs. */
#define MATTER_CLUSTER_ON_OFF_ID        0x0006
#define MATTER_CMD_ON_OFF_OFF           0x00
#define MATTER_CMD_ON_OFF_ON            0x01
#define MATTER_CMD_ON_OFF_TOGGLE        0x02

/**
 * @brief Target plug slot identifier.
 */
typedef enum {
    MATTER_PLUG_SLOT_PRIMARY = 0,   /**< Primary plug (AC-linked bidirectional OFF<->ON). */
    MATTER_PLUG_SLOT_SECONDARY = 1, /**< Secondary plug (EC11 PSH long-press 1-way OFF->ON). */
    MATTER_PLUG_SLOT_COUNT
} matter_plug_slot_t;

/**
 * @brief Matter OnOff cluster command to send to a plug.
 */
typedef enum {
    MATTER_PLUG_CMD_OFF = 0,
    MATTER_PLUG_CMD_ON,
    MATTER_PLUG_CMD_TOGGLE,
} matter_plug_cmd_t;

/**
 * @brief Persisted target Matter plug configuration.
 */
typedef struct {
    uint64_t node_id;     /**< Matter Node ID of the target plug (0 if unset). */
    uint16_t endpoint_id; /**< Matter Endpoint ID of the OnOff cluster (default: 1). */
    bool valid;           /**< True if a valid non-zero target Node ID is configured. */
} matter_target_plug_t;

/**
 * @brief Initialize the Matter Controller stack, console, and commissioner.
 *        Must be called after nvs_flash_init() and BEFORE wifi_mgr_init().
 */
esp_err_t matter_controller_init(void);

/**
 * @brief Start background ECHONET Lite AC monitoring -> Primary Smart Plug OFF<->ON.
 *        Reads AC IPv4 from NVS namespace "app_cfg" key "ac_ip". Safe to call multiple times.
 */
esp_err_t matter_controller_start_ac_monitor(void);

esp_err_t matter_controller_set_target(uint64_t node_id, uint16_t endpoint_id);
esp_err_t matter_controller_get_target(matter_target_plug_t *out);
esp_err_t matter_controller_clear_target(void);
esp_err_t matter_controller_set_plug_power(bool on);

esp_err_t matter_controller_set_plug_target(matter_plug_slot_t slot, uint64_t node_id, uint16_t endpoint_id);
esp_err_t matter_controller_get_plug_target(matter_plug_slot_t slot, matter_target_plug_t *out);
esp_err_t matter_controller_clear_plug_target(matter_plug_slot_t slot);
esp_err_t matter_controller_send_plug_cmd(matter_plug_slot_t slot, matter_plug_cmd_t cmd);

#ifdef __cplusplus
}
#endif
