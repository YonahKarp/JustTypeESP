#pragma once

// Temporary BLE test transport. The production matrix will submit the same
// key events without enabling the radio.
bool start_ble_keyboard();

#include <array>
#include <cstdint>
#include <vector>
namespace bluetooth_settings {
using Address = std::array<uint8_t, 6>;
enum class Removal { Idle, Pending, Success, Failed };
bool devices(std::vector<Address> &out);
bool forget(const Address &address);
Removal removal();
}
