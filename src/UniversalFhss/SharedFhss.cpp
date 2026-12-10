#include "SharedFhss.h"
#include <string.h>

namespace SharedFhss {
namespace {
void put16(uint8_t *p, uint16_t n) { p[0] = static_cast<uint8_t>(n); p[1] = static_cast<uint8_t>(n >> 8); }
void put32(uint8_t *p, uint32_t n) { for (int i=0; i<4; ++i) p[i] = static_cast<uint8_t>(n >> (8*i)); }
void put64(uint8_t *p, uint64_t n) { for (int i=0; i<8; ++i) p[i] = static_cast<uint8_t>(n >> (8*i)); }
uint16_t get16(const uint8_t *p) { return p[0] | (static_cast<uint16_t>(p[1]) << 8); }
uint32_t get32(const uint8_t *p) { uint32_t n=0; for (int i=0; i<4; ++i) n |= static_cast<uint32_t>(p[i]) << (8*i); return n; }
uint64_t get64(const uint8_t *p) { uint64_t n=0; for (int i=0; i<8; ++i) n |= static_cast<uint64_t>(p[i]) << (8*i); return n; }
void nonce(const Header &h, uint8_t out[12]) {
    out[0]=h.sender;
    out[1]=static_cast<uint8_t>(h.boot);
    out[2]=static_cast<uint8_t>(h.boot>>8);
    out[3]=static_cast<uint8_t>(h.boot>>16);
    put64(out+4, h.counter);
}
uint32_t random32(uint32_t &x) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
}

Schedule::Schedule(uint16_t network)
{
    for (uint8_t i=0; i<kChannels; ++i) _order[i]=i;
    uint32_t x=0x9e3779b9u ^ (static_cast<uint32_t>(network)*0x85ebca6bu);
    if (!x) x=1;
    for (uint8_t i=kChannels-1; i>0; --i) {
        uint8_t j=static_cast<uint8_t>(random32(x)%(i+1));
        uint8_t tmp=_order[i]; _order[i]=_order[j]; _order[j]=tmp;
    }
}

bool TxBudget::reserve(uint32_t slot, uint32_t offsetUs, uint32_t rfUs)
{
    if (!_valid || slot != _slot) { _slot=slot; _usedUs=0; _valid=true; }
    if (!rfUs || offsetUs < kTxStartUs || offsetUs + rfUs > kTxEndUs ||
        rfUs > kMaxRfUs - _usedUs) return false;
    _usedUs += rfUs;
    return true;
}

size_t encode(const Header &h, const uint8_t *data, uint8_t len,
              const uint8_t key[16], Crypto &crypto, uint8_t out[kMaxPacket])
{
    if (!key || !out || len > kMaxData || (len && !data) || h.type < 1 || h.type > 2 ||
        !h.boot || h.boot > 0xffffff) return 0;
    out[0]=static_cast<uint8_t>((1u << 4) | h.type);
    out[1]=h.sender; put16(out+2,h.network); put32(out+4,h.boot);
    put64(out+8,h.counter); put32(out+16,h.slot);
    uint8_t iv[12]; nonce(h,iv);
    if (!crypto.seal(key,iv,out,kHeaderBytes,data,len,out+kHeaderBytes,out+kHeaderBytes+len)) return 0;
    return kHeaderBytes+len+kTagBytes;
}

bool decode(const uint8_t *p, size_t n, uint16_t network,
            const uint8_t key[16], Crypto &crypto, Header &h,
            uint8_t data[kMaxData], uint8_t &len)
{
    if (!p || !key || !data || n < kHeaderBytes+kTagBytes || n > kMaxPacket ||
        (p[0] >> 4) != 1 || (p[0] & 15) < 1 || (p[0] & 15) > 2 || get16(p+2)!=network) return false;
    Header candidate{static_cast<uint8_t>(p[0]&15),p[1],get16(p+2),get32(p+4),get64(p+8),get32(p+16)};
    if (!candidate.boot || candidate.boot > 0xffffff) return false;
    const uint8_t count=static_cast<uint8_t>(n-kHeaderBytes-kTagBytes);
    uint8_t iv[12]; nonce(candidate,iv);
    if (!crypto.open(key,iv,p,kHeaderBytes,p+kHeaderBytes,count,p+kHeaderBytes+count,data)) return false;
    h=candidate; len=count; return true;
}

bool ReplayGuard::accept(const Header &h)
{
    if (_valid && h.sender==_sender && (h.boot < _boot || (h.boot==_boot && h.counter<=_counter))) return false;
    _sender=h.sender; _boot=h.boot; _counter=h.counter; _valid=true; return true;
}
} // namespace SharedFhss
