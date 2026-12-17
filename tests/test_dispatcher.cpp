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

TEST(Dispatcher, DeferredCommandsSubmitMatchingJobs) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  uint8_t seq = 1;
  const auto run = [&](cn::Cmd c, const Bytes& payload) {
    const Parsed req = makeRequest(seq++, static_cast<uint8_t>(c), payload);
    Bytes out(cn::kMaxEncodedFrame);
    EXPECT_EQ(d.handle(req.frame, req.crc, cn::MutableByteSpan(out.data(), out.size())), 0u);
    ASSERT_FALSE(fake.jobs.empty());
    (void)d.complete({fake.jobs.back().token, cn::Status::Ok, 0, {}},
                     cn::MutableByteSpan(out.data(), out.size()));
  };
  run(cn::Cmd::ReadFlashId, {});
  run(cn::Cmd::FlashSelfTest, {});
  run(cn::Cmd::I2cRecover, {});
  run(cn::Cmd::SetI2cSpeed, {0x80, 0x1A, 0x06, 0x00});
  ASSERT_EQ(fake.jobs.size(), 4u);
  EXPECT_EQ(fake.jobs[0].kind, cn::JobKind::ReadFlashId);
  EXPECT_EQ(fake.jobs[1].kind, cn::JobKind::FlashSelfTest);
  EXPECT_EQ(fake.jobs[2].kind, cn::JobKind::I2cRecover);
  EXPECT_EQ(fake.jobs[3].kind, cn::JobKind::SetI2cSpeed);
  EXPECT_EQ(fake.jobs[3].arg, 400000u);
  EXPECT_EQ(fake.jobs[0].arg, 0u);
}

TEST(Dispatcher, ArgumentErrorsAreImmediateAndSubmitNothing) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  EXPECT_EQ(call(d, 7, cn::Cmd::ReadFlashId, {1}).payload(), (Bytes{0x02}));
  EXPECT_EQ(call(d, 8, cn::Cmd::FlashSelfTest, {1}).payload(), (Bytes{0x02}));
  EXPECT_EQ(call(d, 9, cn::Cmd::I2cRecover, {1}).payload(), (Bytes{0x02}));
  EXPECT_EQ(call(d, 2, cn::Cmd::SetI2cSpeed, {0x10, 0x7A, 0x03, 0x00}).payload(), (Bytes{0x03}));
  EXPECT_EQ(call(d, 3, cn::Cmd::SetI2cSpeed, {0x80, 0x1A}).payload(), (Bytes{0x02}));
  EXPECT_TRUE(fake.jobs.empty());
  EXPECT_FALSE(d.pending());
}

// Deferred-command fixture: a self-test (seq 7) is submitted and pending.
struct Deferred : ::testing::Test {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d{fake, clock};
  Bytes out = Bytes(cn::kMaxEncodedFrame);
  Parsed selfTest = makeRequest(7, 0x10);

  cn::MutableByteSpan span() { return cn::MutableByteSpan(out.data(), out.size()); }
  size_t submitSelfTest() { return d.handle(selfTest.frame, selfTest.crc, span()); }
  Reply completeWith(const cn::JobResult& r) {
    const size_t n = d.complete(r, span());
    EXPECT_GT(n, 0u);
    return {Bytes(out.begin(), out.begin() + n), parseWire(Bytes(out.begin(), out.begin() + n)).frame};
  }
  uint8_t token() const { return fake.jobs.back().token; }
};

TEST_F(Deferred, DeferredCommandSubmitsAndRepliesNothing) {
  EXPECT_EQ(submitSelfTest(), 0u);
  ASSERT_EQ(fake.jobs.size(), 1u);
  EXPECT_EQ(fake.jobs[0].kind, cn::JobKind::FlashSelfTest);
  EXPECT_TRUE(d.pending());
}

TEST_F(Deferred, CompleteSendsTheDeferredReply) {
  (void)submitSelfTest();
  const Reply r = completeWith({token(), cn::Status::Ok, 0, {}});
  EXPECT_EQ(r.frame.seq, 7);
  EXPECT_EQ(r.frame.cmd, 0x90);
  EXPECT_EQ(r.payload(), (Bytes{0x00}));
  EXPECT_FALSE(d.pending());
}

TEST_F(Deferred, ReadFlashIdCompletesWithJedecBytes) {
  const Parsed req = makeRequest(3, 0x03);
  ASSERT_EQ(d.handle(req.frame, req.crc, span()), 0u);
  const Reply r = completeWith({token(), cn::Status::Ok, 3, {0xEF, 0x40, 0x16, 0}});
  EXPECT_EQ(r.frame.cmd, 0x83);
  EXPECT_EQ(r.payload(), (Bytes{0x00, 0xEF, 0x40, 0x16}));
}

TEST_F(Deferred, I2cRecoverCompletesWithPulses) {
  const Parsed req = makeRequest(3, 0x12);
  ASSERT_EQ(d.handle(req.frame, req.crc, span()), 0u);
  const Reply r = completeWith({token(), cn::Status::Ok, 1, {5, 0, 0, 0}});
  EXPECT_EQ(r.payload(), (Bytes{0x00, 0x05}));
}

TEST_F(Deferred, FailedRecoverHasNoPulsesByte) {
  const Parsed req = makeRequest(3, 0x12);
  ASSERT_EQ(d.handle(req.frame, req.crc, span()), 0u);
  const Reply r = completeWith({token(), cn::Status::BusError, 1, {9, 0, 0, 0}});
  EXPECT_EQ(r.payload(), (Bytes{0x04, uint8_t(cn::Status::BusError)}));
}

TEST_F(Deferred, FailedJobIsDeviceError) {
  (void)submitSelfTest();
  const Reply r = completeWith({token(), cn::Status::VerifyFailed, 0, {}});
  EXPECT_EQ(r.payload(), (Bytes{0x04, uint8_t(cn::Status::VerifyFailed)}));
}

TEST_F(Deferred, RetryOfPendingIsDroppedNotReexecuted) {
  (void)submitSelfTest();
  EXPECT_EQ(submitSelfTest(), 0u);
  EXPECT_EQ(fake.jobs.size(), 1u);
  EXPECT_EQ(d.duplicatesServed(), 1u);
  EXPECT_TRUE(d.pending());
}

TEST_F(Deferred, OtherDeferredWhilePendingIsBusy) {
  (void)submitSelfTest();
  const Reply r = call(d, 8, cn::Cmd::ReadFlashId);
  EXPECT_EQ(r.frame.seq, 8);
  EXPECT_EQ(r.payload(), (Bytes{0x05}));
  EXPECT_EQ(fake.jobs.size(), 1u);
  EXPECT_TRUE(d.pending());
}

TEST_F(Deferred, BusyMatchesSharedVector) {
  const auto doc = cn::loadVectors("frames.json");
  for (const auto& c : doc.at("cases")) {
    if (c.at("name") != "busy_response") continue;
    (void)submitSelfTest();
    const Reply r = call(d, static_cast<uint8_t>(c.at("seq").get<int>()), cn::Cmd::ReadFlashId);
    EXPECT_EQ(r.wire, cn::hexToBytes(c.at("wire_hex").get<std::string>()));
    return;
  }
  FAIL() << "busy_response vector missing";
}

TEST_F(Deferred, SubmitFailureIsBusy) {
  fake.submitResult = false;
  const Reply r = call(d, 7, cn::Cmd::FlashSelfTest);
  EXPECT_EQ(r.payload(), (Bytes{0x05}));
  EXPECT_FALSE(d.pending());
}

TEST_F(Deferred, BusyIsNotCachedSoARetryCanRun) {
  fake.submitResult = false;
  (void)call(d, 7, cn::Cmd::FlashSelfTest);
  fake.submitResult = true;
  EXPECT_EQ(submitSelfTest(), 0u);
  EXPECT_EQ(fake.jobs.size(), 1u);
  EXPECT_TRUE(d.pending());
}

TEST_F(Deferred, ImmediateServedWhilePending) {
  (void)submitSelfTest();
  const Reply r = call(d, 9, cn::Cmd::Ping, {'h', 'i'});
  EXPECT_EQ(r.payload(), (Bytes{0x00, 'h', 'i'}));
  EXPECT_TRUE(d.pending());
}

TEST_F(Deferred, PollTimesOutPendingJob) {
  (void)submitSelfTest();
  clock.advanceUs(999 * 1000);
  EXPECT_EQ(d.poll(span()), 0u);
  EXPECT_TRUE(d.pending());
  clock.advanceUs(1000);
  const size_t n = d.poll(span());
  ASSERT_GT(n, 0u);
  const cn::Frame f = parseWire(Bytes(out.begin(), out.begin() + n)).frame;
  EXPECT_EQ(f.seq, 7);
  EXPECT_EQ(f.cmd, 0x90);
  EXPECT_EQ(Bytes(f.payload.begin(), f.payload.begin() + f.len),
            (Bytes{0x04, uint8_t(cn::Status::Timeout)}));
  EXPECT_FALSE(d.pending());
}

TEST_F(Deferred, LateResultAfterTimeoutIsDiscarded) {
  (void)submitSelfTest();
  const uint8_t oldToken = token();
  clock.advanceUs(1000 * 1000);
  ASSERT_GT(d.poll(span()), 0u);
  EXPECT_EQ(d.complete({oldToken, cn::Status::Ok, 0, {}}, span()), 0u);

  // A newer request gets only its own result, never the old one.
  const Parsed next = makeRequest(8, 0x10);
  ASSERT_EQ(d.handle(next.frame, next.crc, span()), 0u);
  ASSERT_EQ(fake.jobs.size(), 2u);
  EXPECT_NE(token(), oldToken);
  EXPECT_EQ(d.complete({oldToken, cn::Status::Ok, 0, {}}, span()), 0u);
  EXPECT_TRUE(d.pending());
  const Reply r = completeWith({token(), cn::Status::Ok, 0, {}});
  EXPECT_EQ(r.frame.seq, 8);
  EXPECT_EQ(r.payload(), (Bytes{0x00}));
}

TEST_F(Deferred, CompletedDeferredReplyIsDedupCached) {
  (void)submitSelfTest();
  const Reply r = completeWith({token(), cn::Status::Ok, 0, {}});
  clock.advanceUs(1500 * 1000);
  const size_t n = submitSelfTest();
  ASSERT_GT(n, 0u);
  EXPECT_EQ(Bytes(out.begin(), out.begin() + n), r.wire);
  EXPECT_EQ(fake.jobs.size(), 1u);
  EXPECT_EQ(d.duplicatesServed(), 1u);
}

TEST_F(Deferred, StaleTokenIgnoredWhilePending) {
  (void)submitSelfTest();
  const uint8_t wrong = static_cast<uint8_t>(token() + 1);
  EXPECT_EQ(d.complete({wrong, cn::Status::Ok, 0, {}}, span()), 0u);
  EXPECT_TRUE(d.pending());
  EXPECT_GT(d.complete({token(), cn::Status::Ok, 0, {}}, span()), 0u);
}

TEST_F(Deferred, TokenSkipsZeroAndWraps) {
  for (int i = 0; i < 300; ++i) {
    const Parsed req = makeRequest(static_cast<uint8_t>(i), 0x10);
    ASSERT_EQ(d.handle(req.frame, req.crc, span()), 0u);
    ASSERT_NE(token(), 0);
    ASSERT_GT(d.complete({token(), cn::Status::Ok, 0, {}}, span()), 0u);
  }
  EXPECT_EQ(fake.jobs[0].token, 1);
  EXPECT_EQ(fake.jobs[254].token, 255);
  EXPECT_EQ(fake.jobs[255].token, 1);
}

TEST(Dispatcher, SetI2cSpeedAcceptsBothRates) {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher d(fake, clock);
  Bytes out(cn::kMaxEncodedFrame);
  const Parsed a = makeRequest(1, 0x11, {0xA0, 0x86, 0x01, 0x00});
  EXPECT_EQ(d.handle(a.frame, a.crc, cn::MutableByteSpan(out.data(), out.size())), 0u);
  ASSERT_EQ(fake.jobs.size(), 1u);
  EXPECT_EQ(fake.jobs[0].arg, 100000u);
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
