#ifndef S3DASH_BLE_CLIENT_H
#define S3DASH_BLE_CLIENT_H

// BLE client for the CANMIM board.
//
// Single-profile GATT client: scans for the advertiser named
// "ECAN_XXXX", connects, discovers the CANMIM service (0x1FF8),
// programs the CAN filter characteristic (0x0002) with the IDs the
// dash wants streamed, subscribes to notifications on the main
// characteristic (0x0001) and forwards each notification to the
// registered callback (S3Dash's notify_cb, which hands the frame to
// decode_can_frame). On disconnect it reports through the disconnect
// callback and restarts scanning.
//
// The link flow is the explicit state machine in ble_state.h; this
// class owns the state and is the only place it advances. This file
// replaces the Espressif gatt_client sample the code started from
// (gl_profile_tab, the profile loop, GATTC_DEMO naming are gone); the
// wire-visible behavior -- scan parameters, name match, UUIDs, filter
// bytes and write order, MTU request, reconnect scanning -- is
// unchanged. See PORT.md before touching the event sequence: it is
// known-working against a real CANMIM board.

#include <cstddef>
#include <cstdint>

#include "esp_gap_ble_api.h"
#include "esp_gattc_api.h"

#include "ble_state.h"

class CanmimClient
{
public:
    using NotifyCallback = void (*)(uint8_t *data, size_t len);
    using DisconnectCallback = void (*)();

    static CanmimClient &instance();

    // Bring up the BT controller + Bluedroid and register this client.
    // Init path: a failure is logged and init stops (the dash keeps
    // running without BLE), exactly as the original ble_init behaved.
    void init();

    void setNotifyCallback(NotifyCallback cb) { notify_cb_ = cb; }
    void setDisconnectCallback(DisconnectCallback cb) { disconnect_cb_ = cb; }

private:
    CanmimClient() = default;

    // ESP-IDF C callbacks; both forward to the singleton instance.
    static void gapCallback(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param);
    static void gattcCallback(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if, esp_ble_gattc_cb_param_t *param);

    void onGapEvent(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param);
    void onGattcEvent(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if, esp_ble_gattc_cb_param_t *param);
    // The two long GATTC cases, split out of onGattcEvent.
    void onServiceSearchComplete(esp_gatt_if_t gattc_if, esp_ble_gattc_cb_param_t *p_data);
    void onNotifyRegistration(esp_gatt_if_t gattc_if, esp_ble_gattc_cb_param_t *p_data);

    void linkEvent(BleLinkEvent event) { state_ = ble_link_transition(state_, event); }

    BleLinkState state_ = BleLinkState::kScanning;
    esp_gatt_if_t gattc_if_ = ESP_GATT_IF_NONE; // set by ESP_GATTC_REG_EVT
    uint16_t conn_id_ = 0;
    uint16_t service_start_handle_ = 0;
    uint16_t service_end_handle_ = 0;
    uint16_t char_handle_ = 0;
    uint16_t char_filter_handle_ = 0;
    esp_bd_addr_t remote_bda_ = {};
    NotifyCallback notify_cb_ = nullptr;
    DisconnectCallback disconnect_cb_ = nullptr;
};

// Entry points used by S3Dash.cpp (the API the old ble.h exposed);
// they forward to the singleton client.
void ble_init();
void set_ble_notify_callback(CanmimClient::NotifyCallback notify_func);
void set_ble_disconnect_callback(CanmimClient::DisconnectCallback disconnect_func);

#endif
