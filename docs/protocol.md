# ChamberNode wire protocol

This is the reference for the serial protocol between the ChamberNode firmware and its host. It covers everything needed to write a third client. All results described here are simulated: the firmware runs in a Wokwi simulation, and nothing in this document is a measurement of physical hardware.

Sources of truth: `firmware/protocol/`, `firmware/hal/status.hpp`, `host/src/ChamberNode.Protocol/`, and the shared test vectors in `tests/vectors/`. The firmware and the host are tested against the same vector files.

## 1. Frame layout

A frame is a header, a payload and a CRC. All multi-byte fields are little-endian. The byte table describes the frame before COBS encoding.

| Offset | Size | Field | Notes |
|---|---|---|---|
| 0 | 1 | `seq` | Sequence number, chosen by the sender of a request. A response echoes it. |
| 1 | 1 | `cmd` | Command ID (section 4). |
| 2 | 2 | `len` | Payload length in bytes, u16 little-endian. At most 256. |
| 4 | `len` | `payload` | Command-specific. |
| 4 + `len` | 2 | `crc16` | u16 little-endian. Covers offsets 0 to 3 + `len` (header and payload). |

The decoded frame is 6 to 262 bytes long (`len` 0 to 256).

On the wire the whole decoded frame (CRC included) is COBS-encoded, and one `0x00` byte is appended as the frame delimiter:

```
[ COBS( seq | cmd | len | payload | crc16 ) ] [ 0x00 ]
```

COBS output never contains `0x00`, so every `0x00` on the wire is a delimiter. The delimiter is not part of the COBS body and is not included in the CRC.

### Worked example

Vector `ping_hello_seq16` in `tests/vectors/frames.json`: `seq` 16, `cmd` 0x01 (Ping), payload `68 65 6c 6c 6f` ("hello").

| Stage | Bytes |
|---|---|
| Header + payload | `10 01 05 00 68 65 6c 6c 6f` |
| CRC-16/CCITT-FALSE of those 9 bytes | `0xB69A`, stored little-endian as `9a b6` |
| Decoded frame (11 bytes) | `10 01 05 00 68 65 6c 6c 6f 9a b6` |
| COBS body (12 bytes) | `04 10 01 05 08 68 65 6c 6c 6f 9a b6` |
| On the wire (13 bytes) | `04 10 01 05 08 68 65 6c 6c 6f 9a b6 00` |

The decoded frame has one `0x00` byte (the high byte of `len`). COBS replaces it with a code byte: `04` means "3 data bytes, then an implied zero", and `08` means "7 data bytes, end of frame".

A second vector, `ping_empty` (`seq` 0, `cmd` 1, no payload), is `01 02 01 01 03 f0 b3 00` on the wire. Its decoded frame is `00 01 00 00 f0 b3`, with CRC `0xB3F0`.

## 2. CRC

The CRC is CRC-16/CCITT-FALSE. RevEng's catalogue lists the same parameters as CRC-16/IBM-3740.

| Parameter | Value |
|---|---|
| Width | 16 |
| Poly | 0x1021 |
| Init | 0xFFFF |
| RefIn | false |
| RefOut | false |
| XorOut | 0x0000 |
| Check value, ASCII `123456789` | **0x29B1** |

It covers `seq`, `cmd`, `len` and the payload, which is every decoded byte except the CRC itself. It is computed before COBS, so it does not cover COBS code bytes or the delimiter. The CRC of empty input is 0xFFFF (the init value). The CRC is stored low byte first.

The firmware computes it bit by bit with no lookup table. The host uses a 256-entry table. Both agree on `tests/vectors/crc16.json`, which includes the `123456789` check case.

## 3. COBS

The protocol uses Consistent Overhead Byte Stuffing (Cheshire and Baker, 1999) so that `0x00` can serve as a delimiter. Each block is a code byte `n` (1 to 255) followed by `n - 1` non-zero data bytes. After a block with code below `0xFF`, the decoder inserts a zero, unless that block ends the input. A block with code `0xFF` carries 254 data bytes and implies no zero. Empty input encodes to the single byte `0x01`.

### Canonical form

The encoder is canonical: when the input ends with a run of exactly 254 non-zero bytes, the encoding ends with that `0xFF` block. It does not append an empty `0x01` block after it. Vector `nonzero_254` (a 254-byte payload of non-zero bytes) exercises this.

The decoder rejects the following, and each rejection counts as a COBS error:

- an empty body;
- a `0x00` code byte;
- a `0x00` data byte inside a block;
- a block whose length runs past the end of the input (truncated);
- a decoded result longer than 262 bytes.

The decoder does accept the non-canonical form (a trailing `0x01` block after a 254-byte run). The decoder is lenient on this one point and the encoder is strict.

### Size limits

| Limit | Value | Definition |
|---|---|---|
| Max payload | 256 bytes | `kMaxPayload`, `FrameCodec.MaxPayload` |
| Max decoded frame | 262 bytes | 4 header + 256 payload + 2 CRC |
| Max COBS body | 264 bytes | `n + n / 254 + 1` with n = 262 |
| Max encoded frame | 265 bytes | COBS body + 1 delimiter (`kMaxEncodedFrame`) |
| Parser accumulation limit | 264 bytes | The parser stores the COBS body only, not the delimiter. |

A 256-byte payload is legal in a frame. `Ping` still limits its echo to 255 bytes (section 4), and a `Log` frame holds at most 255 text bytes (section 8).

## 4. Commands and payloads

Request payloads are listed per command. A response uses `cmd | 0x80` as its `cmd` (for example, the response to 0x02 is 0x82) and the `seq` of the request. **`payload[0]` of every response is the status** (section 5). The fields below start at response `payload[1]`.

| Cmd | Response cmd | Name | CLI command |
|---|---|---|---|
| 0x01 | 0x81 | Ping | `ping [text]` |
| 0x02 | 0x82 | ReadSensor | `read-sensor` |
| 0x03 | 0x83 | ReadFlashId | `read-flash-id` |
| 0x10 | 0x90 | FlashSelfTest | `flash-selftest` |
| 0x11 | 0x91 | SetI2cSpeed | `i2c-speed <hz>` |
| 0x12 | 0x92 | I2cRecover | `i2c-recover` |
| 0x4F | (none) | Log | `listen <ms>` prints these |

`0x40` to `0x4F` is reserved for unsolicited device-to-host frames. Only 0x4F is defined. Any other cmd, including a request that already has bit 7 set and a Log frame sent as a request, gets `UnknownCommand`.

A request whose payload length is wrong gets `BadLength` (a response with payload `[0x02]`), and nothing is executed.

### Ping (0x01)

| | Offset | Type | Field |
|---|---|---|---|
| Request | 0 | u8[0..255] | Bytes to echo. |
| Response | 0 | u8 | Status. |
| | 1 | u8[len - 1] | The request payload, unchanged. |

A request payload of 255 bytes echoes. A request of 256 bytes gets `BadLength`, because the echo would need 257 bytes.

### ReadSensor (0x02)

The request payload must be empty.

| Response offset | Size | Type | Field |
|---|---|---|---|
| 0 | 1 | u8 | Status |
| 1 | 4 | i32 LE | Temperature in centi-degrees Celsius (2508 is 25.08 C) |
| 5 | 4 | u32 LE | Pressure in Pa, Q24.8 fixed point (divide by 256) |
| 9 | 1 | u8 | Chip ID: 0x60 BME280, 0x58 BMP280 |

The response payload is 10 bytes. If the service fails, the response is the 2-byte `DeviceError` form (section 5) instead.

Example, vector `read_sensor_response` (`seq` 7, `cmd` 0x82): payload `00 cc 09 00 00 41 2d 89 01 60`. Temperature is 0x000009CC = 2508. Pressure is 0x01892D41 = 25767233, which is 100653.25390625 Pa exactly (about 100653.25 Pa). The chip ID is 0x60.

### ReadFlashId (0x03)

The request payload must be empty.

| Response offset | Size | Type | Field |
|---|---|---|---|
| 0 | 1 | u8 | Status |
| 1 | 3 | u8[3] | JEDEC ID (3 bytes) |

On failure the response is the 2-byte `DeviceError` form (section 5).

### FlashSelfTest (0x10)

The request payload must be empty. On success the response payload is the status byte alone (1 byte). On failure it is the 2-byte `DeviceError` form (section 5).

### SetI2cSpeed (0x11)

| | Offset | Type | Field |
|---|---|---|---|
| Request | 0 | u32 LE | I2C clock in Hz. Must be 100000 or 400000. |
| Response | 0 | u8 | Status |

The request payload must be exactly 4 bytes (`BadLength` otherwise). Any other frequency gets `InvalidArgument`. If the device layer fails, the response is the 2-byte `DeviceError` form (section 5).

### I2cRecover (0x12)

The request payload must be empty.

| Response offset | Size | Type | Field |
|---|---|---|---|
| 0 | 1 | u8 | Status |
| 1 | 1 | u8 | Number of clock pulses issued |

On failure the response is the 2-byte `DeviceError` form (section 5), without the pulse count.

## 5. Status codes

`payload[0]` of every response is one of these `ErrorCode` values.

| Value | Name | Meaning |
|---|---|---|
| 0x00 | Ok | The command ran. Any result fields follow. |
| 0x01 | UnknownCommand | The cmd is not a defined request. |
| 0x02 | BadLength | The request payload length is not valid for this command. |
| 0x03 | InvalidArgument | The payload was well-formed but a value is not allowed (SetI2cSpeed, frequency not 100000 or 400000). |
| 0x04 | DeviceError | The command reached the device layer and failed. The response is exactly 2 bytes: `[0x04, device status]`. |
| 0x05 | Busy | A deferred command was refused because another deferred job is still running, or the job queue was full. The command was not started. The response is a single byte. Busy replies are not cached (section 6, "Deferred commands"). |

Every non-Ok response other than `DeviceError` is a single byte.

The device status in `payload[1]` of a `DeviceError` is the firmware's `Status` enum (`firmware/hal/status.hpp`):

| Value | Name |
|---|---|
| 0 | Ok |
| 1 | Nack |
| 2 | Timeout |
| 3 | BusError |
| 4 | WrongDevice |
| 5 | InvalidArg |
| 6 | VerifyFailed |
| 7 | NotInitialized |

The names are the only definition in the code, with one addition for the I2C driver: an address NACK, a data-byte NACK (a short write) and, in the simulator, an address NACK that surfaces as an SDK timeout all map to `Nack` (`firmware/hal/rp2040/rp2040_i2c.cpp:45-58`; see `docs/simulation.md`). For example, the flash driver returns `WrongDevice` when the JEDEC ID is not recognised and `VerifyFailed` when a read-back differs from what was programmed.

The CLI exits with 0 on success, 1 when the device answered with a non-Ok status (including `Busy`, which prints `error: device busy (another command is still running); retry`), 2 on a timeout, link error or malformed response, and 64 for a usage error.

## 6. Retries and dedup

The host is stop-and-wait: one request is in flight at a time, and each request takes the next `seq` (incrementing, wrapping at 256). The first `seq` is random unless the CLI's `--seq` is given.

### Host behaviour

- The host sends the request and waits for a frame whose `seq` equals the request's `seq` and whose `cmd` equals the request's `cmd | 0x80`. The response must also have at least 1 payload byte.
- Every other frame is ignored: a stale response with another `seq`, a response with another `cmd`, and log frames (which are delivered to the log handler).
- If no match arrives within the timeout (default 500 ms), the host resends **the identical bytes** (same `seq`, so the same CRC). The default is 3 attempts in total, including the first.
- After the last attempt fails, the host reports a timeout.
- The host never retries on a non-Ok status. A status is an answer.

### Device behaviour

The dispatcher keeps one cache entry: the `seq` and request CRC of the last request it handled, the exact encoded response bytes it sent, and the time it cached them.

| Incoming request | What the device does |
|---|---|
| `seq` and CRC both equal the cached entry, and the entry is less than 2000 ms old | Replays the stored response bytes. Does not execute anything. Increments a duplicate counter. |
| Anything else (a new `seq`, the same `seq` with a different CRC, or a matching entry that is 2000 ms old or older) | Executes the command, encodes the response, and replaces the cache entry. |

The CRC covers `cmd`, `len` and the payload, so "same seq, different request" is not mistaken for a retry. Error responses (`BadLength`, `DeviceError` and the rest) are cached like any other. A request that was refused because the caller's output buffer was too small changes nothing: no execution, no cache update, no duplicate count.

Only the most recent request is remembered. Given requests A, B, A, the second A executes again. This is enough because the host never has two requests in flight.

### Why retries are idempotent

A retry is byte-identical to the original, so exactly one of these cases holds:

1. The request never arrived intact (lost or corrupted). The device never executed it, the parser dropped it, and the retry executes it once.
2. The request arrived and the response was lost or corrupted. The retry matches the cache and the device replays the stored response without re-running the command. A command with side effects, such as `FlashSelfTest`, runs once.

The cache is a single entry in the device's RAM. If the device resets between attempts, the entry is lost and the retry executes the command again.

### Consequences

- A replay returns the stored answer, not a fresh one. If a command failed the first time, a request with the same `seq`, the same command and the same payload (the CRC is compared) replays the failure.
- A replay is bounded in time. The device replays a cached response only if the duplicate (same `seq`, same request CRC) arrives less than `kDedupWindowMs` = 2000 ms after the response was cached; at exactly 2000 ms or later the request executes again. The window is a margin choice over the host's retry span (3 attempts x 500 ms by default = 1500 ms), not a datasheet value. The elapsed time uses unsigned arithmetic, so it stays correct across a wrap of the clock.
- Separate CLI invocations. `--seq n` sets only the first `seq` of one invocation, and each `+`-chained request takes the next `seq`. A `listen` command sends no request and consumes none (`Transport.ListenAsync`). Each invocation starts at a random `seq` (1 in 256 values). The window removes the stale replay for any invocation that starts 2 s or more after the previous one's response.
- Residual case. Two back-to-back invocations with an identical command and payload, the second starting less than 2 s after the first one's response was cached, pick the same random first `seq` with probability 1/256. The device then replays the first answer to the second invocation without executing the command. The host cannot tell, because the replay is byte-identical to a fresh answer. `--seq n` makes the same thing happen deterministically.

### Deferred commands

Four commands are slow because they touch the flash or the I2C bus, so the dispatcher hands them to a job instead of running them inline: `ReadFlashId` (0x03), `FlashSelfTest` (0x10), `SetI2cSpeed` (0x11) and `I2cRecover` (0x12). `Ping` and `ReadSensor` stay immediate and are still answered while a job is running. A malformed deferred request (`BadLength`, `InvalidArgument`) is still answered at once and starts no job.

- **One job at a time.** `handle` returns no reply when it starts a job. The reply is sent when the job completes, with the request's `seq` and `cmd | 0x80`.
- **A retry is dropped while the job runs.** If the host's timeout fires and it resends the same request (same `seq`, same CRC) while the job is still pending, the dispatcher ignores it. It does not start a second job, so a `FlashSelfTest` erases once. The single reply goes out when the job finishes.
- **`Busy`.** A different deferred request that arrives while a job is pending, or a job queue that refuses the submit, gets `Busy` (`[0x05]`) and nothing starts. `Busy` is not stored in the dedup cache, so the same request can be sent again once the device is free. A deferred reply is cached when the job completes, so a later duplicate of the completed request replays it like any other (section 6, Device behaviour).
- **Timeout.** A job that has not completed after `kDeferredTimeoutMs` = 1000 ms is answered with `DeviceError` and device status `Timeout`, and the job's late result is discarded: it is never sent as the answer to a newer request. The Timeout reply goes through the same path as any other reply (`poll()` encodes it with the common `finish`), so it is cached when it is sent: a duplicate of the timed-out request within 2000 ms replays the Timeout instead of starting a new job. The datasheet worst case for the self-test is 1 sector erase (400 ms) plus 2 page programs (2 x 3 ms) = 406 ms (*computed*, from W25Q32JV AC 9.6 p.64-65, the same source as `sim/chips/w25q/w25q_model.h`). 1000 ms leaves margin for a queued periodic sensor read and scheduling, and stays under the host's retry span of 3 x 500 ms = 1500 ms, so the host gets an answer before it gives up.
- **Margin on real silicon.** The self-test's datasheet worst case, the 400 ms erase maximum plus 2 x 3 ms of page-program maximum, leaves about 94 ms (500 - 406, *computed*) under the host's 500 ms attempt timeout, so on a real W25Q32JV the first attempt can time out and the host's retry is then dropped as above. The simulator's modelled erase is 45 ms (`W25Q_TSE_TYP_US`), so a simulated run does not exercise that case.

## 7. Parser error handling

The receiver is a byte-at-a-time state machine. It collects non-zero bytes until it sees `0x00`, then decodes the collected COBS body. The firmware parser (`cn::FrameParser`) and the host parser (`FrameParser`) behave the same way.

| Condition | Result |
|---|---|
| `0x00` with nothing collected | Ignored, not counted. This covers a leading or repeated delimiter. |
| COBS decode fails (including a decoded size over 262 bytes) | Frame dropped, `cobsErrors` counted. |
| Decoded frame shorter than 6 bytes, or `len` over 256, or `len` not equal to the decoded size minus 6 | Frame dropped, `lengthErrors` counted. The length is checked before the CRC. |
| CRC does not match | Frame dropped, `crcErrors` counted. |
| More than 264 non-zero bytes before a delimiter | `overflows` counted and the parser enters a discarding state: it ignores bytes until the next `0x00`, then resumes. |
| Valid frame | `framesOk` counted and the frame is delivered. |

There is no NAK: a corrupt frame is dropped, counted and never reported to the peer. The sender finds out only through its own timeout and retry (section 6).

The `0x00` delimiter is what resynchronises the stream. After a dropped frame the buffer is cleared and the next bytes start a new frame. After an overflow, everything up to the next `0x00` is discarded. If a delimiter is lost, two frames merge into one bad frame and are dropped together, and the stream is clean again after the next delimiter. A parser that starts in the middle of a frame treats the tail as one frame, which the COBS, length or CRC check rejects.

The firmware counters are `framesOk`, `cobsErrors`, `crcErrors`, `lengthErrors` and `overflows`. The host parser keeps the same five (`FramesOk`, `CobsErrors`, `CrcErrors`, `LengthErrors`, `Overflows`). The dispatcher separately counts duplicates served.

## 8. Log frames

`cmd` 0x4F, sent by the device without a request. It has no response and no response flag. The firmware rejects a Log frame received as a request with `UnknownCommand`.

| Payload offset | Type | Field |
|---|---|---|
| 0 | u8 | Level: 0 Info, 1 Warn, 2 Error |
| 1 | u8[0..255] | Text, bytes as given. The host decodes it as UTF-8. |

The text limit is 255 bytes (one level byte plus 255 text bytes makes the 256-byte maximum payload). Longer text is truncated to 255 bytes. The text has no terminator in the frame. A level other than 0 to 2 is printed by the CLI as `levelN`.

**Sequence number.** Log frames have their own counter, separate from request and response `seq` values (`firmware/app/main.cpp:49-51`). `logSeq` is a `u8` that starts at 0, increments once per Log frame sent and wraps at 256 (`main.cpp:60`). A response always echoes its request's `seq`, never `logSeq`. The host does not read the `seq` of a Log frame.

**Boot log.** After the I2C bus check and peripheral init, the firmware sends these Log frames before it starts serving requests (`firmware/app/main.cpp:104-117`, texts from `firmware/app/boot_log.cpp:43-80`). `NN` is the sensor chip ID in two upper-case hex digits and `XXXXXX` is the JEDEC ID as six upper-case hex digits. `<Status>` is a status name from section 5.

| When | Level | Text |
|---|---|---|
| SDA is low at start-up and recovery succeeded (sent first) | Warn (1) | `i2c recovered pulses=<n>` |
| SDA is low at start-up and recovery failed | Error (2) | `i2c recover error=<Status>` |
| Sensor init succeeded | Info (0) | `bme280 id=0xNN ok` |
| Sensor init failed | Error (2) | `bme280 error=<Status>` |
| Flash init succeeded | Info (0) | `w25q jedec=XXXXXX ok` |
| Flash init failed | Error (2) | `w25q error=<Status>` |

The I2C recovery line is sent only when SDA reads low after the pull-up settle (`main.cpp:70-81`). So a normal boot sends two frames, `logSeq` 0 and 1.

**Telling a log frame from a response.** The host checks `cmd == 0x4F`. A response always has bit 7 set and 0x4F does not, so the two cannot collide. The host raises a Log frame as soon as it parses it, even while waiting for a response, and a response is accepted only when both `seq` and `cmd | 0x80` match (section 6). A Log frame with an empty payload is ignored. In the CLI a log line prints as `[log/info] text`, `[log/warn] text` or `[log/error] text`.

## 9. The simulator link

Wokwi exposes the firmware's UART as an RFC 2217 TCP server. RFC 2217 builds on the telnet protocol (RFC 854). The host's default link is `--tcp localhost:4000` (`TcpRfc2217Link`); all of this is simulated.

- **IAC escaping.** `0xFF` is telnet's IAC byte. A data byte of `0xFF` is sent as `0xFF 0xFF`. The host doubles every `0xFF` it writes (`Rfc2217Codec.Escape`) and collapses `0xFF 0xFF` to one `0xFF` on read. Escaping is a telnet/RFC 2217 transport requirement; the ChamberNode framing has no IAC concept. It is needed on this link because `0xFF` can appear anywhere in a frame (it is the COBS code for a 254-byte run, and it can be a CRC or payload byte). A raw serial link carries frames unescaped, so a client for a plain UART must not add IAC escaping.
- **No negotiation.** The host sends no option negotiation (no WILL, WONT, DO or DONT) and no RFC 2217 control commands, and it never replies to any it receives. On the receive side it discards `IAC WILL/WONT/DO/DONT <option>`, `IAC SB ... IAC SE` sub-negotiations, and two-byte commands such as NOP, without passing them to the frame parser.
- **Split sequences.** The decoder keeps its state between TCP reads, so an `IAC` at the end of one read followed by `IAC` or an option byte at the start of the next is handled correctly.
- **A read of only negotiation bytes** produces no data, so the link reads again instead of reporting an empty read, which would mean "closed".
- **Where.** `host/src/ChamberNode.Protocol/Rfc2217Codec.cs` holds the codec and `TcpRfc2217Link.cs` applies it on write and read. The framing and the `Transport` sit above it and see only clean bytes. A connect that does not complete within 5 seconds fails with an IO error.

The same `Transport` runs over a `SerialPortLink` for `--serial PORT`. That class has no escaping. The source notes it has not been exercised on a real port, and this document makes no claim about it.
