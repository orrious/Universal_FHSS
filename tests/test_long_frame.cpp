#include <UniversalFhss.h>

#include <openssl/evp.h>
#include <cassert>
#include <cstring>
#include <memory>

namespace LongFrame = SharedFhss::LongFrame;
using CipherContext = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;

class OpenSslGcm final : public SharedFhss::Crypto {
  public:
    bool seal(const uint8_t key[16], const uint8_t nonce[12], const uint8_t *aad, size_t aadLen,
              const uint8_t *plain, size_t length, uint8_t *cipher, uint8_t tag[16]) override
    {
        CipherContext ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
        int written, finalLength;
        return ctx && EVP_EncryptInit_ex(ctx.get(), EVP_aes_128_gcm(), nullptr, key, nonce) &&
               EVP_EncryptUpdate(ctx.get(), nullptr, &written, aad, aadLen) &&
               EVP_EncryptUpdate(ctx.get(), cipher, &written, plain, length) &&
               EVP_EncryptFinal_ex(ctx.get(), cipher + written, &finalLength) &&
               EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, 16, tag);
    }

    bool open(const uint8_t key[16], const uint8_t nonce[12], const uint8_t *aad, size_t aadLen,
              const uint8_t *cipher, size_t length, const uint8_t tag[16], uint8_t *plain) override
    {
        CipherContext ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
        int written, finalLength;
        return ctx && EVP_DecryptInit_ex(ctx.get(), EVP_aes_128_gcm(), nullptr, key, nonce) &&
               EVP_DecryptUpdate(ctx.get(), nullptr, &written, aad, aadLen) &&
               EVP_DecryptUpdate(ctx.get(), plain, &written, cipher, length) &&
               EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, 16, const_cast<uint8_t *>(tag)) &&
               EVP_DecryptFinal_ex(ctx.get(), plain + written, &finalLength) == 1;
    }
};

int main()
{
    OpenSslGcm crypto;
    const uint8_t key[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    LongFrame::Header header{0x1234, UINT64_C(0x010203040506), 0x01020304, LongFrame::Position::First};
    LongFrame::Cell cells[3]{};
    const uint8_t vectorInput[] = {12, 13, 211, 15, 16};
    uint8_t packets[3][LongFrame::kPacketBytes]{};

    // Independently generated AES-GCM wire vector.
    const uint8_t expectedHeader[] = {0x20, 0x34, 0x12, 6, 5, 4, 3, 2, 1, 4, 3, 2, 1};
    const uint8_t expectedCipherPrefix[] = {0xed, 0xf5, 0xc9, 0x22, 0x16, 0xb6, 0xa9, 0x8d,
                                            0xa6, 0xf4, 0x75, 0x4f, 0xa0, 0x36, 0x01, 0x7f};
    const uint8_t expectedTag[] = {0xfe, 0x22, 0x28, 0x75, 0xf2, 0x5f, 0xd1, 0x46,
                                   0xe3, 0xe6, 0xb7, 0xe7, 0x01, 0xe1, 0xe2, 0xe8};
    assert(LongFrame::makeDataCell(vectorInput, sizeof(vectorInput), 2, cells[0]));
    assert(LongFrame::seal(header, cells[0], key, crypto, packets[0]));
    assert(!std::memcmp(packets[0], expectedHeader, sizeof(expectedHeader)));
    assert(!std::memcmp(packets[0] + LongFrame::kHeaderBytes, expectedCipherPrefix, sizeof(expectedCipherPrefix)));
    assert(!std::memcmp(packets[0] + LongFrame::kPacketBytes - sizeof(expectedTag), expectedTag, sizeof(expectedTag)));

    // A valid RTCM3 frame split across two data cells.
    const uint8_t rtcm[] = {0xd3, 0, 0, 0x47, 0xea, 0x4b};
    ++header.slot;
    assert(LongFrame::makeDataCell(rtcm, 3, 0, cells[0]));
    assert(LongFrame::makeDataCell(rtcm + 3, 3, LongFrame::kNoMessageStart, cells[1]));
    cells[2] = LongFrame::makeParityCell(cells[0], cells[1]);
    for (int i = 0; i < 3; ++i)
    {
        header.position = static_cast<LongFrame::Position>(i);
        assert(LongFrame::seal(header, cells[i], key, crypto, packets[i]));
    }
    for (int missing = 0; missing < 3; ++missing)
    {
        LongFrame::SlotDecoder slot;
        slot.begin(header.network, header.epoch, header.slot);
        for (int i = 2; i >= 0; --i)
            if (i != missing)
            {
                assert(slot.accept(packets[i], sizeof(packets[i]), key, crypto));
                assert(!slot.accept(packets[i], sizeof(packets[i]), key, crypto));
            }
        LongFrame::Cell data[2]{};
        assert(slot.finish(data[0], data[1]) == 3);
        assert(data[0].count() == 3 && data[0].firstMessageStart() == 0);
        assert(data[1].count() == 3 && data[1].firstMessageStart() == LongFrame::kNoMessageStart);
        assert(!std::memcmp(data[0].rtcm(), rtcm, 3));
        assert(!std::memcmp(data[1].rtcm(), rtcm + 3, 3));
    }

    LongFrame::SlotDecoder slot;
    slot.begin(header.network, header.epoch, header.slot + 1);
    assert(!slot.accept(packets[0], sizeof(packets[0]), key, crypto));
    slot.begin(header.network, header.epoch, header.slot);
    const size_t tamperOffsets[] = {0, LongFrame::kHeaderBytes, LongFrame::kPacketBytes - 1};
    for (size_t offset : tamperOffsets)
    {
        packets[0][offset] ^= 0x80;
        assert(!slot.accept(packets[0], sizeof(packets[0]), key, crypto));
        packets[0][offset] ^= 0x80;
    }
    assert(slot.accept(packets[1], sizeof(packets[1]), key, crypto));
    LongFrame::Cell first{}, second{};
    assert(slot.finish(first, second) == 2);
    assert(first.count() == 0 && second.count() == 3);
}
