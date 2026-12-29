/*
  Name:
    netsender.hpp - An ESP-IDF component to implement the netsender protocol.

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

#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <stddef.h>
#include <stdint.h>
#include <vector>

#include "esp_err.h"
#include "esp_http_client.h"

#include "sdkconfig.h"

constexpr const auto NETSENDER_MAC_SIZE = 18;
constexpr const auto NETSENDER_WIFI_SIZE = 80;
constexpr const auto NETSENDER_PIN_SIZE = 4;
constexpr const auto NETSENDER_IO_SIZE = (CONFIG_NETSENDER_MAX_PINS * NETSENDER_PIN_SIZE);
constexpr const auto NETSENDER_MAX_HANDLERS = 2;
constexpr const auto NETSENDER_VERSION = "0.2.0";

// Device modes.
namespace netsender_mode {
constexpr auto ONLINE = "Normal";
constexpr auto OFFLINE = "Offline";
}; // namespace netsender_mode

// Device requests.
enum netsender_request_type_t {
    NETSENDER_REQUEST_TYPE_CONFIG = 0,
    NETSENDER_REQUEST_TYPE_POLL = 1,
    NETSENDER_REQUEST_TYPE_ACT = 2,
    NETSENDER_REQUEST_TYPE_VARS = 3,
};

// Netsender request endpoints.
namespace netsender_endpoint {
static constexpr const auto CONFIG = "/config";
static constexpr const auto POLL = "/poll";
static constexpr const auto VARS = "/vars";
}; // namespace netsender_endpoint

// Service response codes.
enum netsender_rc_t {
    NETSENDER_RC_OK = 0,
    NETSENDER_RC_UPDATE = 1,
    NETSENDER_RC_REBOOT = 2,
    NETSENDER_RC_DEBUG = 3,
    NETSENDER_RC_UPGRADE = 4,
    NETSENDER_RC_ALARM = 5,
    NETSENDER_RC_TEST = 6
};

// Boot codes.
enum netsender_boot_code_t {
    NETSENDER_BOOT_CODE_NORMAL = 0x00, // Normal reboot (operator requested).
    NETSENDER_BOOT_CODE_WIFI = 0x01,   // Reboot due to error when trying to disconnect from Wifi.
    NETSENDER_BOOT_CODE_ALARM = 0x02,  // Alarm auto-restart.
};

/**
 * @brief netsender client configuration
 *
 * Configuration parameters are saved to the first 384 bytes of EEPROM
 * for the netsender device respectively as follows:
 *   Version        (length 2)
 *   Mon. period    (length 2)
 *   Act. period    (length 2)
 *   Boot           (length 2)
 *   WiFi ssid,key  (length 80)
 *   Device key     (length 32)
 *   Inputs         (length 80)  * 10 or 20 x 4
 *   Outputs        (length 80)  * 10 or 20 x 4
 *   Reserved       (length to pad to 384 bytes)
 */
struct netsender_configuration_t {
    short version;
    short monPeriod;
    short actPeriod;
    short boot;
    char wifi[NETSENDER_WIFI_SIZE];
    char dkey[CONFIG_NETSENDER_DKEY_SIZE];
    char inputs[NETSENDER_IO_SIZE];
    char outputs[NETSENDER_IO_SIZE];
    char reserved[CONFIG_NETSENDER_RESERVED_SIZE];
};

// Callback types used by the NetSender client. These are intentionally plain
// function pointers, as the callbacks are non-capturing.
using pin_read_fn = std::optional<int64_t> (*)();
using pin_read_binary_fn = std::optional<std::vector<uint8_t>> (*)();
using variable_parser_fn = esp_err_t (*)(const char *);
using config_callback_fn = esp_err_t (*)(netsender_configuration_t *);

// Pin represents a pin name and value and optional POST data.
struct netsender_pin_t {
    char name[NETSENDER_PIN_SIZE];
    pin_read_fn read = nullptr;
    pin_read_binary_fn read_binary = nullptr;
    std::optional<int64_t> value;
    std::vector<uint8_t> data_storage;
    uint8_t *data = nullptr;
};

// extract_json gets a string or integer value from JSON, writing it to the
// supplied fixed-size buffer. Returns false if the field is missing, malformed,
// or does not fit in the output buffer.
// NB: This is NOT a general-purpose JSON parser.
bool netsender_extract_json(const char *json, const char *name, char *out, size_t out_len);

class Netsender {
  public:
    using AcquireNetFn = std::function<std::optional<std::unique_lock<std::mutex>>()>;

    /**
     * @brief initialise the netsender client.
     *
     * @param interface_handle handle to make requests on the interface.
     */
    Netsender();

    /**
     * @brief prints device config.
     */
    constexpr void print_config() const;

    /**
     * @brief get wifi credentials.
     */
    const char *get_wifi_credentials();

    /**
     * @brief append a read function and associated pin.
     */
    esp_err_t register_input(char *pin_name, pin_read_fn read_func);

    /**
     * @brief append a binary read function to an associated pin.
     */
    esp_err_t register_binary_input(char *pin_name, pin_read_binary_fn read_func);

    /**
     * @brief register a callback to handle variable parsing.
     *
     * @param parser_func callback function to be called with the var request
     * response.
     */
    esp_err_t register_variable_parser(variable_parser_fn parser_func);

    /**
     * @brief register a callback to be called on config updates.
     *
     * @param config_callback_func callback function to be called on the config
     * update.
     */
    esp_err_t register_config_callback(config_callback_fn config_callback_func);

    /**
     * @brief makes a request to get variables.
     *
     * This function should be called
     */
    esp_err_t heartbeat();

    /**
     * @brief set the current varsum.
     *
     * @param varsum the new varsum.
     */
    void set_varsum(const int32_t varsum);

    /**
     * @brief start netsender task.
     */
    void start();

    void register_network_hook(AcquireNetFn fn);

    ~Netsender();

  private:
    /**
     * Netsender has been configured.
     */
    bool configured;

    /**
     * Persistent handle for http requests.
     */
    esp_http_client_handle_t http_handle;

    /**
     * Mutex for persistent http_handle.
     */
    std::timed_mutex http_handle_mu;

    /**
     * @brief init function for http_handle.
     */
    esp_err_t init_http_handle();

    /**
     * Latest varsum value.
     */
    int32_t varsum = 0;

    /**
     * @brief internal buffer for HTTP response.
     */
    char resp_buf[CONFIG_NETSENDER_MAX_HTTP_OUTPUT_BUFFER + 1] = {0};

    /**
     * @appends a query parameter for a pin to a url.
     */
    void append_pin_to_url(char *url, netsender_pin_t &pin);

    /**
     * Netsender Configuration.
     */
    netsender_configuration_t config{};

    /**
     * string formatted MAC.
     */
    char mac[18];

    /**
     * @brief wraps run function to create new task.
     */
    static void task_wrapper(void *params);

    /**
     * @brief main run loop of the netsender client.
     *
     * run is called by task_wrapper, to run the loop
     * in a task.
     */
    void run();

    /**
     * @brief makes a config request to the remote server.
     *
     * @sideeffect updates the instance config and NVS storage
     * if the returned config has changed.
     */
    esp_err_t req_config();

    /**
     * @brief makes a poll request to the remote server.
     */
    esp_err_t req_poll();

    /**
     * @brief makes a vars request to the remote server.
     */
    esp_err_t req_vars();

    /**
     * @brief handles response codes from server request.
     */
    esp_err_t handle_response_code(int32_t rc);

    /**
     * Read the config from non-volatile storage (NVS).
     */
    esp_err_t read_nvs_config();

    /**
     * Write the config to non-volatile storage (NVS).
     */
    esp_err_t write_nvs_config();

    /**
     * @brief returns time in seconds since last reboot.
     */
    int64_t uptime() const;

    /**
     * Count of inputs and outputs.
     */
    size_t input_cnt = 0;
    size_t output_cnt = 0;

    /**
     * Pins for inputs and outputs.
     */
    netsender_pin_t inputs[CONFIG_NETSENDER_MAX_PINS];
    netsender_pin_t outputs[CONFIG_NETSENDER_MAX_PINS];

    /**
     * @brief callback used to handle variable parsing.
     */
    variable_parser_fn parse_variable_callback = nullptr;

    /** @brief callback function for configuration changes
     *
     * called when the configuration has changed. This is set
     * by calling register_config_callback()
     */
    config_callback_fn config_callback = nullptr;

    /**
     * @brief hook used to acquire the network.
     */
    AcquireNetFn acquire_net;
};
