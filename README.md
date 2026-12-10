# Universal FHSS

Universal FHSS is a shared packet codec, frequency schedule, and RadioLib
transport for RTCM3 broadcast using SX1262 and SX1276 radios. The long-frame
profile is used by the RTK Everywhere and standalone LoRaSerial development
targets.

It was designed for RTCM broadcast: one Base sends corrections, and multiple
Rovers listen. The current Universal FHSS wire format has no Rover-to-Base
packets, so it has no ACKs, retries, or bidirectional data path.

[Full protocol specification and 1 W FCC design analysis](docs/shared_fhss_rtcm_long_frame_profile.md)

## Use the library

- **Arduino.** Install the source ZIP as an Arduino library or pass this
  checkout to `arduino-cli compile --library`. Install RadioLib 8.x for
  the radio transport. Include `<UniversalFhss.h>` for the codec and schedule
  and `<UniversalFhssRadioLib.h>` for the transport. The HopSequence example
  prints the channel frequencies without transmitting.
- **Host C++.** Link the CMake target `UniversalFhss` for the portable codec
  and schedule. Set `BUILD_TESTING=OFF` to build the library without the
  OpenSSL test dependency.
- **Firmware integration.** Supply an AES-128-GCM implementation through
  `SharedFhss::Crypto`. The application owns the clock, packet deadlines,
  radio interrupts and board wiring, RTCM3 framing, and key and epoch storage.
  Service the SX1276 FIFO during packets. Both ends must use the same
  nonzero network ID and traffic key.

## Long-frame profile

- **Radio:** 125 kb/s binary GFSK, BT 0.5, ±50 kHz deviation, 40-bit preamble,
  sync `53 46 48 32`, and a variable-length 255-byte payload with radio
  whitening and CRC disabled. The SX1262 uses its internal packet buffer.
  The SX1276 streams through its 64-byte FIFO.
- **Schedule:** 50 channels from 902.250 MHz through 926.750 MHz, spaced
  500 kHz apart. A network-ID-derived permutation visits each channel once in
  50 slots. A slot is 100 ms. Data 0, Data 1, and Parity have scheduled
  offsets of 10, 30, and 50 ms.
- **Wire format:** 13 authenticated header bytes, 226 encrypted cell bytes,
  and a 16-byte GCM tag. The header consists of `0x20 | position`, the
  16-bit network ID, the 48-bit Base epoch, and the 32-bit slot. Multibyte
  fields are little-endian. The nonce is the six epoch bytes, four slot
  bytes, one position byte, and `0x02`.
- **Payload:** Each data cell holds a count, the first RTCM message start
  offset (`0xFF` if absent), and 224 stream bytes padded with zeros. Parity is
  the XOR of both plaintext data cells. Two authentic cells can recover
  both data cells. The scheduled ceiling is 4,480 RTCM bytes/s.
- **Keys:** Provision the key manually and use a unique key for each Base.
  Persist a fresh epoch before transmitting under a key. Rotate that key if
  epoch state is lost or restored from backup. Applications own replay
  freshness across Rover reboots.

The application and finished RF chain are responsible for regulatory
compliance. RF measurements and equipment authorization must cover the actual
radio, power, antenna, and operating mode before claiming compliance at 1 W.
[US frequency-hopping requirements](https://www.ecfr.gov/current/title-47/section-15.247)

## Host tests

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

The host tests cover deterministic hopping, the AES-GCM wire vector,
authentication failures, and single-cell-loss recovery. The RadioLib
transport is built through Arduino.

## License

MIT. Code was extracted from the SparkFun RTK Everywhere and LoRaSerial
development trees. See [LICENSE](LICENSE).
