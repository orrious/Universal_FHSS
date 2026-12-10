#include "LongFrameRadio.h"

namespace SharedFhss {
namespace LongFrame {

int16_t Radio::begin(int8_t power)
{
    ConfigFSK_t config;
    config.frequency = kFirstHz;
    config.bitRate = 125000;
    config.frequencyDeviation = 50000;
    config.receiverBandwidth = _sx1262 ? 312000 : 250000;
    config.power = power;
    config.preambleLength = 40;
    uint8_t sync[] = {0x53, 0x46, 0x48, 0x32};

    if (_sx1262)
    {
        int16_t rc = _sx1262->beginFSK(config);
        if (!rc) rc = _sx1262->setStandbyXOSC(true);
        if (!rc) rc = _sx1262->setDataShaping(RADIOLIB_SHAPING_0_5);
        if (!rc) rc = _sx1262->setEncoding(RADIOLIB_ENCODING_NRZ);
        if (!rc) rc = _sx1262->setSyncWord(sync, sizeof(sync));
        if (!rc) rc = _sx1262->setCRC(0);
        if (!rc) rc = _sx1262->variablePacketLengthMode(kPacketBytes);
        return rc;
    }

    int16_t rc = _sx1276->beginFSK(config);
    if (!rc) rc = _sx1276->setDataShaping(RADIOLIB_SHAPING_0_5);
    if (!rc) rc = _sx1276->setEncoding(RADIOLIB_ENCODING_NRZ);
    if (!rc) rc = _sx1276->setSyncWord(sync, sizeof(sync));
    if (!rc) rc = _sx1276->setCRC(false);
    if (!rc) rc = _sx1276->variablePacketLengthMode();
    // RadioLib's mode setter caps the payload at one FIFO. We stream it.
    if (!rc) rc = _module.SPIsetRegValue(RADIOLIB_SX127X_REG_PAYLOAD_LENGTH_FSK, kPacketBytes);
    return rc;
}

int16_t Radio::standby()
{
    return _sx1262 ? _sx1262->standby() : _sx1276->standby();
}

int16_t Radio::tune(uint32_t hz)
{
    return _sx1262 ? _sx1262->setFrequency(hz) : _sx1276->setFrequency(hz);
}

int16_t Radio::startReceive()
{
    _offset = 0;
    _rxLength = 0;
    if (_sx1262)
        return _sx1262->startReceive();
    int16_t rc = _sx1276->startReceive();
    if (!rc) rc = _module.SPIsetRegValue(RADIOLIB_SX127X_REG_DIO_MAPPING_1, 0, 7, 4);
    if (!rc) _sx1276->setFifoThreshold(31);
    return rc;
}

int16_t Radio::pollReceive(uint8_t packet[kPacketBytes])
{
    if (_sx1262)
    {
        if (!(_sx1262->getIrqFlags() & RADIOLIB_SX126X_IRQ_RX_DONE))
            return 0;
        if (_sx1262->getPacketLength() != kPacketBytes)
            return RADIOLIB_ERR_PACKET_TOO_LONG;
        int16_t rc = _sx1262->readData(packet, kPacketBytes);
        return rc ? rc : 1;
    }

    uint8_t flags = _module.SPIreadRegister(RADIOLIB_SX127X_REG_IRQ_FLAGS_2);
    if (flags & RADIOLIB_SX127X_FLAG_FIFO_OVERRUN)
        return RADIOLIB_ERR_UNKNOWN;
    if ((flags & RADIOLIB_SX127X_FLAG_FIFO_LEVEL) && _offset + 32 <= kPacketBytes + 1)
    {
        if (_offset == 0)
        {
            _rxLength = _module.SPIreadRegister(RADIOLIB_SX127X_REG_FIFO);
            _module.SPIreadRegisterBurst(RADIOLIB_SX127X_REG_FIFO, 31, packet);
        }
        else
            _module.SPIreadRegisterBurst(RADIOLIB_SX127X_REG_FIFO, 32, packet + _offset - 1);
        _offset += 32;
    }
    if (!(flags & RADIOLIB_SX127X_FLAG_PAYLOAD_READY))
        return 0;
    while (_offset <= kPacketBytes &&
           !(_module.SPIreadRegister(RADIOLIB_SX127X_REG_IRQ_FLAGS_2) & RADIOLIB_SX127X_FLAG_FIFO_EMPTY))
    {
        const uint8_t byte = _module.SPIreadRegister(RADIOLIB_SX127X_REG_FIFO);
        if (_offset)
            packet[_offset - 1] = byte;
        else
            _rxLength = byte;
        ++_offset;
    }
    return _rxLength == kPacketBytes && _offset == kPacketBytes + 1 ? 1 : RADIOLIB_ERR_RX_TIMEOUT;
}

int16_t Radio::stageTransmit(const uint8_t packet[kPacketBytes])
{
    RadioModeConfig_t config{};
    config.transmit.data = packet;
    config.transmit.len = kPacketBytes;
    if (_sx1262)
        return _sx1262->stageMode(RADIOLIB_RADIO_MODE_TX, &config);

    int16_t rc = _sx1276->stageMode(RADIOLIB_RADIO_MODE_TX, &config);
    if (rc) return rc;
    // RadioLib stages the length and 30 data bytes for a long packet.
    constexpr size_t staged = RADIOLIB_SX127X_FIFO_THRESH - 1;
    constexpr size_t preload = 63 - staged;
    _module.SPIwriteRegisterBurst(RADIOLIB_SX127X_REG_FIFO, packet + staged, preload);
    _sx1276->setFifoThreshold(31);
    _tx = packet;
    _offset = staged + preload;
    return RADIOLIB_ERR_NONE;
}

int16_t Radio::launchTransmit()
{
    return _sx1262 ? _sx1262->launchMode() : _sx1276->launchMode();
}

int16_t Radio::pollTransmit()
{
    if (_sx1262)
        return (_sx1262->getIrqFlags() & RADIOLIB_SX126X_IRQ_TX_DONE) ? 1 : 0;
    const uint8_t flags = _module.SPIreadRegister(RADIOLIB_SX127X_REG_IRQ_FLAGS_2);
    if (flags & RADIOLIB_SX127X_FLAG_PACKET_SENT)
        return _offset == kPacketBytes ? 1 : RADIOLIB_ERR_TX_TIMEOUT;
    if (_offset < kPacketBytes)
    {
        if (flags & RADIOLIB_SX127X_FLAG_FIFO_EMPTY)
            return RADIOLIB_ERR_TX_TIMEOUT;
        if (!(flags & RADIOLIB_SX127X_FLAG_FIFO_LEVEL))
        {
            const size_t remaining = kPacketBytes - _offset;
            const size_t count = remaining < 32 ? remaining : 32;
            _module.SPIwriteRegisterBurst(RADIOLIB_SX127X_REG_FIFO, _tx + _offset, count);
            _offset += count;
        }
    }
    return 0;
}

} // namespace LongFrame
} // namespace SharedFhss
