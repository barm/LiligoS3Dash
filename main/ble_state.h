#ifndef S3DASH_BLE_STATE_H
#define S3DASH_BLE_STATE_H

#include <cstdint>

// Explicit state machine for the BLE GATT client link in ble.cpp.
//
// This used to be two independent booleans in ble.cpp:
//   connect    -- set when a matching advertiser was seen and a GATT
//                 open requested, cleared on disconnect;
//   get_server -- set when the CANMIM service was found during
//                 discovery, cleared on disconnect.
// Every decision in ble.cpp only ever read those flags in combination,
// which is a state machine wearing a trench coat:
//
//   kScanning    connect=F get_server=F  scanning for the CANMIM advert
//   kConnecting  connect=T get_server=F  advert matched, open requested
//   kDiscovering connect=T get_server=F  connected, discovery in flight
//   kReady       connect=T get_server=T  service found, chars usable
//
// kConnecting and kDiscovering have the same flag encoding; they are
// split because the CONNECT event is a real, meaningful step in the
// flow and naming it makes the event handlers read in order. No code
// distinguishes them, exactly as no code distinguished the flags there.
//
// ble_link_transition() is the single transition point: ble.cpp feeds
// it events and never assigns the state variable directly. It is pure
// and ESP-IDF-free so tools/host_check.cpp can assert the table.

enum class BleLinkState : uint8_t
{
    kScanning,
    kConnecting,
    kDiscovering,
    kReady,
};

enum class BleLinkEvent : uint8_t
{
    kAdvertiserMatched, // scan result matched the CANMIM device name
    kConnected,         // ESP_GATTC_CONNECT_EVT
    kServiceFound,      // search result matched the CANMIM service UUID
    kDisconnected,      // ESP_GATTC_DISCONNECT_EVT
};

constexpr BleLinkState ble_link_transition(BleLinkState state, BleLinkEvent event)
{
    switch (event)
    {
    case BleLinkEvent::kDisconnected:
        // From any state: both old flags cleared, and the disconnect
        // handler restarts scanning.
        return BleLinkState::kScanning;
    case BleLinkEvent::kAdvertiserMatched:
        // The old code only opened a connection when `connect` was
        // false, i.e. from kScanning; a duplicate match is ignored.
        return state == BleLinkState::kScanning ? BleLinkState::kConnecting : state;
    case BleLinkEvent::kConnected:
        return state == BleLinkState::kConnecting ? BleLinkState::kDiscovering : state;
    case BleLinkEvent::kServiceFound:
        // The old code set get_server unconditionally on a UUID match;
        // matches only arrive while connected, so accept from either
        // connected state.
        return (state == BleLinkState::kConnecting || state == BleLinkState::kDiscovering)
                   ? BleLinkState::kReady
                   : state;
    }
    return state;
}

#endif
