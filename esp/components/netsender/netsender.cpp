/*
  Name:
    netsender.cpp - An ESP-IDF component to implement the netsender protocol.

  Description:
    See https://www.cloudblue.org

  Authors:
    David Sutton <davidsutton@ausocean.org>

  License:
    Copyright (C) 2026 The Australian Ocean Lab (AusOcean).

    This file is part of NetSender. NetSender is free software: you can
    redistribute it and/or modify it under the terms of the GNU
    General Public License as published by the Free Software
    Foundation, either version 3 of the License, or (at your option)
    any later version.

    NetSender is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with NetSender in gpl.txt.  If not, see
    <http://www.gnu.org/licenses/>.
*/

#include "freertos/FreeRTOS.h" // IWYU pragma: keep

#include <cerrno>
#include <chrono>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctype.h>
#include <mutex>
#include <optional>
#include <ratio>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <utility>
#include <vector>

#include "esp_err.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_log_color.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "esp_tls_errors.h"
#include "freertos/idf_additions.h"
#include "freertos/projdefs.h"
#include "freertos/task.h"

#include "netsender.hpp"
#include "nvs.h"
#include "nvs_flash.h"
#include "portmacro.h"
#include "sdkconfig.h"

static constexpr const auto MAX_URL_LEN = 256;
static constexpr const auto STORAGE_NAMESPACE = "netsender";
static constexpr const auto CONFIG_NVS_KEY = "config";

// Used when no monitoring period is configured, so an unconfigured device
// does not poll continuously.
static constexpr const auto RETRY_PERIOD = 5;

static constexpr const char *TAG = "netsender";

// HTTP and protocol work is kept off the audio core.
static constexpr const auto NETSENDER_TASK_CORE = 0;
static constexpr const auto NETSENDER_TASK_PRIORITY = 1;

// Static definition of the netsender task stack.
static StackType_t ns_stack[CONFIG_NETSENDER_TASK_STACK_DEPTH];
static StaticTask_t xTaskBuffer;

// Forward Declarations.

// pad_copy copies a string, padding with null characters
void pad_copy(char *dst, const char *src, size_t size);

// check_pins returns the number of valid comma-separated pin names, or
// -1 if any pin is invalid or the number of pins exceeds MAX_PINS.
int check_pins(const char *names);

// is_valid_pin_name returns true if the given name is the letter A,B, D,
// T, or X followed by one or two digits, or false otherwise. If len is
// zero, the name must be null-terminated.
bool is_valid_pin_name(const char *name, size_t len);

// parse_int parses a complete, null-terminated base-10 integer without
// throwing. It returns false on empty, malformed, or out-of-range input.
static bool parse_int(const char *value, int32_t &out)
{
    if (value == nullptr || *value == '\0') {
        return false;
    }

    char *end = nullptr;
    errno = 0;
    auto parsed = strtol(value, &end, 10);
    if (errno != 0 || end == value || *end != '\0' || parsed < INT32_MIN || parsed > INT32_MAX) {
        return false;
    }

    out = static_cast<int32_t>(parsed);
    return true;
}

Netsender::Netsender()
{
    esp_err_t err;

    // Get Ethernet MAC.
    static constexpr auto MAC_LENGTH = 17;
    uint8_t mac[6];
    esp_mac_type_t mac_type = ESP_MAC_ETH;
    ESP_ERROR_CHECK(esp_read_mac(mac, mac_type));
    snprintf(this->mac, MAC_LENGTH + 1, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4],
             mac[5]);

    // Initialise Non-Volatile Storage.
    err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    err = read_nvs_config();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "unable to read configuration from EEPROM: %s", esp_err_to_name(err));
        this->configured = false;
    } else {
        this->configured = true;
    }

    // Avoid polling continuously if no monitoring period is stored.
    if (this->config.monPeriod <= 0) {
        this->config.monPeriod = RETRY_PERIOD;
    }

    // Initialise HTTP handler.
    ESP_ERROR_CHECK(init_http_handle());
}

esp_err_t Netsender::read_nvs_config()
{
    // Create a new handle to access non-volatile storage (NVS).
    nvs_handle_t nvs_handle;

    // Open the nvs and attach to the handle.
    auto err = nvs_open(STORAGE_NAMESPACE, NVS_READWRITE, &nvs_handle);
    if (err != ESP_OK) {
        return err;
    }

    // Read the config from the handle.
    auto config_size = sizeof(netsender_configuration_t);
    err = nvs_get_blob(nvs_handle, CONFIG_NVS_KEY, &this->config, &config_size);
    if (err != ESP_OK) {
        return err;
    }

    // Close the nvs.
    nvs_close(nvs_handle);

    return ESP_OK;
}

esp_err_t Netsender::write_nvs_config()
{
    // Create a new handle to access non-volatile storage (NVS).
    nvs_handle_t nvs_handle;

    // Open the nvs and attach to the handle.
    auto err = nvs_open(STORAGE_NAMESPACE, NVS_READWRITE, &nvs_handle);
    if (err != ESP_OK) {
        return err;
    }

    // Write the config to the handle.
    static constexpr const auto config_size = sizeof(netsender_configuration_t);
    err = nvs_set_blob(nvs_handle, CONFIG_NVS_KEY, &this->config, config_size);
    if (err != ESP_OK) {
        return err;
    }

    // Commit the change.
    err = nvs_commit(nvs_handle);
    if (err != ESP_OK) {
        return err;
    }

    // Close the nvs.
    nvs_close(nvs_handle);

    return ESP_OK;
}

constexpr void Netsender::print_config() const
{
    static constexpr const auto CONFIG_SIZE = sizeof(netsender_configuration_t);
    ESP_LOGI(TAG, "--- CONFIG ---");
    ESP_LOGI(TAG, "Netsender v%s", NETSENDER_VERSION);
    ESP_LOGI(TAG, "MAC Address: %s", this->mac);
    ESP_LOGI(TAG, "Configuration size: %d", CONFIG_SIZE);
    if (this->configured) {
        ESP_LOGI(TAG, "boot: %d", this->config.boot);
        ESP_LOGI(TAG, "wifi: %s", this->config.wifi);
        ESP_LOGI(TAG, "dkey: %s", this->config.dkey);
        ESP_LOGI(TAG, "monPeriod: %d", this->config.monPeriod);
        ESP_LOGI(TAG, "actPeriod: %d", this->config.actPeriod);
        ESP_LOGI(TAG, "inputs: %s", this->config.inputs);
        ESP_LOGI(TAG, "outputs: %s", this->config.outputs);
    } else {
        ESP_LOGI(TAG, "unconfigured device...");
    }
}

const char *Netsender::get_wifi_credentials() { return this->config.wifi; }

esp_err_t Netsender::register_input(char pin_name[NETSENDER_PIN_SIZE], pin_read_fn read_func)
{
    if (input_cnt >= CONFIG_NETSENDER_MAX_PINS) {
        ESP_LOGE(TAG, "cannot register more than %d inputs", CONFIG_NETSENDER_MAX_PINS);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "registering new input: %s", pin_name);

    auto pin = netsender_pin_t{};
    memcpy(pin.name, pin_name, NETSENDER_PIN_SIZE);
    pin.read = read_func;

    inputs[input_cnt] = pin;
    input_cnt++;

    return ESP_OK;
}

esp_err_t Netsender::register_binary_input(char pin_name[NETSENDER_PIN_SIZE], pin_read_binary_fn read_binary_func)
{
    if (input_cnt >= CONFIG_NETSENDER_MAX_PINS) {
        ESP_LOGE(TAG, "cannot register more than %d inputs", CONFIG_NETSENDER_MAX_PINS);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "registering new input: %s", pin_name);

    auto pin = netsender_pin_t{};
    memcpy(pin.name, pin_name, NETSENDER_PIN_SIZE);
    pin.read_binary = read_binary_func;

    inputs[input_cnt] = pin;
    input_cnt++;

    return ESP_OK;
}

esp_err_t Netsender::register_variable_parser(variable_parser_fn parser_func)
{
    ESP_LOGD(TAG, "registering new variable callback");

    this->parse_variable_callback = parser_func;

    return ESP_OK;
}

esp_err_t Netsender::register_config_callback(config_callback_fn config_callback_func)
{
    ESP_LOGD(TAG, "registering new config callback");

    this->config_callback = config_callback_func;

    return ESP_OK;
}

void Netsender::set_varsum(const int32_t varsum) { this->varsum = varsum; }

void Netsender::run()
{
    print_config();

    TickType_t last_poll = 0;
    TickType_t last_sleep = 0;
    short seconds_since_poll = 0;
    short seconds_awake = 0;
    while (true) {
        // Sleep client if active time has surpassed actPeriod.
        seconds_awake = (xTaskGetTickCount() - last_sleep) * portTICK_PERIOD_MS / 1000;
        if (seconds_awake >= this->config.actPeriod) {
            // TODO: put into deep sleep until next poll is required.
            seconds_awake = 0;
            last_sleep = xTaskGetTickCount();
        }

        seconds_since_poll = (xTaskGetTickCount() - last_poll) * portTICK_PERIOD_MS / 1000;
        if (seconds_since_poll >= this->config.monPeriod) {
            req_poll();
            last_poll = xTaskGetTickCount();
            seconds_since_poll = 0;
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void Netsender::task_wrapper(void *params)
{
    Netsender *instance = static_cast<Netsender *>(params);
    instance->run();
}

void Netsender::start()
{
    // Structure that will hold the TCB of the task being created
    xTaskCreateStaticPinnedToCore(this->task_wrapper, "NetSender", CONFIG_NETSENDER_TASK_STACK_DEPTH, this,
                                  NETSENDER_TASK_PRIORITY, ns_stack, &xTaskBuffer, NETSENDER_TASK_CORE);
}

void Netsender::register_network_hook(AcquireNetFn fn) { acquire_net = std::move(fn); }

Netsender::~Netsender() {}

esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    static char *output_buffer; // Buffer to store response of http request from
                                // event handler
    static int output_len;      // Stores number of bytes read
    switch (evt->event_id) {
    case HTTP_EVENT_ERROR:
        ESP_LOGD(TAG, "HTTP_EVENT_ERROR");
        break;
    case HTTP_EVENT_ON_CONNECTED:
        ESP_LOGD(TAG, "HTTP_EVENT_ON_CONNECTED");
        break;
    case HTTP_EVENT_HEADER_SENT:
        ESP_LOGD(TAG, "HTTP_EVENT_HEADER_SENT");
        break;
    case HTTP_EVENT_ON_HEADER:
        ESP_LOGD(TAG, "HTTP_EVENT_ON_HEADER, key=%s, value=%s", evt->header_key, evt->header_value);
        break;
    case HTTP_EVENT_ON_DATA:
        ESP_LOGD(TAG, "HTTP_EVENT_ON_DATA, len=%d", evt->data_len);
        {
            // Clean the buffer in case of a new request.
            if (output_len == 0 && evt->user_data) {
                memset(evt->user_data, 0, CONFIG_NETSENDER_MAX_HTTP_OUTPUT_BUFFER);
            }

            // NOTE: We will assume that the response is not chunked, as responses
            // from the server should be minimal.

            // If user_data buffer is configured, copy the response into the buffer
            int copy_len = 0;
            if (evt->user_data) {
                // The last byte in evt->user_data is kept for the NULL character in
                // case of out-of-bound access.
                copy_len = MIN(evt->data_len, (CONFIG_NETSENDER_MAX_HTTP_OUTPUT_BUFFER - output_len));
                if (copy_len) {
                    memcpy((char *)evt->user_data + output_len, evt->data, copy_len);
                }
            } else {
                ESP_LOGE(TAG, "client requests must attach user_data array to handle "
                              "response body");
            }
            output_len += copy_len;
        }
        break;
    case HTTP_EVENT_ON_FINISH:
        ESP_LOGD(TAG, "HTTP_EVENT_ON_FINISH");
        if (output_buffer != NULL) {
            free(output_buffer);
            output_buffer = NULL;
        }
        output_len = 0;
        break;
    case HTTP_EVENT_DISCONNECTED:
        ESP_LOGD(TAG, "HTTP_EVENT_DISCONNECTED");
        {
            int mbedtls_err = 0;
            esp_err_t err = esp_tls_get_and_clear_last_error((esp_tls_error_handle_t)evt->data, &mbedtls_err, NULL);
            if (err != 0) {
                ESP_LOGI(TAG, "Last esp error code: 0x%x", err);
                ESP_LOGI(TAG, "Last mbedtls failure: 0x%x", mbedtls_err);
            }
            if (output_buffer != NULL) {
                free(output_buffer);
                output_buffer = NULL;
            }
            output_len = 0;
        }
        break;
    case HTTP_EVENT_REDIRECT:
        ESP_LOGD(TAG, "HTTP_EVENT_REDIRECT");
        esp_http_client_set_header(evt->client, "From", "user@example.com");
        esp_http_client_set_header(evt->client, "Accept", "text/html");
        esp_http_client_set_redirection(evt->client);
        break;
    default:
        break;
    }
    return ESP_OK;
}

esp_err_t Netsender::req_config()
{
    char url[MAX_URL_LEN + 1];

    // Create request url.
    snprintf(url, MAX_URL_LEN,
             "%s%s"   // Host and Endpoint
             "?vn=%s" // Version
             "&ma=%s" // MAC
             "&dk=0"  // Device Key
             // TODO: Add Local IP
             // "&la=%d.%d.%d.%d" // IP Address
             "&ut=%lld" // Uptime
             "&md=%s"   // Mode
             "&er=",    // Error
             CONFIG_NETSENDER_REMOTE_HOST, netsender_endpoint::CONFIG, NETSENDER_VERSION, this->mac, uptime(),
             netsender_mode::ONLINE);

    // Get lock for http_client.
    using namespace std::chrono_literals;
    std::unique_lock<std::timed_mutex> lock(this->http_handle_mu, 500ms);

    if (!lock.owns_lock()) {
        // The http handle is busy.
        ESP_LOGE(TAG, "Unable to acquire lock for config request");
        return ESP_FAIL;
    }

    auto err = esp_http_client_set_url(this->http_handle, url);
    if (err != ESP_OK) {
        lock.unlock();
        return err;
    }
    err = esp_http_client_set_method(this->http_handle, HTTP_METHOD_GET);
    if (err != ESP_OK) {
        lock.unlock();
        return err;
    }

    std::optional<std::unique_lock<std::mutex>> net_lock;
    if (acquire_net) {
        net_lock = this->acquire_net();
        if (!net_lock.has_value()) {
            return ESP_ERR_INVALID_STATE;
        }
    }

    // Send the request.
    err = esp_http_client_perform(this->http_handle);
    esp_http_client_close(this->http_handle);
    if (err != ESP_OK) {
        lock.unlock();
        return err;
    }
    net_lock.reset();

    // Check the status code.
    // TODO: Handle other status codes.
    auto status_code = esp_http_client_get_status_code(this->http_handle);
    if (status_code != 200) {
        lock.unlock();
        ESP_LOGE(TAG, "got non 200 status code: %d", status_code);
        return ESP_FAIL;
    }

    bool changed = false;

    // Parse the incoming config from the fixed response buffer. A single
    // buffer is large enough for every config field.
    constexpr auto PARAM_BUF_LEN = NETSENDER_IO_SIZE > NETSENDER_WIFI_SIZE ? NETSENDER_IO_SIZE : NETSENDER_WIFI_SIZE;
    char param[PARAM_BUF_LEN];
    int32_t number = 0;

    if (netsender_extract_json(resp_buf, "mp", param, sizeof(param)) && parse_int(param, number) &&
        number != this->config.monPeriod) {
        if (number > 0 && number <= SHRT_MAX) {
            this->config.monPeriod = static_cast<short>(number);
            ESP_LOGI(TAG, "monPeriod changed: %d", this->config.monPeriod);
            changed = true;
        } else {
            ESP_LOGW(TAG, "invalid monPeriod: %ld", static_cast<long>(number));
        }
    }
    if (netsender_extract_json(resp_buf, "ap", param, sizeof(param)) && parse_int(param, number) &&
        number != this->config.actPeriod) {
        if (number >= 0 && number <= SHRT_MAX) {
            this->config.actPeriod = static_cast<short>(number);
            ESP_LOGI(TAG, "actPeriod changed: %d", this->config.actPeriod);
            changed = true;
        } else {
            ESP_LOGW(TAG, "invalid actPeriod: %ld", static_cast<long>(number));
        }
    }
    if (netsender_extract_json(resp_buf, "wi", param, sizeof(param)) && strcmp(param, this->config.wifi) != 0) {
        pad_copy(this->config.wifi, param, NETSENDER_WIFI_SIZE);
        ESP_LOGI(TAG, "wifi changed: %s", this->config.wifi);
        changed = true;
    }
    if (netsender_extract_json(resp_buf, "dk", param, sizeof(param)) && strcmp(param, this->config.dkey) != 0) {
        pad_copy(this->config.dkey, param, CONFIG_NETSENDER_DKEY_SIZE);
        ESP_LOGI(TAG, "dkey changed: %s", this->config.dkey);
        changed = true;
    }
    if (netsender_extract_json(resp_buf, "ip", param, sizeof(param)) && strcmp(param, this->config.inputs) != 0) {
        if (check_pins(param) >= 0) {
            pad_copy(this->config.inputs, param, NETSENDER_IO_SIZE);
            ESP_LOGI(TAG, "inputs changed: %s", this->config.inputs);
            changed = true;
        } else {
            ESP_LOGW(TAG, "invalid inputs: %s", param);
        }
    }
    if (netsender_extract_json(resp_buf, "op", param, sizeof(param)) && strcmp(param, this->config.outputs) != 0) {
        if (check_pins(param) >= 0) {
            pad_copy(this->config.outputs, param, NETSENDER_IO_SIZE);
            ESP_LOGI(TAG, "outputs changed: %s", this->config.outputs);
            changed = true;
        } else {
            ESP_LOGW(TAG, "invalid outputs: %s", param);
        }
    }

    lock.unlock();

    if (changed) {
        this->configured = true;
        write_nvs_config();
        print_config();
        if (this->config_callback != nullptr) {
            config_callback(&this->config);
        }
    }

    return ESP_OK;
}

void Netsender::append_pin_to_url(char *url, netsender_pin_t &pin)
{
    auto cur_len = strlen(url);

    if (cur_len + 8 >= MAX_URL_LEN) {
        ESP_LOGE(TAG, "appending pin could exceed maximum url length");
        return;
    }

    // Use ? seperator for first param, and & for all others.
    auto sep = strchr(url, '?') == NULL ? "?" : "&";

    snprintf(url + cur_len, (MAX_URL_LEN + 1) - cur_len, "%s%s=%lld", sep, pin.name, pin.value.value());
}

esp_err_t Netsender::req_poll()
{
    ESP_LOGD(TAG, "--- POLLING ---");

    char url[MAX_URL_LEN + 1];

    // Create request url.
    snprintf(url, sizeof(url),
             "%s%s"      // Domain and Enpoint.
             "?ma=%s"    // MAC Address.
             "&dk=%s"    // Device Key.
             "&ut=%lld", // Uptime.
             CONFIG_NETSENDER_REMOTE_HOST, netsender_endpoint::POLL, this->mac, this->config.dkey, uptime());

    for (auto i = 0; i < input_cnt; i++) {
        auto &pin = inputs[i];
        if (pin.read != nullptr) {
            // Read non-binary pins.
            pin.value = pin.read();
            if (!pin.value.has_value()) {
                ESP_LOGE(TAG, "failed to read pin %s", pin.name);
                continue;
            }
            ESP_LOGD(TAG, "read non-binary pin %s: %d", pin.name, pin.value.value());
            pin.data = NULL;
        } else if (pin.read_binary != nullptr) {
            // Read binary pins.
            auto out = pin.read_binary();
            if (!out.has_value()) {
                ESP_LOGE(TAG, "failed to read pin %s", pin.name);
                continue;
            }
            pin.data_storage = std::move(out.value());
            pin.data = pin.data_storage.data();
            pin.value = pin.data_storage.size();
            ESP_LOGD(TAG, "read binary pin %s: %d", pin.name, pin.value.value());
        }

        append_pin_to_url(url, pin);
    }

    // Get lock for http_client.
    using namespace std::chrono_literals;
    std::unique_lock<std::timed_mutex> lock(this->http_handle_mu, 500ms);

    if (!lock.owns_lock()) {
        // The http handle is busy.
        ESP_LOGE(TAG, "Unable to acquire lock for config request");
        return ESP_FAIL;
    }

    auto err = esp_http_client_set_url(this->http_handle, url);
    if (err != ESP_OK) {
        lock.unlock();
        return err;
    }
    err = esp_http_client_set_method(this->http_handle, HTTP_METHOD_GET);
    if (err != ESP_OK) {
        lock.unlock();
        return err;
    }

    // Create body data to append to request.
    static constexpr auto MAX_BODY_LEN = 1024 * 4;
    static char body[1024 * 4];
    auto pos = 0;
    for (auto i = 0; i < input_cnt; i++) {
        auto &pin = inputs[i];
        if (pin.data == NULL) {
            continue;
        }

        if (pos + pin.value.value() >= MAX_BODY_LEN) {
            ESP_LOGI(TAG, "binary data would exceed max body length: %d bytes over",
                     pos + pin.value.value() - MAX_BODY_LEN);
            continue;
        }
        memcpy(body + pos, pin.data, pin.value.value());
        pos += pin.value.value();
    }

    // Append body if any.
    if (pos != 0) {
        auto err = esp_http_client_set_method(this->http_handle, HTTP_METHOD_POST);
        if (err != ESP_OK) {
            lock.unlock();
            ESP_LOGE(TAG, "unable to set client method: %s", esp_err_to_name(err));
            return err;
        }

        err = esp_http_client_set_header(this->http_handle, "Content-Type", "application/json");
        if (err != ESP_OK) {
            lock.unlock();
            ESP_LOGE(TAG, "unable to set content-type: %s", esp_err_to_name(err));
            return err;
        }

        err = esp_http_client_set_post_field(this->http_handle, (const char *)body, pos);
        if (err != ESP_OK) {
            lock.unlock();
            ESP_LOGE(TAG, "unable to set post field: %s", esp_err_to_name(err));
            return err;
        }
    } else {
        err = esp_http_client_set_method(this->http_handle, HTTP_METHOD_GET);
        if (err != ESP_OK) {
            lock.unlock();
            return err;
        }
    }

    std::optional<std::unique_lock<std::mutex>> net_lock;
    if (acquire_net) {
        net_lock = this->acquire_net();
        if (!net_lock.has_value()) {
            return ESP_ERR_INVALID_STATE;
        }
    }

    // Send the request.
    err = esp_http_client_perform(this->http_handle);
    esp_http_client_close(this->http_handle);
    if (err != ESP_OK) {
        lock.unlock();
        return err;
    }
    net_lock.reset();

    // Clear post data.
    err = esp_http_client_set_post_field(this->http_handle, NULL, 0);

    // Check the status code.
    // TODO: Handle other status codes.
    auto status_code = esp_http_client_get_status_code(http_handle);
    if (status_code != 200) {
        lock.unlock();
        ESP_LOGE(TAG, "got non 200 status code: %d", status_code);
        return ESP_FAIL;
    }

    // Parse the response while the HTTP buffer is locked, then act on it
    // after releasing the lock, since these actions may issue new requests.
    ESP_LOGD(TAG, "poll response: %s", this->resp_buf);
    char rc[16];
    char vs[16];
    int32_t response_code = 0;
    int32_t new_varsum = 0;
    const auto has_rc = netsender_extract_json(resp_buf, "rc", rc, sizeof(rc)) && parse_int(rc, response_code);
    const auto has_vs = netsender_extract_json(resp_buf, "vs", vs, sizeof(vs)) && parse_int(vs, new_varsum);
    lock.unlock();

    if (has_rc) {
        ESP_LOGD(TAG, "got response code: %ld", static_cast<long>(response_code));
        if (handle_response_code(response_code) != ESP_OK) {
            ESP_LOGE(TAG, "failed to handle response code");
        }
    }

    if (has_vs) {
        ESP_LOGD(TAG, "got varsum: %ld", static_cast<long>(new_varsum));
        if (new_varsum != this->varsum) {
            ESP_LOGD(TAG, "varsum changed, getting vars");
            req_vars();
        }
    }

    return ESP_OK;
}

esp_err_t Netsender::init_http_handle()
{
    // Configure client.
    esp_http_client_config_t config = {};
    config.url = CONFIG_NETSENDER_REMOTE_HOST;
    config.disable_auto_redirect = true;
    config.event_handler = http_event_handler;
    config.user_data = this->resp_buf;

    // Init http client.
    this->http_handle = esp_http_client_init(&config);

    if (this->http_handle == NULL) {
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t Netsender::req_vars()
{
    ESP_LOGD(TAG, "--- REQUESTING VARS ---");

    char url[MAX_URL_LEN + 1];

    // Create request url.
    snprintf(url, sizeof(url),
             "%s%s"    // Domain and Enpoint.
             "?ma=%s"  // MAC Address.
             "&dk=%s", // Device Key.
             CONFIG_NETSENDER_REMOTE_HOST, netsender_endpoint::VARS, this->mac, this->config.dkey);

    using namespace std::chrono_literals;
    std::unique_lock<std::timed_mutex> lock(this->http_handle_mu, 500ms);

    if (!lock.owns_lock()) {
        // The http handle is busy.
        ESP_LOGE(TAG, "Unable to acquire lock for vars request");
        return ESP_FAIL;
    }

    auto err = esp_http_client_set_url(this->http_handle, url);
    if (err != ESP_OK) {
        lock.unlock();
        return err;
    }
    err = esp_http_client_set_method(this->http_handle, HTTP_METHOD_GET);
    if (err != ESP_OK) {
        lock.unlock();
        return err;
    }

    std::optional<std::unique_lock<std::mutex>> net_lock;
    if (acquire_net) {
        net_lock = this->acquire_net();
        if (!net_lock.has_value()) {
            return ESP_ERR_INVALID_STATE;
        }
    }

    // Send the request.
    err = esp_http_client_perform(this->http_handle);
    esp_http_client_close(this->http_handle);
    if (err != ESP_OK) {
        lock.unlock();
        return err;
    }
    net_lock.reset();

    // Check the status code.
    // TODO: Handle other status codes.
    auto status_code = esp_http_client_get_status_code(this->http_handle);
    if (status_code != 200) {
        lock.unlock();
        ESP_LOGE(TAG, "got non 200 status code: %d", status_code);
        return ESP_FAIL;
    }

    ESP_LOGD(TAG, "vars response: %s", this->resp_buf);

    // Parse the varsum while the response buffer is locked. The callback is
    // also called while locked so that it can read the response buffer safely.
    char vs[16];
    int32_t new_varsum = 0;
    const auto has_vs = netsender_extract_json(resp_buf, "vs", vs, sizeof(vs)) && parse_int(vs, new_varsum);

    if (this->parse_variable_callback == nullptr) {
        lock.unlock();
        ESP_LOGE(TAG, "no variable parser registered");
        return ESP_FAIL;
    }

    err = this->parse_variable_callback(this->resp_buf);
    lock.unlock();

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "unable to parse variables in callback");
        return ESP_FAIL;
    }

    if (has_vs) {
        ESP_LOGD(TAG, "got varsum: %ld", static_cast<long>(new_varsum));
        // Update varsum with new varsum.
        this->varsum = new_varsum;
    }

    return ESP_OK;
}

esp_err_t Netsender::handle_response_code(int32_t rc)
{
    esp_err_t err;
    switch (rc) {
    case NETSENDER_RC_OK:
        // Do nothing.
        break;
    case NETSENDER_RC_UPDATE:
        err = req_config();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "update failed: %s", esp_err_to_name(err));
        }
        break;
    case NETSENDER_RC_REBOOT:
        esp_restart();
        break;
    case NETSENDER_RC_DEBUG:
        // TODO: implement debug?
        break;
    case NETSENDER_RC_UPGRADE:
        // TODO: implement upgrade?
        break;
    case NETSENDER_RC_ALARM:
        // TODO: implement alarm.
        break;
    case NETSENDER_RC_TEST:
        // TODO: implement test.
        break;
    default:
        ESP_LOGE(TAG, "got unexpected response code: %ld", static_cast<long>(rc));
        return ESP_FAIL;
    }

    return ESP_OK;
}

int64_t Netsender::uptime() const { return esp_timer_get_time() / 1000000; }

namespace {

const char *skip_space(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
        p++;
    }
    return p;
}

// skip_json_string returns the position just after the closing quote of the
// string starting at p, or nullptr if the string is not terminated.
const char *skip_json_string(const char *p)
{
    p++; // Skip the opening quote.
    while (*p != '\0') {
        if (*p == '\\' && p[1] != '\0') {
            p += 2;
            continue;
        }
        if (*p == '"') {
            return p + 1;
        }
        p++;
    }
    return nullptr;
}

// copy_json_string decodes a quoted JSON string into out. Unsupported escapes
// are preserved verbatim. Returns false if the string is malformed or does not
// fit.
bool copy_json_string(const char *p, char *out, size_t out_len)
{
    p++; // Skip the opening quote.
    size_t n = 0;
    while (*p != '\0') {
        if (*p == '"') {
            out[n] = '\0';
            return true;
        }

        char c = *p;
        if (c == '\\') {
            p++;
            c = *p;
            switch (c) {
            case '"':
            case '\\':
            case '/':
                break;
            case 'b':
                c = '\b';
                break;
            case 'f':
                c = '\f';
                break;
            case 'n':
                c = '\n';
                break;
            case 'r':
                c = '\r';
                break;
            case 't':
                c = '\t';
                break;
            case '\0':
                return false;
            default:
                // Preserve escapes we do not decode, such as \uXXXX.
                if (n + 2 >= out_len) {
                    return false;
                }
                out[n++] = '\\';
                break;
            }
        }

        if (n + 1 >= out_len) {
            return false;
        }
        out[n++] = c;
        p++;
    }

    return false;
}

// copy_json_number copies an unquoted JSON scalar into out.
bool copy_json_number(const char *p, char *out, size_t out_len)
{
    p = skip_space(p);
    size_t n = 0;
    while (*p != '\0' && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') {
        if (n + 1 >= out_len) {
            return false;
        }
        out[n++] = *p++;
    }

    out[n] = '\0';
    return n > 0;
}

} // namespace

bool netsender_extract_json(const char *json, const char *name, char *out, size_t out_len)
{
    if (json == nullptr || name == nullptr || out == nullptr || out_len == 0) {
        return false;
    }

    const auto name_len = strlen(name);
    const char *p = json;
    while ((p = strchr(p, '"')) != nullptr) {
        const char *key_begin = p + 1;
        const char *key_end = skip_json_string(p);
        if (key_end == nullptr) {
            return false;
        }

        const char *after_key = skip_space(key_end);
        if (*after_key != ':') {
            // This was a string value, not a key. Continue searching.
            p = key_end;
            continue;
        }

        const auto key_len = static_cast<size_t>(key_end - key_begin - 1);
        if (key_len == name_len && memcmp(key_begin, name, key_len) == 0) {
            const char *value = skip_space(after_key + 1);
            if (*value == '"') {
                return copy_json_string(value, out, out_len);
            }
            return copy_json_number(value, out, out_len);
        }

        p = key_end;
    }

    return false;
}

void pad_copy(char *dst, const char *src, size_t size)
{
    int ii = 0;
    for (; ii < size - 1 && ii < strlen(src); ii++) {
        dst[ii] = src[ii];
    }
    for (; ii < size; ii++) {
        dst[ii] = '\0';
    }
}

int check_pins(const char *names)
{
    const char *start = names;
    int ii = 0;
    while (*start != '\0') {
        const char *finish = strchr(start, ',');
        if (finish == NULL) {
            if (!is_valid_pin_name(start, 0)) {
                return -1;
            }
            ii++;
            break;
        }
        if (!is_valid_pin_name(start, finish - start)) {
            return -1;
        }
        ii++;
        start = finish + 1;
    }
    if (ii > CONFIG_NETSENDER_MAX_PINS) {
        return -1;
    }
    return ii;
}

bool is_valid_pin_name(const char *name, size_t len)
{
    if (len == 0) {
        len = strlen(name);
    }
    if (len > NETSENDER_PIN_SIZE - 1) {
        return false;
    }
    switch (name[0]) {
    case 'A':
    case 'B':
    case 'D':
    case 'T':
    case 'X':
        if (!isdigit(name[1])) {
            return false;
        }
        if (len == 2) {
            return true; // Single-digit pin.
        }
        if (!isdigit(name[2])) {
            return false;
        }
        return true; // Double-digit pin.
    }
    return false;
}
