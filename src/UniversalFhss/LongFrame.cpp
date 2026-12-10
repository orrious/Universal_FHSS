#include "LongFrame.h"

#include <string.h>

namespace SharedFhss {
namespace LongFrame {
namespace {

constexpr uint8_t kVersion = 0x20;
static_assert(kHeaderBytes + kCellBytes + kTagBytes == kPacketBytes, "Long-frame wire length");

void writeLittleEndian(uint8_t *output, uint64_t value, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        output[i] = static_cast<uint8_t>(value >> (i * 8));
}

uint64_t readLittleEndian(const uint8_t *input, size_t size)
{
    uint64_t value = 0;
    for (size_t i = 0; i < size; ++i)
        value |= static_cast<uint64_t>(input[i]) << (i * 8);
    return value;
}

bool validHeader(const Header &header)
{
    return header.network && header.epoch && header.epoch <= kMaxEpoch &&
           static_cast<uint8_t>(header.position) <= static_cast<uint8_t>(Position::Parity);
}

bool validOffset(size_t count, uint8_t firstMessageStart)
{
    return firstMessageStart == kNoMessageStart || firstMessageStart < count;
}

bool validDataCell(const Cell &cell)
{
    if (cell.count() > kRtcmBytes || !validOffset(cell.count(), cell.firstMessageStart()))
        return false;
    for (size_t i = cell.count(); i < kRtcmBytes; ++i)
        if (cell.rtcm()[i] != 0)
            return false;
    return true;
}

bool readHeader(const uint8_t *packet, size_t size, Header &header)
{
    if (!packet || size != kPacketBytes || (packet[0] & 0xfc) != kVersion)
        return false;
    header.position = static_cast<Position>(packet[0] & 3);
    header.network = static_cast<uint16_t>(readLittleEndian(packet + 1, 2));
    header.epoch = readLittleEndian(packet + 3, 6);
    header.slot = static_cast<uint32_t>(readLittleEndian(packet + 9, 4));
    return validHeader(header);
}

void makeNonce(const uint8_t *wireHeader, uint8_t *nonce)
{
    memcpy(nonce, wireHeader + 3, 10);
    nonce[10] = wireHeader[0] & 3;
    nonce[11] = 0x02;
}

} // namespace

bool makeDataCell(const uint8_t *data, size_t size, uint8_t firstMessageStart, Cell &cell)
{
    if (size > kRtcmBytes || (size && !data) || !validOffset(size, firstMessageStart))
        return false;
    if (size)
        memmove(cell.bytes + 2, data, size);
    memset(cell.bytes + 2 + size, 0, kRtcmBytes - size);
    cell.bytes[0] = static_cast<uint8_t>(size);
    cell.bytes[1] = firstMessageStart;
    return true;
}

Cell makeParityCell(const Cell &first, const Cell &second)
{
    Cell parity;
    for (size_t i = 0; i < kCellBytes; ++i)
        parity.bytes[i] = first.bytes[i] ^ second.bytes[i];
    return parity;
}

bool seal(const Header &header, const Cell &cell, const uint8_t key[16], Crypto &crypto,
          uint8_t packet[kPacketBytes])
{
    if (!packet || !key || !validHeader(header) ||
        (header.position != Position::Parity && !validDataCell(cell)))
        return false;
    packet[0] = kVersion | static_cast<uint8_t>(header.position);
    writeLittleEndian(packet + 1, header.network, 2);
    writeLittleEndian(packet + 3, header.epoch, 6);
    writeLittleEndian(packet + 9, header.slot, 4);
    uint8_t nonce[12];
    makeNonce(packet, nonce);
    return crypto.seal(key, nonce, packet, kHeaderBytes, cell.bytes, kCellBytes,
                       packet + kHeaderBytes, packet + kHeaderBytes + kCellBytes);
}

bool open(const uint8_t *packet, size_t size, uint16_t network, const uint8_t key[16],
          Crypto &crypto, Header &header, Cell &cell)
{
    Header candidate;
    if (!key || !readHeader(packet, size, candidate) || candidate.network != network)
        return false;
    uint8_t nonce[12];
    makeNonce(packet, nonce);
    Cell plaintext;
    if (!crypto.open(key, nonce, packet, kHeaderBytes, packet + kHeaderBytes, kCellBytes,
                     packet + kHeaderBytes + kCellBytes, plaintext.bytes))
        return false;
    if (candidate.position != Position::Parity && !validDataCell(plaintext))
        return false;
    header = candidate;
    cell = plaintext;
    return true;
}

void SlotDecoder::begin(uint16_t network, uint64_t epoch, uint32_t slot)
{
    _expected = {network, epoch, slot, Position::First};
    _received = 0;
    _active = validHeader(_expected);
}

bool SlotDecoder::accept(const uint8_t *packet, size_t size, const uint8_t key[16], Crypto &crypto)
{
    Header header;
    if (!_active || !readHeader(packet, size, header) || header.network != _expected.network ||
        header.epoch != _expected.epoch || header.slot != _expected.slot)
        return false;
    const uint8_t position = static_cast<uint8_t>(header.position);
    const uint8_t bit = 1 << position;
    if ((_received & bit) || !open(packet, size, _expected.network, key, crypto, header, _cells[position]))
        return false;
    _received |= bit;
    return true;
}

uint8_t SlotDecoder::finish(Cell &first, Cell &second)
{
    if (!_active)
        return 0;
    _active = false;
    uint8_t dataMask = _received & 3;
    if ((_received & 4) && (dataMask == 1 || dataMask == 2))
    {
        const uint8_t present = dataMask == 1 ? 0 : 1;
        const uint8_t missing = 1 - present;
        _cells[missing] = makeParityCell(_cells[present], _cells[2]);
        if (validDataCell(_cells[missing]))
            dataMask = 3;
    }
    if (dataMask & 1)
        first = _cells[0];
    if (dataMask & 2)
        second = _cells[1];
    return dataMask;
}

} // namespace LongFrame
} // namespace SharedFhss
