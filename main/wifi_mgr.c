#include "wifi_mgr.h"
#include "app_config.h"

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"

static const char *TAG = "wifi_mgr";

#define WIFI_CONNECTED_BIT  BIT0
#define RECONNECT_MIN_MS    1000
#define RECONNECT_MAX_MS    10000

static EventGroupHandle_t s_wifi_events = NULL;
static esp_timer_handle_t s_reconnect_timer = NULL;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static bool s_initialized = false;
static bool s_connected = false;
static char s_ip_str[16] = "0.0.0.0";
static uint32_t s_backoff_ms = RECONNECT_MIN_MS;

static void reconnect_timer_cb(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "Attempting Wi-Fi reconnect...");
    esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_connect returned %s", esp_err_to_name(err));
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    (void)arg;

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "Wi-Fi STA started, connecting...");
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *disc = (wifi_event_sta_disconnected_t *)event_data;
        ESP_LOGW(TAG, "Wi-Fi disconnected (reason=%d), retrying in %lu ms",
                 disc ? disc->reason : -1, (unsigned long)s_backoff_ms);

        portENTER_CRITICAL(&s_lock);
        s_connected = false;
        strlcpy(s_ip_str, "0.0.0.0", sizeof(s_ip_str));
        portEXIT_CRITICAL(&s_lock);

        if (s_wifi_events) {
            xEventGroupClearBits(s_wifi_events, WIFI_CONNECTED_BIT);
        }

        if (s_initialized && s_reconnect_timer) {
            esp_timer_stop(s_reconnect_timer);
            esp_timer_start_once(s_reconnect_timer, (uint64_t)s_backoff_ms * 1000ULL);
        }

        if (s_backoff_ms < RECONNECT_MAX_MS) {
            s_backoff_ms *= 2;
            if (s_backoff_ms > RECONNECT_MAX_MS) {
                s_backoff_ms = RECONNECT_MAX_MS;
            }
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;

        char ip_buf[16];
        snprintf(ip_buf, sizeof(ip_buf), IPSTR, IP2STR(&event->ip_info.ip));

        portENTER_CRITICAL(&s_lock);
        s_connected = true;
        strlcpy(s_ip_str, ip_buf, sizeof(s_ip_str));
        portEXIT_CRITICAL(&s_lock);

        s_backoff_ms = RECONNECT_MIN_MS;
        if (s_reconnect_timer) {
            esp_timer_stop(s_reconnect_timer);
        }

        ESP_LOGI(TAG, "Got IP: %s", ip_buf);
        if (s_wifi_events) {
            xEventGroupSetBits(s_wifi_events, WIFI_CONNECTED_BIT);
        }
    }
}

esp_err_t wifi_mgr_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    s_wifi_events = xEventGroupCreate();
    if (!s_wifi_events) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }

    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }

    /* esp_matter::start() may have already created WIFI_STA_DEF and initialized Wi-Fi */
    esp_netif_t *sta_netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!sta_netif) {
        sta_netif = esp_netif_create_default_wifi_sta();
    }

    wifi_mode_t cur_mode = WIFI_MODE_NULL;
    if (esp_wifi_get_mode(&cur_mode) == ESP_ERR_WIFI_NOT_INIT) {
        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        err = esp_wifi_init(&cfg);
        if (err != ESP_OK) {
            return err;
        }
    }

    const esp_timer_create_args_t timer_args = {
        .callback = reconnect_timer_cb,
        .name = "wifi_reconn",
    };
    err = esp_timer_create(&timer_args, &s_reconnect_timer);
    if (err != ESP_OK) {
        return err;
    }

    err = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                              &wifi_event_handler, NULL, NULL);
    if (err != ESP_OK) {
        return err;
    }

    err = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                              &wifi_event_handler, NULL, NULL);
    if (err != ESP_OK) {
        return err;
    }

    char ssid[APP_CONFIG_SSID_MAX_LEN] = {0};
    char pass[APP_CONFIG_PASS_MAX_LEN] = {0};
    app_config_get_wifi(ssid, sizeof(ssid), pass, sizeof(pass));

    if (ssid[0] == '\0') {
        ESP_LOGW(TAG, "No Wi-Fi SSID configured (set via menuconfig or NVS)");
        s_initialized = true;
        return ESP_ERR_NOT_FOUND;
    }

    /* If Matter/Wi-Fi stack already connected to the same SSID, sync IP state directly */
    wifi_config_t cur_cfg = {0};
    bool same_cfg = (esp_wifi_get_config(WIFI_IF_STA, &cur_cfg) == ESP_OK &&
                     strncmp((const char *)cur_cfg.sta.ssid, ssid, sizeof(cur_cfg.sta.ssid)) == 0 &&
                     strncmp((const char *)cur_cfg.sta.password, pass, sizeof(cur_cfg.sta.password)) == 0);

    if (!same_cfg) {
        esp_wifi_stop();

        wifi_config_t wifi_cfg = {0};
        strlcpy((char *)wifi_cfg.sta.ssid, ssid, sizeof(wifi_cfg.sta.ssid));
        strlcpy((char *)wifi_cfg.sta.password, pass, sizeof(wifi_cfg.sta.password));
        wifi_cfg.sta.threshold.authmode = (pass[0] != '\0') ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
        wifi_cfg.sta.pmf_cfg.capable = true;
        wifi_cfg.sta.pmf_cfg.required = false;

        err = esp_wifi_set_mode(WIFI_MODE_STA);
        if (err != ESP_OK) {
            return err;
        }

        err = esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg);
        if (err != ESP_OK) {
            return err;
        }
    }

    err = esp_wifi_start();
    if (err != ESP_OK && err != ESP_ERR_WIFI_STATE) {
        return err;
    }

    /* Use MIN_MODEM power save for Wi-Fi + BLE (Matter NimBLE) coexistence */
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);

    /* Cap Wi-Fi TX power to 14 dBm (56 * 0.25 dBm) to reduce peak current spikes */
    esp_err_t tx_err = esp_wifi_set_max_tx_power(56);
    if (tx_err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_set_max_tx_power(56) failed: %s", esp_err_to_name(tx_err));
    }

    if (sta_netif) {
        esp_netif_ip_info_t ip_info = {0};
        if (esp_netif_get_ip_info(sta_netif, &ip_info) == ESP_OK && ip_info.ip.addr != 0) {
            char ip_buf[16];
            snprintf(ip_buf, sizeof(ip_buf), IPSTR, IP2STR(&ip_info.ip));
            portENTER_CRITICAL(&s_lock);
            s_connected = true;
            strlcpy(s_ip_str, ip_buf, sizeof(s_ip_str));
            portEXIT_CRITICAL(&s_lock);
            xEventGroupSetBits(s_wifi_events, WIFI_CONNECTED_BIT);
            ESP_LOGI(TAG, "Wi-Fi already connected, IP: %s", ip_buf);
        } else {
            wifi_ap_record_t ap_info;
            if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
                ESP_LOGI(TAG, "Wi-Fi STA already associated with AP (waiting for DHCP)");
            } else {
                esp_err_t conn_err = esp_wifi_connect();
                if (conn_err != ESP_OK && conn_err != ESP_ERR_WIFI_CONN && conn_err != ESP_ERR_WIFI_STATE) {
                    ESP_LOGW(TAG, "esp_wifi_connect returned %s", esp_err_to_name(conn_err));
                }
            }
        }
    }

    s_initialized = true;
    ESP_LOGI(TAG, "Wi-Fi manager initialized for SSID '%s'", ssid);
    return ESP_OK;
}

esp_err_t wifi_mgr_wait_connected(uint32_t timeout_ms)
{
    if (!s_wifi_events) {
        return ESP_ERR_INVALID_STATE;
    }
    if (wifi_mgr_is_connected()) {
        return ESP_OK;
    }

    EventBits_t bits = xEventGroupWaitBits(s_wifi_events,
                                           WIFI_CONNECTED_BIT,
                                           pdFALSE,
                                           pdTRUE,
                                           pdMS_TO_TICKS(timeout_ms));
    return (bits & WIFI_CONNECTED_BIT) ? ESP_OK : ESP_ERR_TIMEOUT;
}

bool wifi_mgr_is_connected(void)
{
    bool connected;
    portENTER_CRITICAL(&s_lock);
    connected = s_connected;
    portEXIT_CRITICAL(&s_lock);
    return connected;
}

esp_err_t wifi_mgr_get_ip_str(char *buf, size_t buf_len)
{
    if (!buf || buf_len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    portENTER_CRITICAL(&s_lock);
    strlcpy(buf, s_ip_str, buf_len);
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

int wifi_mgr_get_rssi(void)
{
    if (!wifi_mgr_is_connected()) {
        return -127;
    }

    wifi_ap_record_t ap_info;
    if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
        return (int)ap_info.rssi;
    }
    return -127;
}
