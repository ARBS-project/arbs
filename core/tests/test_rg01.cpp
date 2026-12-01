// SPDX-License-Identifier: GPL-3.0-or-later
// H033 RG-01 "APEX 잔류 진동" regression tests (docs/REGRESSION_WATCH.md section 4-1), ARBS Core = ARBS-W engine.
// Same scenarios as ARBS-A ApexRg01Test.java: the real Engine loop in Inline mode with FakeClock/FakePort (virtual
// time, no device). Common rule: after each situation the last grip value sent to the APEX is 0 (neutral) and no
// isolated neutral 0x57 keeps being sent while idle in the ARBS-W default silence mode (4, D-B4c-1).
// Run: core\arbs-core\run_tests.bat rg01
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "arbs/engine.h"
#include "arbs/java_compat.h"
#include "arbs/protocol.h"
#include "fakes.h"
#include "mini_test.h"

using namespace arbs;
using fake::MS;
namespace pr = arbs::protocol;

namespace {

// ARBS-W default silence mode (client-w arbs_settings.h, D-B4c-1). Core Engine::Config keeps ARBS-A's old default 1.
constexpr int W_DEFAULT_SILENCE = Engine::SILENCE_STOP_SENDING;

// FakeClock that can throw once from a sleep of the engine loop itself (unexpected error in the loop). Sleeps inside
// a port read (rxPoll, where the engine swallows errors on purpose) never throw.
class ThrowingClock : public fake::FakeClock {
public:
    int64_t throwAt = 0;  // first engine sleep at or after this time throws; 0 = never
    bool inPortRead = false;
    void sleepUntilNs(int64_t deadlineNs) override {
        if (throwAt > 0 && !inPortRead && nowNs() >= throwAt) {
            throwAt = 0;
            throw std::runtime_error("test: unexpected error in engine loop");
        }
        fake::FakeClock::sleepUntilNs(deadlineNs);
    }
};

// FakePort whose writes all fail from [failFrom] on (dongle unplugged).
class GonePort : public fake::FakePort {
public:
    explicit GonePort(ThrowingClock& c) : fake::FakePort(c), clock_(c) {}
    int64_t failFrom = 0;
    IoResult readFrame(uint8_t* buf, size_t cap, size_t* outLen, int timeoutMs) override {
        clock_.inPortRead = true;
        const IoResult r = fake::FakePort::readFrame(buf, cap, outLen, timeoutMs);
        clock_.inPortRead = false;
        return r;
    }
    IoResult writeFrame(const uint8_t frame[32], int timeoutMs) override {
        if (failFrom > 0 && clock_.nowNs() >= failFrom) {
            fake::Written w;
            w.t = clock_.nowNs();
            std::memcpy(w.f.data(), frame, 32);
            w.ok = false;
            writes.push_back(w);
            return IoResult::Disconnected;
        }
        return fake::FakePort::writeFrame(frame, timeoutMs);
    }

private:
    ThrowingClock& clock_;
};

struct Rg {
    ThrowingClock clock;
    fake::CaptureLog log{&clock};
    Engine eng{clock, log};
    GonePort* port = nullptr;
    const int64_t t0;

    Rg() : t0(clock.nowNs()) {
        auto p = std::make_unique<GonePort>(clock);
        port = p.get();
        eng.attach(std::move(p), Engine::StartMode::Inline);
    }
    int64_t at(int64_t relMs) const { return t0 + relMs * MS; }
    int64_t rel(int64_t t) const { return (t - t0) / MS; }
    void event(int64_t relMs, std::function<void()> fn) { clock.at(at(relMs), std::move(fn)); }
    void sessionStart(int silence, bool trigger) {
        Engine::Config c;
        c.silence = silence;
        c.triggerHaptics = trigger;
        eng.setControllerNumber(0);
        eng.onSessionStart(c);
    }
    void run(int64_t untilRelMs) {
        event(1, [this] { eng.onInputSeen(); });
        clock.setLimit(at(untilRelMs), [this] { eng.requestTerminate("test end"); });
        eng.runLoop();
    }
    void pcm(int64_t fromRelMs, int count, bool silent) {
        for (int k = 0; k < count; k++) {
            clock.at(at(fromRelMs) + k * 5 * MS, [this, k, silent] {
                std::vector<int16_t> p(480, 0);
                if (!silent) {
                    for (int i = 0; i < 240; i++) {
                        const double v = 8000.0 * std::sin(2.0 * jc::kPi * 100.0 * (k * 240 + i) / 48000.0);
                        const int16_t s = static_cast<int16_t>(jc::javaRound(v));
                        p[2 * static_cast<size_t>(i)] = s;
                        p[2 * static_cast<size_t>(i) + 1] = s;
                    }
                }
                eng.onPcm(0, static_cast<uint32_t>(k), p.data(), 240);
            });
        }
    }
    void feedbackTrigger(int64_t relMs) {
        event(relMs, [this] {
            eng.onTriggerPosition(200, 0);
            uint8_t fb[10] = {0xFF, 0x03, 0, 0, 0, 0, 0, 0, 0, 0};
            int64_t packed = 0;
            for (int z = 0; z < 10; z++) packed |= 3LL << (z * 3);
            for (int i = 0; i < 4; i++) fb[2 + i] = static_cast<uint8_t>((packed >> (8 * i)) & 0xFF);
            const uint8_t zero[10] = {0};
            eng.onTriggerEffects(0, 0x08, 0x21, 0x00, fb, zero);
        });
    }
    std::vector<fake::Written> w57(int64_t fromRelMs, int64_t toRelMs) const {
        std::vector<fake::Written> v;
        for (const fake::Written& w : port->writes)
            if (w.is57() && w.t >= at(fromRelMs) && w.t < at(toRelMs)) v.push_back(w);
        return v;
    }
    int count57(int64_t fromRelMs, int64_t toRelMs) const { return static_cast<int>(w57(fromRelMs, toRelMs).size()); }
    bool anyDrive(int64_t fromRelMs, int64_t toRelMs) const {
        for (const auto& w : w57(fromRelMs, toRelMs))
            if (!w.gripNeutral()) return true;
        return false;
    }
    int64_t lastDriveRel() const {
        int64_t t = -1;
        for (const auto& w : port->writes)
            if (w.is57() && !w.gripNeutral()) t = rel(w.t);
        return t;
    }
    const fake::Written* last57() const {
        for (size_t i = port->writes.size(); i-- > 0;)
            if (port->writes[i].is57()) return &port->writes[i];
        return nullptr;
    }
};

bool allNeutral(const fake::Written& w) {
    if (!w.gripNeutral()) return false;
    for (int i = 0; i < 8; i++)
        if (w.f[static_cast<size_t>(5 + i * 3)] != 0x80) return false;
    return true;
}

size_t indexAtOrAfter(const std::vector<fake::Written>& w, int64_t t) {
    for (size_t i = 0; i < w.size(); i++)
        if (w[i].t >= t) return i;
    return w.size();
}

// neutral 0x57 x3 -> 0x53 01 02 00 -> 0x53 01 12 00, first occurrence at or after [from]; npos if none.
size_t indexOfStop(const std::vector<fake::Written>& w, size_t from) {
    const pr::Frame n = pr::neutralFrame();
    const auto d = pr::disablePair();
    for (size_t i = from; i + 4 < w.size(); i++)
        if (w[i].f == n && w[i + 1].f == n && w[i + 2].f == n && w[i + 3].f == d[0] && w[i + 4].f == d[1]) return i;
    return std::string::npos;
}

void note(const std::string& s) { mt::report().push_back("RG-01: " + s); }

// After [eventRelMs]: (battery GetInfo only at session end) -> stop sequence -> nothing; rumble/trigger state cleared.
void checkStoppedAfter(Rg& r, int64_t eventRelMs, bool battery) {
    const auto& w = r.port->writes;
    const size_t e = indexAtOrAfter(w, r.at(eventRelMs));
    const size_t s = indexOfStop(w, e);
    CHECK(s != std::string::npos);
    if (s == std::string::npos) return;
    int gi = 0, extra = 0;
    for (size_t i = e; i < s; i++) {
        if (w[i].isGetInfo()) gi++;
        else if (w[i].is57()) extra++;
    }
    CHECK_EQ(gi, battery ? 1 : 0);
    CHECK(extra <= 2);
    CHECK_EQ(s - e, static_cast<size_t>(gi + extra));
    CHECK_EQ(w.size(), s + 5);  // nothing after the stop sequence
    CHECK(!r.eng.isActive());
    CHECK(!r.eng.rumble().isActive());
    CHECK(!r.eng.trig().anyEffect());
}

void checkErrorStop(Rg& r) {
    CHECK(!r.clock.limitHit());  // the loop ended on its own
    const auto& w = r.port->writes;
    size_t fi = w.size();
    for (size_t i = 0; i < w.size(); i++)
        if (!w[i].ok) {
            fi = i;
            break;
        }
    CHECK(fi < w.size());
    CHECK_EQ(w.size(), fi + 6);  // the failed write + stop sequence (attempted)
    CHECK_EQ(indexOfStop(w, fi + 1), fi + 1);
    CHECK(!r.eng.isActive());
    CHECK(!r.eng.rumble().isActive());
    CHECK(!r.eng.trig().anyEffect());
    CHECK(r.eng.state() == Engine::State::NONE);
}

void playing(Rg& r, bool trigger) {
    r.sessionStart(W_DEFAULT_SILENCE, trigger);
    r.pcm(300, 400, false);  // 300 .. 2295 ms
    r.event(300, [&r] { r.eng.onRumble(0xFFFF, 0xFFFF); });
    if (trigger) r.feedbackTrigger(300);
}

int isolatedNeutrals(int silence, bool silentPcm) {
    Rg r;
    r.sessionStart(silence, true);
    if (silentPcm) r.pcm(300, 2000, true);
    r.run(10500);
    const auto f = r.w57(0, 10501);
    CHECK(!f.empty());
    if (f.empty()) return -1;
    for (const auto& w : f) CHECK(allNeutral(w));
    const int64_t first = r.rel(f.front().t);
    return r.count57(first + 500, 10400);
}

}  // namespace

// T0 connect: no command -> every 0x57 is 0, after the idle entry nothing is sent (W default mode 4).
TEST(rg01, t0_connect_no_command_stays_zero) {
    Rg r;
    r.sessionStart(W_DEFAULT_SILENCE, true);
    r.run(10000);
    const auto f = r.w57(0, 10001);
    CHECK(!f.empty());
    for (const auto& w : f) CHECK(allNeutral(w));
    CHECK_EQ(r.lastDriveRel(), -1);
    if (!f.empty()) {
        const int64_t first = r.rel(f.front().t);
        CHECK(r.count57(0, first + 200) <= 9);
        CHECK_EQ(r.count57(first + 200, 9990), 0);
    }
    note("t0 connect: all 0x57 zero, none after idle entry (mode 4)");
}

// T0 host re-issues its last non-zero rumble before activation: ends by the 3 s timeout, then 0.
TEST(rg01, t0_stale_rumble_before_activation_ends) {
    Rg r;
    r.sessionStart(W_DEFAULT_SILENCE, true);
    r.event(0, [&] { r.eng.onRumble(0x8000, 0x8000); });
    r.run(8000);
    const int64_t last = r.lastDriveRel();
    CHECK(last > 0);
    CHECK(last <= 3000 + 8);
    CHECK(!r.anyDrive(3010, 8000));
    CHECK_EQ(r.count57(3300, 7990), 0);
    CHECK(!r.eng.rumble().isActive());
    note("t0 stale rumble: last drive +" + std::to_string(last) + " ms, then nothing");
}

// T1 end of signal = 0.
TEST(rg01, t1_end_of_signal_is_zero) {
    Rg r;
    r.sessionStart(W_DEFAULT_SILENCE, true);
    r.pcm(300, 200, false);
    r.event(300, [&] { r.eng.onRumble(0xFFFF, 0xFFFF); });
    r.event(1300, [&] { r.eng.onRumble(0, 0); });
    r.run(6000);
    CHECK(r.anyDrive(300, 1300));
    CHECK(r.lastDriveRel() < 1300 + 300);
    const fake::Written* l = r.last57();
    CHECK(l != nullptr && allNeutral(*l));
    CHECK_EQ(r.count57(1800, 5990), 0);
    note("t1 end: last drive +" + std::to_string(r.lastDriveRel()) + " ms, last 0x57 zero, none after +1800");
}

// T2 disconnects: session end / detach / pause / user stop = stop sequence, then nothing.
TEST(rg01, t2_session_end) {
    Rg r;
    playing(r, true);
    r.event(1000, [&] { r.eng.onSessionEnd("test"); });
    r.run(4000);
    CHECK(r.anyDrive(300, 1000));
    checkStoppedAfter(r, 1000, true);
}

TEST(rg01, t2_detach) {
    Rg r;
    playing(r, true);
    r.event(1000, [&] { r.eng.requestTerminate("USB/컨트롤러 종료"); });
    r.run(4000);
    CHECK(!r.clock.limitHit());
    checkStoppedAfter(r, 1000, false);
    CHECK(r.eng.state() == Engine::State::NONE);
}

TEST(rg01, t2_pause) {
    Rg r;
    playing(r, true);
    r.event(1000, [&] { r.eng.onPause(); });
    r.run(4000);
    checkStoppedAfter(r, 1000, false);
}

TEST(rg01, t2_user_stop) {
    Rg r;
    playing(r, false);
    r.event(1000, [&] { r.eng.userStop(); });
    r.run(4000);
    checkStoppedAfter(r, 1000, false);
    note("t2 session end / detach / pause / user stop: stop sequence then nothing, rumble and trigger cleared");
}

// T3 errors = 0.
TEST(rg01, t3_write_failure) {
    Rg r;
    r.port->fail57At = 100;
    playing(r, true);
    r.run(4000);
    checkErrorStop(r);
}

TEST(rg01, t3_unexpected_loop_error) {
    Rg r;
    playing(r, true);
    r.clock.throwAt = r.at(1000);
    r.run(4000);
    CHECK(!r.clock.limitHit());
    const auto& w = r.port->writes;
    const size_t s = indexOfStop(w, indexAtOrAfter(w, r.at(1000)));
    CHECK(s != std::string::npos);
    if (s != std::string::npos) CHECK_EQ(w.size(), s + 5);
    CHECK(!r.eng.rumble().isActive());
    CHECK(!r.eng.trig().anyEffect());
    CHECK_EQ(r.log.count("엔진 예외"), 1);
}

TEST(rg01, t3_dongle_gone) {
    Rg r;
    playing(r, true);
    r.port->failFrom = r.at(1000);
    r.run(4000);
    checkErrorStop(r);
    note("t3 write failure / loop exception / dongle gone: stop sequence attempted, state cleared, loop ends");
}

// T4 no update for 3 s = 0.
TEST(rg01, t4_no_update_timeout) {
    Rg r;
    r.sessionStart(W_DEFAULT_SILENCE, true);
    r.event(300, [&] { r.eng.onRumble(0xFFFF, 0); });
    r.run(6000);
    const int64_t last = r.lastDriveRel();
    CHECK(r.anyDrive(300, 400));
    CHECK(last <= 300 + 3000 + 8);
    CHECK(!r.anyDrive(300 + 3000 + 9, 6000));
    const fake::Written* l = r.last57();
    CHECK(l != nullptr && allNeutral(*l));
    CHECK_EQ(r.count57(3500, 5990), 0);
    CHECK_EQ(r.eng.stats().get(SessionStats::RUMBLE_TIMEOUTS), 1);
    note("t4 timeout: last drive +" + std::to_string(last) + " ms");
}

// T6 idle noise proxy: isolated neutral 0x57 while idle. Mode 4 (W default) = 0; mode 1 (old ARBS-A default) fails.
TEST(rg01, t6_idle_no_isolated_neutral_frames) {
    CHECK_EQ(isolatedNeutrals(W_DEFAULT_SILENCE, false), 0);
    CHECK_EQ(isolatedNeutrals(W_DEFAULT_SILENCE, true), 0);
    const int m1 = isolatedNeutrals(Engine::SILENCE_KEEPALIVE_50, false);
    CHECK_MSG(m1 > 100, std::to_string(m1));
    note("t6 idle: mode 4 -> 0 isolated neutral frames (with and without silent PCM); mode 1 -> " + std::to_string(m1));
}
