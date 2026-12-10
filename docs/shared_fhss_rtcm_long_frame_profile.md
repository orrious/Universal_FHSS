# Universal FHSS protocol for RTCM broadcast

Universal FHSS carries RTCM3 corrections from one Base to one or more receive-only Rovers on SX1262 and SX1276 radios. It uses packet-level frequency hopping and Gaussian FSK (GFSK) in the US 902–928 MHz band. Both radios use the same long-frame wire format. RTK Everywhere exposes the profile under **Radios → LoRa → Universal FHSS**. The standalone ESP32 LoRaSerial bench target also implements this profile on SX1276. Torch FHSS and legacy LoRaSerial use separate wire protocols.

The scheduled payload ceiling is **4,480 RTCM bytes/s** before losses and queueing. The engineering targets are **at least 2,500 complete RTCM bytes/s at the Rover** under sustained load and no sustained backlog in representative tests with 2,000-byte one-second bursts. Low-power bench tests demonstrated interoperable RTCM transfer in both chip directions. The **1 W analysis** below establishes the schedule and power conditions for the US FCC frequency-hopping rules. Authorizing a finished 1 W device requires measurements and review of its equipment authorization.

## Radio settings

| Setting | Value |
| --- | --- |
| Modulation | Binary GFSK at 125,000 bit/s, Gaussian shaping BT = 0.5, peak deviation ±50 kHz |
| RX filter settings | SX1276: 250 kHz as specified for its single-sided filter. SX1262: 312.0 kHz as specified for its double-sided filter. |
| RF frame | 40-bit alternating preamble, four sync bytes `53 46 48 32`, one variable-length byte `FF`, then 255 protocol bytes |
| Bit encoding | MSB first, NRZ, with whitening, hardware address filtering, and hardware CRC disabled |
| Radio selection | The board profile declares the radio family and wiring. Startup initializes and probes the declared radio via RadioLib before the link can transmit. |

RX filter settings specify the receivers. The transmitted 20 dB channel bandwidth is a separate RF measurement. The SX1262 uses its internal packet buffer. The driver stages the packet before launch and uses oscillator standby between transfers. The SX1276 uses variable-length FSK packet mode and streams the packet through its 64-byte FIFO. On receive, DIO0 timestamps packet completion and DIO1 signals FIFO threshold changes. On transmit, the driver preloads the FIFO and polls the threshold to refill it. With a threshold of 31 and a bit rate of 125 kb/s, 32 bytes represent 2.048 ms. FIFO service must complete before overrun or underrun. Hopping occurs between slots through the host's frequency control. [RadioLib 8 transport implementation](../src/UniversalFhss/LongFrameRadio.cpp) · [Semtech SX1276 data sheet](https://cdn.sparkfun.com/assets/7/7/3/2/2/SX1276_Datasheet.pdf) · [Semtech SX1261/SX1262 data sheet](https://cdn.sparkfun.com/assets/6/b/5/1/4/SX1262_datasheet.pdf)

## Hop sequence and timing

- The channel index is 0–49. Its carrier is `902,250,000 + 500,000 × channel` Hz, giving centers from 902.250 to 926.750 MHz.
- Set the initial permutation to the channel indices in ascending order. Seed a 32-bit unsigned state with `0x9E3779B9 XOR (networkID × 0x85EBCA6B)`, taking the product modulo 2³². Replace a zero seed with one. For each index `i` from 49 down to 1, update the state with `x ^= x << 13; x ^= x >> 17; x ^= x << 5` using 32-bit unsigned arithmetic. Swap entries `i` and `x mod (i + 1)`. Slot `s` uses permutation entry `s mod 50`. For network ID `0x1234`, the first ten channels are `21, 12, 34, 13, 48, 46, 10, 6, 45, 4`. Channel 0 occurs at index 14. [Schedule implementation](../src/UniversalFhss/SharedFhss.cpp)
- A slot lasts 100 ms. The same channel recurs every 50 slots, or 5 s on the nominal clock. Each active Base schedules the same three packet opportunities on every visited frequency, including when its queue is empty. Empty data cells preserve the schedule through pauses in RTCM input. Rovers send no RF acknowledgments or other Universal FHSS packets.

| Packet | Scheduled start | End of reserved RF window |
| --- | ---: | ---: |
| Data 0 | 10 ms | 28 ms |
| Data 1 | 30 ms | 48 ms |
| Parity | 50 ms | 68 ms |

A full frame contains 265 bytes on air and takes 16.960 ms to serialize at the nominal bit rate. Each RF window reserves 18 ms, leaving 1.040 ms for launch latency, RF ramp-up and ramp-down, and timing tolerances. The two inter-packet guards are 2 ms each. The workers use the Base's local monotonic clock and stop transmitting when the slot index would exceed 32 bits. On entering transmit operation, the RTK Everywhere worker and standalone LoRaSerial Base both wait at least 20 s on that clock before launching packets. A full 20 s of actual RF silence lets earlier emissions age out before a schedule restart.

## Wire format

Each packet is 255 bytes. The header is cleartext and authenticated as AES-GCM associated data. Multibyte integers use little-endian encoding.

| Byte offset | Length | Field |
| ---: | ---: | --- |
| 0 | 1 | `0x20 OR position`. Position 0 is Data 0, 1 is Data 1, and 2 is Parity. |
| 1 | 2 | Nonzero network ID |
| 3 | 6 | Nonzero Base epoch |
| 9 | 4 | Slot number |
| 13 | 226 | Encrypted cell |
| 239 | 16 | AES-128-GCM authentication tag |

The 12-byte GCM nonce is the six on-wire epoch bytes, the four on-wire slot bytes, the one-byte position, and `0x02`, in that order. Use a distinct traffic key for each transmitting Base and provision the same key and network ID on its Rovers. The Base persists a new monotonic epoch before it can transmit. Rotate the key before transmitting if persistent epoch state was erased, rolled back, or otherwise lost. A transmitter must never reuse a nonce with the same key. [Wire codec](../src/UniversalFhss/LongFrame.cpp) · [AES-GCM test vector](../tests/test_long_frame.cpp)

A plaintext data cell contains a one-byte count (0–224), a one-byte offset to the first RTCM frame start within its data (`FF` if none), and a 224-byte stream area. Bytes after the count are zero-padded in the stream area. A frame may span cells and slots. The plaintext parity cell is the bytewise XOR of the two 226-byte plaintext data cells, including their count and offset bytes. Each of the three cells is encrypted and authenticated independently.

Two authenticated cells in the same slot and epoch suffice to reconstruct both data cells. With only one authenticated data cell, the Rover can still use its bytes where it can establish continuity or find a marked start. A missing fragment clears partial RTCM state and parsing resumes at the next marked frame start. Only complete RTCM3 frames with a valid CRC24Q are delivered. The Base drops a queued frame older than 1 s if its transmission has yet to start. Queue overflow and RF loss can reduce delivery below the scheduled payload ceiling. [Slot decoder](../src/UniversalFhss/LongFrame.cpp)

## Acquisition and provisioning

An unsynchronized Rover listens on channel 0 at 902.250 MHz. With a Base already transmitting and a clean link, it has one acquisition opportunity per 5 s hop cycle. Any of the three authenticated positions can establish the slot phase. The Rover estimates the slot origin from the packet-completion timestamp, nominal frame duration, scheduled position offset, and slot number, then retunes according to that phase. It refines the estimate when it accepts packets and returns to channel 0 after roughly 600 ms without an accepted packet.

Current firmware provisions the network ID and traffic key manually and tracks acquisition freshness in RAM. The decoder rejects duplicate positions within a slot. On reacquisition the worker requires a greater epoch or, within the same epoch, a greater slot than the last accepted one. A Rover reboot resets that history. A recorded sequence with acceptable counters can therefore be replayed to a listening Rover, especially after reboot. An authenticated training exchange with a fresh challenge remains a proposed extension. The implemented RF schedule includes no join, training, or acknowledgment traffic.

## US FCC design basis for 1 W conducted power

Universal FHSS uses the **902–928 MHz frequency-hopping provisions of 47 CFR § 15.247(a)(1) and (b)(2)**. At least 50 hopping channels are required for the 1 W (30 dBm) peak conducted power limit. With 25–49 eligible channels the limit is 0.25 W. Conducted power is measured at the defined RF output reference point of the complete transmitter, including its PA. A module rating or transceiver register is insufficient evidence of the measured peak. [47 CFR § 15.247(a)(1), (b)(2)](https://www.ecfr.gov/current/title-47/section-15.247)

| Measured 20 dB channel bandwidth | FCC minimum hopping channels for that bandwidth | FCC maximum occupancy per frequency | Universal FHSS design |
| --- | ---: | --- | --- |
| Below 250 kHz | 50 | 400 ms within 20 s | 50 channels. Conservative bound of **270 ms** within 20 s. |
| 250 kHz through 500 kHz, inclusive | 25, or 50 to use the 1 W limit | 400 ms within 10 s | 50 channels. Conservative bound of **162 ms** within 10 s. |
| Above 500 kHz | Outside the permitted hopping channel bandwidth | — | Requires a waveform change for this profile. |

The 500 kHz spacing meets the minimum separation of the greater of 25 kHz and the measured 20 dB hopping channel bandwidth, provided the measured bandwidth is at most 500 kHz and the channel separation meets that requirement in test. The bandwidth measurement determines the applicable occupancy row. Neither the 125 kb/s bit rate nor either chip's RX filter setting selects the row. [47 CFR § 15.247(a)(1), (a)(1)(i)](https://www.ecfr.gov/current/title-47/section-15.247)

**Airtime calculation.** The three reserved windows total 54 ms per channel visit. At the nominal 5 s recurrence, a rolling 20 s window can intersect at most five visits and a rolling 10 s window at most three. Charging all intersecting visits in full gives `5 × 54 = 270 ms` and `3 × 54 = 162 ms`. Counting reserved time inside the windows exactly, an uninterrupted periodic schedule has bounds of `4 × 54 = 216 ms` and `2 × 54 = 108 ms` because the windows span whole 5 s cycles. The conservative figures allow for partial visits at the interval edges and apply only while emissions stay within the reserved windows and the visit-count bounds hold. Occupancy counts the transmitter's actual RF emissions, including relevant PA transients. This calculation applies per transmitting radio. [47 CFR § 15.247(a)(1)(i)](https://www.ecfr.gov/current/title-47/section-15.247)

**Frequency use and synchronization.** Each complete cycle schedules one visit to every channel in pseudorandom order. Padding keeps the Base hopping when corrections arrive in bursts. Rovers acquire and track the Base's frequency sequence. The final implementation must demonstrate the required match between the receiver input bandwidth and the corresponding transmitter hopping channel bandwidth, equal usage on average, and channel distribution under short bursts and continuous traffic. Check for channel bias under repeated startup, interruptions, or skipped packets. This profile uses one transmitting Base. Independent Bases can collide if they use the same frequency at the same time. [47 CFR § 15.247(a)(1), (g), (h)](https://www.ecfr.gov/current/title-47/section-15.247)

**Antenna gain.** The 30 dBm ceiling applies with transmitting antenna directional gain up to 6 dBi, subject to the equipment grant. Above 6 dBi, reduce the conducted limit by the excess gain dB-for-dB. For example, a 9 dBi antenna reduces the limit to 27 dBm, approximately 0.50 W. The fixed point-to-point exceptions in § 15.247(c)(1) apply to other frequency bands. [47 CFR § 15.247(b)(4), (c)](https://www.ecfr.gov/current/title-47/section-15.247)

### Evidence needed for a 1 W compliance claim

- **RF timing.** Current transmit workers use software deadlines, a standby command and, on RTK Everywhere boards with a configured PA context pin, a GPIO transition away from transmit. They do not independently verify that emissions stopped by the 18 ms window boundary. Measure actual occupancy, including ramping, at the maximum intended conducted power with continuous input, bursts, restarts, role or mode changes, and injected TX/FIFO/SPI timing faults. Confirm that reset and fault behavior preserve the bounds. Verify that an implementation with every node built from a 1 W-capable radio leaves the Rovers silent in Universal FHSS mode.
- **Spectrum and power.** For each final SX1262 or SX1276 radio, PA, filter and host configuration, measure peak conducted power, 20 dB hopping-channel bandwidth, channel separation, channel count, band-edge and out-of-band emissions, and radiated spurious emissions. Under the peak conducted power route, § 15.247(d) compares any 100 kHz outside 902–928 MHz against the highest-power 100 kHz of the desired in-band signal and requires at least 20 dB attenuation. The attenuation requirement stops at the § 15.209(a) general limits. Radiated emissions in restricted bands must meet those limits. Use the measurement procedure adopted by § 15.31(a)(3), ANSI C63.10-2020, and applicable FCC guidance. [47 CFR § 15.247(d)](https://www.ecfr.gov/current/title-47/section-15.247) · [§ 15.205](https://www.ecfr.gov/current/title-47/section-15.205) · [§ 15.209](https://www.ecfr.gov/current/title-47/section-15.209) · [§ 15.31](https://www.ecfr.gov/current/title-47/section-15.31)
- **Equipment authorization.** Check the exact FCC ID and grant conditions for the intended firmware, waveform, hopping behavior, antenna, host, and installation. Where relying on a module grant, confirm that it covers this operation and that integration follows the grant conditions, including applicable RF exposure requirements. An existing grant for a module or different operating mode does not establish coverage for Universal FHSS. Determine the required authorization or change filing for the final product before claiming compliance or marketing it. [47 CFR § 15.201](https://www.ecfr.gov/current/title-47/section-15.201) · [§ 15.203](https://www.ecfr.gov/current/title-47/section-15.203) · [§ 15.204](https://www.ecfr.gov/current/title-47/section-15.204) · [§ 15.212](https://www.ecfr.gov/current/title-47/section-15.212) · [§ 2.1043](https://www.ecfr.gov/current/title-47/section-2.1043)

The available bench results establish interoperability at low power. The measurements and authorization needed to substantiate compliance at 1 W remain open.

## Capacity and validation

Two 224-byte data cells per 100 ms sustain a scheduled maximum of 4,480 RTCM bytes/s. A stream offering 2,500 bytes/s uses about 56% of that capacity before losses. Single-packet loss within a slot is recoverable when the remaining two cells authenticate. A fade can erase all three packets in a slot because they share one frequency. Losing one whole slot in five leaves 3,584 bytes/s of available cell payload before discarding partial RTCM frames.

An earlier six-second low-power bridge run recorded 24,900 bytes of complete synthetic RTCM3 received, or 4,150 bytes/s during that run. It used a fixed diagnostic hop order and performed encryption, authentication, parity recovery, and RTCM validation on the host.

Low-power bench tests using the network-derived hop order passed with the standalone ESP32 LoRaSerial firmware on a LilyGO T3 v1.6.1 (SX1276) and a LilyGO SX1262 USB bridge. The T3 delivered 43 byte-exact synthetic RTCM3 frames when receiving and the bridge recovered 26 when the T3 was the Base. The fixtures included complete 1,029-byte RTCM3 frames in both directions. The bridge served as an instrumented peer for these runs.

The delivered-throughput target still needs a sustained capture and replay of the intended GNSS correction stream, with complete-frame goodput, correction age, queue depth, RTK fix rate, and range measured on the intended firmware and radio configurations. The FCC measurements are separate from these functional tests.

## Firmware references

The GitHub source for this library contains the codec, schedule, RadioLib
transport, and host vectors. In the RTK Everywhere development tree,
`Firmware/RTK_Everywhere/src/SharedFhss/README.md` covers setup,
`Firmware/RTK_Everywhere/LocalSharedFhssRadio.cpp` implements the timing
worker, and `Firmware/Tools/FhssLongFrameBench/` contains the bench bridge
and replay fixture.
