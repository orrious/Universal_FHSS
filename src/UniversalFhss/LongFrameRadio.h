#pragma once

#include "LongFrame.h"
#include <RadioLib.h>

namespace SharedFhss {
namespace LongFrame {

// RadioLib 8 transport for the universal long frame. A worker must service
// the SX1276 FIFO within 2 ms when active.
class Radio {
  public:
    Radio(Module &module, SX1262 &chip) : _module(module), _sx1262(&chip) {}
    Radio(Module &module, SX1276 &chip) : _module(module), _sx1276(&chip) {}

    int16_t begin(int8_t power);
    int16_t standby();
    int16_t tune(uint32_t hz);
    int16_t startReceive();
    // 0 while waiting, 1 for a complete frame, a RadioLib error on failure.
    int16_t pollReceive(uint8_t packet[kPacketBytes]);
    int16_t stageTransmit(const uint8_t packet[kPacketBytes]);
    int16_t launchTransmit();
    int16_t pollTransmit();

  private:
    Module &_module;
    SX1262 *_sx1262 = nullptr;
    SX1276 *_sx1276 = nullptr;
    size_t _offset = 0;
    uint8_t _rxLength = 0;
    const uint8_t *_tx = nullptr;
};

} // namespace LongFrame
} // namespace SharedFhss
