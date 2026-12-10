#pragma once

#include "SharedFhss.h"

namespace SharedFhss {
namespace LongFrame {

constexpr size_t kPacketBytes = 255;
constexpr size_t kHeaderBytes = 13;
constexpr size_t kCellBytes = 226;
constexpr size_t kRtcmBytes = kCellBytes - 2;
constexpr uint8_t kNoMessageStart = 0xff;
constexpr uint64_t kMaxEpoch = (UINT64_C(1) << 48) - 1;

enum class Position : uint8_t { First, Second, Parity };

struct Header {
    uint16_t network;
    uint64_t epoch;
    uint32_t slot;
    Position position;
};

struct Cell {
    uint8_t bytes[kCellBytes];
    uint8_t count() const { return bytes[0]; }
    uint8_t firstMessageStart() const { return bytes[1]; }
    const uint8_t *rtcm() const { return bytes + 2; }
};

bool makeDataCell(const uint8_t *data, size_t size, uint8_t firstMessageStart, Cell &cell);
Cell makeParityCell(const Cell &first, const Cell &second);

// One frame per (epoch, slot, position) under a traffic key. Callers must
// commit a fresh epoch before nonce reuse could occur after boot or rollover.
bool seal(const Header &header, const Cell &cell, const uint8_t key[16], Crypto &crypto,
          uint8_t packet[kPacketBytes]);

// Header and plaintext remain unchanged on failure. Authentication alone does
// not establish that an epoch or slot is fresh for a listening rover.
bool open(const uint8_t *packet, size_t size, uint16_t network, const uint8_t key[16],
          Crypto &crypto, Header &header, Cell &cell);

class SlotDecoder {
  public:
    // Begin once per authenticated, live epoch/slot. The caller owns clock
    // tracking and replay protection across slots, boot epochs and resets.
    void begin(uint16_t network, uint64_t epoch, uint32_t slot);
    bool accept(const uint8_t *packet, size_t size, const uint8_t key[16], Crypto &crypto);

    // Returns a bit per available data cell. A lone data cell can be delivered
    // independently; a missing cell denotes a gap in the RTCM byte stream.
    uint8_t finish(Cell &first, Cell &second);

  private:
    Header _expected{};
    Cell _cells[3]{};
    uint8_t _received = 0;
    bool _active = false;
};

} // namespace LongFrame
} // namespace SharedFhss
