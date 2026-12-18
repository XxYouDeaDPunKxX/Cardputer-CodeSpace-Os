#include "csos/ble_trial.hpp"
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <vector>

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);                      \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)
using namespace csos;
namespace {
constexpr SessionToken session{12, 34};
struct Port final : BleTrialPort {
    bool owned = false, failBegin = false, failClose = false, ready = true;
    unsigned begins = 0, closes = 0;
    std::uint32_t run = 0, advertisements = 0;
    std::vector<std::vector<std::uint8_t>> commands;
    std::deque<BleTrialEvent> events;
    bool begin(std::uint32_t value) override {
        ++begins;
        run = value;
        owned = true;
        return !failBegin;
    }
    bool close() override {
        ++closes;
        if (failClose)
            return false;
        owned = false;
        return true;
    }
    bool retained() const override { return owned; }
    std::int32_t error() const override { return -7; }
    bool available() override { return ready; }
    void send(const std::uint8_t *p, std::size_t n) override { commands.emplace_back(p, p + n); }
    bool receive(BleTrialEvent &event) override {
        if (events.empty())
            return false;
        event = events.front();
        events.pop_front();
        return true;
    }
    std::uint32_t reports() const override { return advertisements; }
    void ack(std::uint8_t status = 0, std::uint32_t epoch = 0) {
        CHECK(!commands.empty());
        const auto &p = commands.back();
        events.push_back({epoch ? epoch : run, std::uint16_t(p[1] | p[2] << 8), status, false});
    }
};
struct Case {
    Port port;
    BleTrial trial{port};
    std::uint32_t now = 100;
    void tick() { trial.tick(++now); }
    void acknowledge() {
        port.ack();
        tick();
    }
    void start() {
        const auto begins = port.begins;
        const auto first = port.commands.size();
        CHECK(trial.request(BleTrialCommand::Start, session, now));
        CHECK(trial.snapshot().status.phase == BleTrialPhase::Starting && port.begins == begins);
        tick();
        tick();
        acknowledge();
        tick();
        acknowledge();
        tick();
        acknowledge();
        CHECK(trial.snapshot().status.phase == BleTrialPhase::On);
        CHECK(port.commands[first] == std::vector<std::uint8_t>({1, 3, 12, 0}));
        CHECK(port.commands[first + 2] ==
              std::vector<std::uint8_t>({1, 11, 32, 7, 0, 80, 0, 48, 0, 0, 0}));
    }
    void scan() {
        CHECK(trial.request(BleTrialCommand::Scan, session, now));
        tick();
        acknowledge();
        CHECK(trial.snapshot().status.phase == BleTrialPhase::Scanning);
        CHECK(port.commands.back() == std::vector<std::uint8_t>({1, 12, 32, 2, 1, 1}));
    }
    void stop() {
        CHECK(trial.request(BleTrialCommand::Stop, session, now));
        tick();
        if (port.commands.back() == std::vector<std::uint8_t>({1, 12, 32, 2, 0, 1}))
            acknowledge();
        tick();
        CHECK(trial.snapshot().status.phase == BleTrialPhase::Off && !port.owned);
    }
};
void cycles_and_scan_expiry() {
    Case c;
    c.start();
    CHECK(!c.trial.request(BleTrialCommand::Start, session, c.now));
    c.scan();
    c.port.advertisements = 3;
    c.now += 15000;
    c.tick();
    c.tick();
    CHECK(c.trial.snapshot().status.phase == BleTrialPhase::Stopping && c.port.owned);
    c.acknowledge();
    CHECK(c.trial.snapshot().status.phase == BleTrialPhase::On);
    CHECK(c.trial.snapshot().status.scanCompleted && c.trial.snapshot().status.reports == 3);
    c.stop();
    c.start();
    c.stop();
    CHECK(c.port.begins == 2 && c.port.closes == 2);
}
void cancellation_and_session_identity() {
    Case c;
    CHECK(!c.trial.request(BleTrialCommand::Start, {0, 0}, c.now));
    CHECK(c.trial.request(BleTrialCommand::Start, session, c.now));
    CHECK(c.trial.request(BleTrialCommand::Stop, session, c.now));
    c.tick();
    CHECK(c.port.begins == 0 && c.trial.snapshot().status.phase == BleTrialPhase::Off);
    c.start();
    CHECK(!c.trial.request(BleTrialCommand::Scan, {12, 35}, c.now));
    c.trial.sessionClosed({12, 35});
    c.tick();
    CHECK(c.port.owned);
    c.scan();
    c.trial.sessionClosed(session);
    c.tick();
    c.tick();
    c.acknowledge();
    c.tick();
    CHECK(c.trial.snapshot().status.phase == BleTrialPhase::Off);
    Case d;
    d.start();
    const auto commands = d.port.commands.size();
    CHECK(d.trial.request(BleTrialCommand::Scan, session, d.now));
    CHECK(d.trial.request(BleTrialCommand::Stop, session, d.now));
    d.tick();
    CHECK(d.trial.snapshot().status.phase == BleTrialPhase::Off &&
          d.port.commands.size() == commands);
}
void unavailable_send_and_bad_completion() {
    Case c;
    c.port.ready = false;
    CHECK(c.trial.request(BleTrialCommand::Start, session, c.now));
    c.tick();
    c.tick();
    CHECK(c.port.commands.empty());
    c.now += 2000;
    c.tick();
    CHECK(c.trial.snapshot().status.phase == BleTrialPhase::RestartRequired &&
          c.trial.snapshot().timeouts == 1);
    CHECK(c.port.owned && !c.trial.request(BleTrialCommand::Start, session, c.now));
    Case d;
    d.start();
    d.scan();
    CHECK(d.trial.request(BleTrialCommand::Stop, session, d.now));
    d.tick();
    d.port.ack(0x0c);
    d.tick();
    CHECK(d.port.owned && d.port.closes == 0);
    CHECK(d.trial.snapshot().status.phase == BleTrialPhase::RestartRequired);
}
void stale_wrong_malformed_and_deadline() {
    Case c;
    c.start();
    CHECK(c.trial.request(BleTrialCommand::Scan, session, c.now));
    c.tick();
    c.port.ack(0, c.port.run + 1);
    c.tick();
    c.port.events.push_back({c.port.run, 0x0c03, 0, false});
    c.tick();
    CHECK(c.trial.snapshot().status.phase == BleTrialPhase::Starting);
    c.now += 2000;
    c.tick();
    CHECK(c.trial.snapshot().timeouts == 1 && c.port.closes == 0);
    Case d;
    d.start();
    d.port.events.push_back({d.port.run, 0, 0, true});
    d.tick();
    CHECK(d.trial.snapshot().malformed == 1 &&
          d.trial.snapshot().status.phase == BleTrialPhase::RestartRequired);
    Case e;
    e.start();
    e.now += 180000;
    e.tick();
    e.tick();
    CHECK(e.trial.snapshot().status.phase == BleTrialPhase::Off && !e.port.owned);
}
void native_failure_and_close_failure() {
    Case c;
    c.port.failBegin = true;
    CHECK(c.trial.request(BleTrialCommand::Start, session, c.now));
    c.tick();
    CHECK(c.trial.snapshot().status.phase == BleTrialPhase::StartFailed && !c.port.owned);
    Case d;
    d.start();
    d.port.failClose = true;
    CHECK(d.trial.request(BleTrialCommand::Stop, session, d.now));
    d.tick();
    CHECK(d.trial.snapshot().status.phase == BleTrialPhase::RestartRequired && d.port.owned);
}
void packet_validation() {
    const std::uint8_t complete[]{4, 14, 4, 1, 3, 12, 0};
    auto packet = decodeBleTrialPacket(complete, sizeof complete);
    CHECK(packet.hasCompletion && packet.completion.opcode == 0x0c03 &&
          packet.completion.status == 0);
    const std::uint8_t status[]{4, 15, 4, 12, 1, 12, 32};
    packet = decodeBleTrialPacket(status, sizeof status);
    CHECK(packet.hasCompletion && packet.completion.status == 12 &&
          packet.completion.opcode == 0x200c);
    const std::uint8_t advertisement[]{4, 62, 12, 2, 1, 0, 0, 1, 2, 3, 4, 5, 6, 0, 200};
    packet = decodeBleTrialPacket(advertisement, sizeof advertisement);
    CHECK(!packet.malformed && packet.reports == 1 && !packet.hasCompletion);
    for (std::size_t n = 0; n < sizeof advertisement; ++n)
        CHECK(decodeBleTrialPacket(advertisement, n).malformed);
    CHECK(decodeBleTrialPacket(nullptr, 7).malformed);
}
} // namespace
int main() {
    cycles_and_scan_expiry();
    cancellation_and_session_identity();
    unavailable_send_and_bad_completion();
    stale_wrong_malformed_and_deadline();
    native_failure_and_close_failure();
    packet_validation();
    std::puts("PASS BLE trial: cycles, bounds, stale/malformed HCI, cancellation and ownership");
}
