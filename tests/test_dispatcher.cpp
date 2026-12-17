#include <gtest/gtest.h>

#include <vector>

#include "fakes/fake_clock.hpp"
#include "fakes/fake_device_services.hpp"
#include "protocol/commands.hpp"
#include "protocol/dispatcher.hpp"
#include "protocol/frame_parser.hpp"
#include "vector_loader.hpp"

namespace {

using Bytes = std::vector<uint8_t>;

struct Parsed {
  cn::Frame frame;
  uint16_t crc = 0;
};

Parsed parseWire(const Bytes& wire) {
  cn::FrameParser p;
  bool got = false;
  for (uint8_t b : wire) got = p.push(b) || got;
  EXPECT_TRUE(got);
  return {p.frame(), p.frameCrc()};
}

// Builds a request as the host would send it and returns what the parser hands
// the dispatcher (frame + received CRC).
Parsed makeRequest(uint8_t seq, uint8_t cmd, const Bytes& payload = {}) {
  cn::Frame f;
  f.seq = seq;
  f.cmd = cmd;
  f.len = static_cast<uint16_t>(payload.size());
  for (size_t i = 0; i < payload.size(); ++i) f.payload[i] = payload[i];
  Bytes wire(cn::kMaxEncodedFrame);
  wire.resize(cn::encodeFrame(f, cn::MutableByteSpan(wire.data(), wire.size())));
  return parseWire(wire);
}

struct Reply {
  Bytes wire;
  cn::Frame frame;
  Bytes payload() const { return Bytes(frame.payload.begin(), frame.payload.begin() + frame.len); }
};

Reply send(cn::Dispatcher& d, const Parsed& req) {
  Bytes out(cn::kMaxEncodedFrame);
  const size_t n = d.handle(req.frame, req.crc, cn::MutableByteSpan(out.data(), out.size()));
  EXPECT_GT(n, 0u);
  out.resize(n);
  return {out, parseWire(out).frame};
}

Reply call(cn::Dispatcher& d, uint8_t seq, cn::Cmd cmd, const Bytes& payload = {}) {
  return send(d, makeRequest(seq, static_cast<uint8_t>(cmd), payload));
}

}  // namespace

TEST(Dispatcher, PingEchoes) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  const Reply r = call(d, 5, cn::Cmd::Ping, {'h', 'i'});
  EXPECT_EQ(r.frame.seq, 5);
  EXPECT_EQ(r.frame.cmd, 0x81);
  EXPECT_EQ(r.payload(), (Bytes{0x00, 'h', 'i'}));
}

TEST(Dispatcher, Ping255EchoesAnd256IsBadLength) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  Bytes p255(255, 0xA5);
  const Reply ok = call(d, 1, cn::Cmd::Ping, p255);
  ASSERT_EQ(ok.frame.len, 256u);
  EXPECT_EQ(ok.frame.payload[0], 0x00);
  EXPECT_EQ(ok.frame.payload[255], 0xA5);

  const Reply bad = call(d, 2, cn::Cmd::Ping, Bytes(256, 0xA5));
  EXPECT_EQ(bad.payload(), (Bytes{0x02}));
}

TEST(Dispatcher, ReadSensorLayout) {
  cn::FakeDeviceServices fake;
  fake.sample = {2508, 25767233, 0x60};
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  const Reply r = call(d, 7, cn::Cmd::ReadSensor);
  EXPECT_EQ(r.frame.cmd, 0x82);
  EXPECT_EQ(r.payload(), (Bytes{0x00, 0xCC, 0x09, 0x00, 0x00, 0x41, 0x2D, 0x89, 0x01, 0x60}));
}

TEST(Dispatcher, ReadSensorMatchesSharedVector) {
  const auto doc = cn::loadVectors("frames.json");
  for (const auto& c : doc.at("cases")) {
    if (c.at("name") != "read_sensor_response") continue;
    cn::FakeDeviceServices fake;
    fake.sample = {2508, 25767233, 0x60};
    FakeClock clock;
    cn::Dispatcher d(fake, clock);
    const Reply r = call(d, static_cast<uint8_t>(c.at("seq").get<int>()), cn::Cmd::ReadSensor);
    EXPECT_EQ(r.wire, cn::hexToBytes(c.at("wire_hex").get<std::string>()));
    return;
  }
  FAIL() << "read_sensor_response vector missing";
}

TEST(Dispatcher, ReadSensorWithPayloadIsBadLength) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  const Reply r = call(d, 1, cn::Cmd::ReadSensor, {0x00});
  EXPECT_EQ(r.payload(), (Bytes{0x02}));
  EXPECT_EQ(fake.calls(cn::Cmd::ReadSensor), 0);
}

TEST(Dispatcher, ServiceFailureIsDeviceError) {
  cn::FakeDeviceServices fake;
  fake.sensorStatus = cn::Status::Nack;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  EXPECT_EQ(call(d, 1, cn::Cmd::ReadSensor).payload(), (Bytes{0x04, 0x01}));
}

TEST(Dispatcher, FlashAndRecoverCommands) {
  cn::FakeDeviceServices fake;
  fake.flashId = {0xEF, 0x40, 0x16};
  fake.pulses = 9;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  EXPECT_EQ(call(d, 1, cn::Cmd::ReadFlashId).payload(), (Bytes{0x00, 0xEF, 0x40, 0x16}));
  EXPECT_EQ(call(d, 2, cn::Cmd::FlashSelfTest).payload(), (Bytes{0x00}));
  EXPECT_EQ(call(d, 3, cn::Cmd::I2cRecover).payload(), (Bytes{0x00, 9}));
  fake.selfTestStatus = cn::Status::VerifyFailed;
  fake.recoverStatus = cn::Status::BusError;
  fake.flashIdStatus = cn::Status::WrongDevice;
  EXPECT_EQ(call(d, 4, cn::Cmd::FlashSelfTest).payload(), (Bytes{0x04, 6}));
  EXPECT_EQ(call(d, 5, cn::Cmd::I2cRecover).payload(), (Bytes{0x04, 3}));
  EXPECT_EQ(call(d, 6, cn::Cmd::ReadFlashId).payload(), (Bytes{0x04, 4}));
  EXPECT_EQ(call(d, 7, cn::Cmd::ReadFlashId, {1}).payload(), (Bytes{0x02}));
  EXPECT_EQ(call(d, 8, cn::Cmd::FlashSelfTest, {1}).payload(), (Bytes{0x02}));
  EXPECT_EQ(call(d, 9, cn::Cmd::I2cRecover, {1}).payload(), (Bytes{0x02}));
}

TEST(Dispatcher, SetI2cSpeedValidates) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  EXPECT_EQ(call(d, 1, cn::Cmd::SetI2cSpeed, {0x80, 0x1A, 0x06, 0x00}).payload(), (Bytes{0x00}));
  EXPECT_EQ(fake.lastSpeedHz, 400000u);
  EXPECT_EQ(call(d, 2, cn::Cmd::SetI2cSpeed, {0x10, 0x7A, 0x03, 0x00}).payload(), (Bytes{0x03}));
  EXPECT_EQ(fake.calls(cn::Cmd::SetI2cSpeed), 1);
  EXPECT_EQ(call(d, 3, cn::Cmd::SetI2cSpeed, {0x80, 0x1A}).payload(), (Bytes{0x02}));
  fake.speedStatus = cn::Status::BusError;
  EXPECT_EQ(call(d, 4, cn::Cmd::SetI2cSpeed, {0xA0, 0x86, 0x01, 0x00}).payload(),
            (Bytes{0x04, 3}));
}

TEST(Dispatcher, UnknownAndResponseFlaggedCommands) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  EXPECT_EQ(send(d, makeRequest(1, 0x7E)).payload(), (Bytes{0x01}));
  const Reply r = send(d, makeRequest(2, 0x81));
  EXPECT_EQ(r.payload(), (Bytes{0x01}));
  EXPECT_EQ(fake.calls(cn::Cmd::Ping), 0);
}

TEST(Dispatcher, LogFrameAsRequestIsUnknown) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  const Reply r = send(d, makeRequest(1, 0x4F, {0, 'x'}));
  EXPECT_EQ(r.frame.cmd, 0xCF);
  EXPECT_EQ(r.payload(), (Bytes{0x01}));
}

TEST(Dispatcher, DuplicateServedFromCacheWithoutReexecuting) {
  cn::FakeDeviceServices fake;
  fake.sample = {2508, 25767233, 0x60};
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  const Parsed req = makeRequest(7, 0x02);
  const Reply first = send(d, req);
  fake.sample = {1, 2, 3};  // would show if the retry re-executed
  const Reply second = send(d, req);
  EXPECT_EQ(first.wire, second.wire);
  EXPECT_EQ(fake.calls(cn::Cmd::ReadSensor), 1);
  EXPECT_EQ(d.duplicatesServed(), 1u);
}

constexpr uint64_t kWindowUs = uint64_t{cn::Dispatcher::kDedupWindowMs} * 1000;

// Advances the clock to `us` after the response was cached.
void advanceTo(FakeClock& clock, uint64_t sinceUs) {
  clock.advanceUs(static_cast<uint32_t>(sinceUs));
}

TEST(Dispatcher, DuplicateJustInsideWindowReplays) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  const Parsed req = makeRequest(7, 0x02);
  (void)send(d, req);
  advanceTo(clock, kWindowUs - 1000);  // window - 1 ms
  (void)send(d, req);
  EXPECT_EQ(fake.calls(cn::Cmd::ReadSensor), 1);
  EXPECT_EQ(d.duplicatesServed(), 1u);
}

// Boundary: a replay needs elapsed < window; exactly the window executes.
TEST(Dispatcher, DuplicateExactlyAtWindowExecutes) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  const Parsed req = makeRequest(7, 0x02);
  (void)send(d, req);
  advanceTo(clock, kWindowUs);
  (void)send(d, req);
  EXPECT_EQ(fake.calls(cn::Cmd::ReadSensor), 2);
  EXPECT_EQ(d.duplicatesServed(), 0u);
}

TEST(Dispatcher, DuplicateAfterWindowExecutesAndRestartsTheWindow) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  const Parsed req = makeRequest(7, 0x02);
  (void)send(d, req);
  advanceTo(clock, kWindowUs + 1000);  // window + 1 ms
  fake.sample = {1, 2, 3};
  (void)send(d, req);
  EXPECT_EQ(fake.calls(cn::Cmd::ReadSensor), 2);
  EXPECT_EQ(d.duplicatesServed(), 0u);
  // The fresh response is cached at the new time, so a retry of it replays.
  advanceTo(clock, 500000);
  (void)send(d, req);
  EXPECT_EQ(fake.calls(cn::Cmd::ReadSensor), 2);
  EXPECT_EQ(d.duplicatesServed(), 1u);
}

TEST(Dispatcher, SameSeqDifferentPayloadExecutes) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  const Reply a = call(d, 3, cn::Cmd::Ping, {'a'});
  const Reply b = call(d, 3, cn::Cmd::Ping, {'b'});
  EXPECT_EQ(a.payload(), (Bytes{0x00, 'a'}));
  EXPECT_EQ(b.payload(), (Bytes{0x00, 'b'}));
  EXPECT_EQ(d.duplicatesServed(), 0u);
}

TEST(Dispatcher, OnlyMostRecentRequestIsCached) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  const Parsed a = makeRequest(1, 0x02);
  const Parsed b = makeRequest(2, 0x02);
  (void)send(d, a);
  (void)send(d, b);
  (void)send(d, a);  // evicted by b, so it executes again
  EXPECT_EQ(fake.calls(cn::Cmd::ReadSensor), 3);
  EXPECT_EQ(d.duplicatesServed(), 0u);
}

TEST(Dispatcher, ErrorResponsesAreCachedToo) {
  cn::FakeDeviceServices fake;
  fake.sensorStatus = cn::Status::Nack;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  const Parsed req = makeRequest(4, 0x02);
  (void)send(d, req);
  fake.sensorStatus = cn::Status::Ok;
  EXPECT_EQ(send(d, req).payload(), (Bytes{0x04, 0x01}));
  EXPECT_EQ(fake.calls(cn::Cmd::ReadSensor), 1);
}

TEST(Dispatcher, TooSmallOutputChangesNothing) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  uint8_t tiny[3];
  const cn::MutableByteSpan small(tiny, 3);

  // Miss with a too-small buffer: no service call, nothing cached.
  const Parsed req = makeRequest(1, 0x02);
  EXPECT_EQ(d.handle(req.frame, req.crc, small), 0u);
  EXPECT_EQ(fake.calls(cn::Cmd::ReadSensor), 0);
  const Reply first = send(d, req);
  EXPECT_EQ(fake.calls(cn::Cmd::ReadSensor), 1);
  EXPECT_EQ(d.duplicatesServed(), 0u);

  // Hit with a too-small buffer: refused, counters unchanged.
  EXPECT_EQ(d.handle(req.frame, req.crc, small), 0u);
  EXPECT_EQ(fake.calls(cn::Cmd::ReadSensor), 1);
  EXPECT_EQ(d.duplicatesServed(), 0u);

  // The cache is intact: a correctly sized retry is still served from it.
  const Reply retry = send(d, req);
  EXPECT_EQ(retry.wire, first.wire);
  EXPECT_EQ(fake.calls(cn::Cmd::ReadSensor), 1);
  EXPECT_EQ(d.duplicatesServed(), 1u);
}
