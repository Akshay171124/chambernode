#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "app/comms_core.hpp"
#include "app/comms_services.hpp"
#include "fakes/fake_clock.hpp"
#include "fakes/fake_device_services.hpp"
#include "fakes/fake_serial_port.hpp"
#include "fakes/fake_sinks.hpp"
#include "protocol/commands.hpp"
#include "protocol/log_frame.hpp"

namespace {

using Bytes = std::vector<uint8_t>;
using cn::SensorReading;
using cn::Status;

Bytes encode(uint8_t seq, uint8_t cmd, const Bytes& payload = {}) {
  cn::Frame f;
  f.seq = seq;
  f.cmd = cmd;
  f.len = static_cast<uint16_t>(payload.size());
  for (size_t i = 0; i < payload.size(); ++i) f.payload[i] = payload[i];
  Bytes wire(cn::kMaxEncodedFrame);
  wire.resize(cn::encodeFrame(f, cn::MutableByteSpan(wire.data(), wire.size())));
  return wire;
}

cn::Job job(cn::JobKind k) { return cn::Job{k, 1, 0}; }

struct ServicesRig {
  FakeMailbox<SensorReading> mailbox;
  FakeSink<cn::Job> sensorJobs;
  FakeSink<cn::Job> storageJobs;
  cn::CommsServices svc{mailbox, sensorJobs, storageJobs};
};

struct CoreRig {
  cn::FakeDeviceServices fake;
  FakeClock clock;
  cn::Dispatcher dispatcher{fake, clock};
  cn::FrameParser parser;
  FakeSerialPort serial;
  cn::CommsCore core{serial, dispatcher, parser};
};

}  // namespace

TEST(CommsServices, ReadSensorBeforeFirstSampleIsNotInitialized) {
  ServicesRig r;
  cn::SensorSample s;
  EXPECT_EQ(r.svc.readSensor(s), Status::NotInitialized);
}

TEST(CommsServices, ReadSensorReturnsMailboxFailureStatus) {
  ServicesRig r;
  SensorReading m;
  m.status = Status::Nack;
  r.mailbox.set(m);
  cn::SensorSample s;
  EXPECT_EQ(r.svc.readSensor(s), Status::Nack);
}

TEST(CommsServices, ReadSensorReturnsLatestSample) {
  ServicesRig r;
  SensorReading m;
  m.status = Status::Ok;
  m.sample.temperatureCentiC = 2345;
  m.sample.pressurePaQ24_8 = 777;
  m.sample.variant = 0x60;
  r.mailbox.set(m);
  m.sample.temperatureCentiC = 2400;
  r.mailbox.set(m);
  cn::SensorSample s;
  ASSERT_EQ(r.svc.readSensor(s), Status::Ok);
  EXPECT_EQ(s.temperatureCentiC, 2400);
  EXPECT_EQ(s.pressurePaQ24_8, 777u);
  EXPECT_EQ(s.variant, 0x60);
}

TEST(CommsServices, RoutesJobsToOwners) {
  ServicesRig r;
  EXPECT_TRUE(r.svc.submit(job(cn::JobKind::ReadFlashId)));
  EXPECT_TRUE(r.svc.submit(job(cn::JobKind::FlashSelfTest)));
  EXPECT_TRUE(r.svc.submit(job(cn::JobKind::SetI2cSpeed)));
  EXPECT_TRUE(r.svc.submit(job(cn::JobKind::I2cRecover)));
  ASSERT_EQ(r.storageJobs.posted.size(), 2u);
  EXPECT_EQ(r.storageJobs.posted[0].kind, cn::JobKind::ReadFlashId);
  EXPECT_EQ(r.storageJobs.posted[1].kind, cn::JobKind::FlashSelfTest);
  ASSERT_EQ(r.sensorJobs.posted.size(), 2u);
  EXPECT_EQ(r.sensorJobs.posted[0].kind, cn::JobKind::SetI2cSpeed);
  EXPECT_EQ(r.sensorJobs.posted[1].kind, cn::JobKind::I2cRecover);

  r.storageJobs.accept = false;
  r.sensorJobs.accept = false;
  EXPECT_FALSE(r.svc.submit(job(cn::JobKind::FlashSelfTest)));
  EXPECT_FALSE(r.svc.submit(job(cn::JobKind::I2cRecover)));
}

TEST(CommsCore, PingRoundTrip) {
  CoreRig r;
  r.serial.feed(encode(7, 0x01, {'h', 'i'}));
  r.core.serviceRx();
  EXPECT_EQ(r.serial.tx, encode(7, 0x81, {0x00, 'h', 'i'}));
}

TEST(CommsCore, DeferredReplySentOnJobResult) {
  CoreRig r;
  r.serial.feed(encode(9, 0x10));
  r.core.serviceRx();
  EXPECT_TRUE(r.serial.tx.empty());
  ASSERT_EQ(r.fake.jobs.size(), 1u);
  cn::JobResult res{};
  res.token = r.fake.jobs[0].token;
  res.status = Status::Ok;
  r.core.onMessage(cn::CommsMessage::fromResult(res));
  EXPECT_EQ(r.serial.tx, encode(9, 0x90, {0x00}));
}

TEST(CommsCore, LogMessageBecomesLogFrame) {
  CoreRig r;
  cn::BootLogLine line;
  line.level = cn::LogLevel::Info;
  const char* text = "w25q jedec=EF4016 ok";
  std::copy(text, text + std::strlen(text) + 1, line.text.begin());
  EXPECT_EQ(r.core.logSeq(), 0);
  r.core.onMessage(cn::CommsMessage::fromLog(line));
  EXPECT_EQ(r.core.logSeq(), 1);
  Bytes expect(cn::kMaxEncodedFrame);
  expect.resize(cn::encodeLogFrame(0, cn::LogLevel::Info, text,
                                   cn::MutableByteSpan(expect.data(), expect.size())));
  ASSERT_FALSE(expect.empty());
  EXPECT_EQ(r.serial.tx, expect);
  // Independent check of the cmd byte via the parser.
  cn::FrameParser p;
  bool got = false;
  for (uint8_t b : r.serial.tx) got = p.push(b) || got;
  ASSERT_TRUE(got);
  EXPECT_EQ(p.frame().cmd, 0x4F);
}

TEST(CommsCore, ShortWritesStillSendWholeFrames) {
  CoreRig r;
  r.serial.maxWrite = 3;
  r.serial.feed(encode(3, 0x01, Bytes(40, 0xA5)));
  r.core.serviceRx();
  EXPECT_EQ(r.serial.tx, encode(3, 0x81, [] {
              Bytes p{0x00};
              p.insert(p.end(), 40, 0xA5);
              return p;
            }()));
  EXPECT_GT(r.serial.writeCalls, 1u);
}

TEST(CommsCore, DrainsAllBufferedBytesPerWake) {
  CoreRig r;
  Bytes expect;
  for (uint8_t i = 0; i < 5; ++i) {
    const Bytes req = encode(static_cast<uint8_t>(10 + i), 0x01, Bytes(60, i));
    r.serial.feed(req);
    Bytes p{0x00};
    p.insert(p.end(), 60, i);
    const Bytes rep = encode(static_cast<uint8_t>(10 + i), 0x81, p);
    expect.insert(expect.end(), rep.begin(), rep.end());
  }
  r.core.serviceRx();
  EXPECT_EQ(r.serial.tx, expect);
}

TEST(CommsCore, PollSendsTimeoutReply) {
  CoreRig r;
  r.serial.feed(encode(4, 0x10));
  r.core.serviceRx();
  r.core.poll();
  EXPECT_TRUE(r.serial.tx.empty());
  r.clock.advanceUs(1001 * 1000);
  r.core.poll();
  EXPECT_EQ(r.serial.tx, encode(4, 0x90, {0x04, static_cast<uint8_t>(Status::Timeout)}));
}
