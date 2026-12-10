#pragma once

#include <stddef.h>
#include <stdint.h>

// Version 1 shared packet-level FHSS profile. No Arduino or radio dependencies.
// RF certification and cross-radio interoperability require hardware testing.
namespace SharedFhss {
constexpr uint8_t kChannels = 50;
constexpr uint32_t kFirstHz = 902250000;
constexpr uint32_t kSpacingHz = 500000;
constexpr uint32_t kSlotUs = 100000;
constexpr uint32_t kTxStartUs = 10000;
constexpr uint32_t kTxEndUs = 80000;
constexpr uint32_t kMaxRfUs = 70000;
constexpr uint8_t kMaxPacket = 63;
constexpr uint8_t kHeaderBytes = 20;
constexpr uint8_t kTagBytes = 16;
constexpr uint8_t kMaxData = kMaxPacket - kHeaderBytes - kTagBytes;

struct Header {
    uint8_t type; // 1=data, 2=clock beacon
    uint8_t sender;
    uint16_t network;
    uint32_t boot;
    uint64_t counter;
    uint32_t slot;
};

// Implemented by each MCU's authenticated AES-128-GCM provider.
class Crypto {
  public:
    virtual ~Crypto() {}
    virtual bool seal(const uint8_t key[16], const uint8_t nonce[12],
                      const uint8_t *aad, size_t aadLen, const uint8_t *plain,
                      size_t length, uint8_t *cipher, uint8_t tag[16]) = 0;
    virtual bool open(const uint8_t key[16], const uint8_t nonce[12],
                      const uint8_t *aad, size_t aadLen, const uint8_t *cipher,
                      size_t length, const uint8_t tag[16], uint8_t *plain) = 0;
};

class Schedule {
  public:
    explicit Schedule(uint16_t network);
    uint8_t channel(uint32_t slot) const { return _order[slot % kChannels]; }
    uint32_t frequencyHz(uint32_t slot) const { return kFirstHz + kSpacingHz * channel(slot); }
    static uint32_t slot(uint64_t epochUs) { return static_cast<uint32_t>(epochUs / kSlotUs); }
    static uint32_t offset(uint64_t epochUs) { return static_cast<uint32_t>(epochUs % kSlotUs); }
  private:
    uint8_t _order[kChannels];
};

// Reserve measured total RF time, including ramp. Reset only on a new slot.
class TxBudget {
  public:
    bool reserve(uint32_t slot, uint32_t offsetUs, uint32_t rfUs);
    void reset() { _valid = false; _usedUs = 0; }
  private:
    uint32_t _slot = 0;
    uint32_t _usedUs = 0;
    bool _valid = false;
};

// All multibyte fields are little endian. The header is authenticated AAD.
size_t encode(const Header &header, const uint8_t *data, uint8_t dataLen,
              const uint8_t key[16], Crypto &crypto, uint8_t out[kMaxPacket]);
bool decode(const uint8_t *packet, size_t length, uint16_t network,
            const uint8_t key[16], Crypto &crypto, Header &header,
            uint8_t data[kMaxData], uint8_t &dataLen);

// One receive-only stream per sender; reject replay and boot-counter rollback.
class ReplayGuard {
  public:
    bool accept(const Header &header);
  private:
    uint8_t _sender = 0;
    uint32_t _boot = 0;
    uint64_t _counter = 0;
    bool _valid = false;
};
} // namespace SharedFhss
