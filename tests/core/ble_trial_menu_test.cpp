#include "csos/local_navigation.hpp"
#include "csos/local_navigation_view.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x);                                   \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)
using namespace csos;
int main() {
    MenuContext context{17, true, true, true};
    LocalNavigation ordinary;
    ordinary.open(true);
    CHECK(ordinary.count() == 5);
    LocalNavigation nav(false, true);
    nav.open(false);
    CHECK(nav.count() == 5);
    nav.open(true);
    CHECK(nav.count() == 6 && nav.item(5, context).child == MenuPage::BleTest);
    LocalKeys keys;
    auto press = [&](Key key) {
        return nav.accept(keys.accept({0, key, KeyEdge::Down}), nav.snapshot(context), context);
    };
    for (unsigned n = 0; n < 5; ++n) {
        press(Key::Tab);
        keys.accept({0, Key::Tab, KeyEdge::Up});
    }
    press(Key::Enter);
    keys.accept({0, Key::Enter, KeyEdge::Up});
    CHECK(nav.page() == MenuPage::BleTest && nav.count() == 3);
    CHECK(nav.item(0, context).enabled && !nav.item(1, context).enabled &&
          !nav.item(2, context).enabled);
    CHECK(press(Key::Enter).action == LocalAction::BleTrialStart);
    context.bleTrial.phase = BleTrialPhase::On;
    CHECK(!nav.item(0, context).enabled && nav.item(1, context).enabled &&
          nav.item(2, context).enabled);
    auto old = nav.snapshot(context);
    ++context.generation;
    LocalKey enter;
    enter.event = {0, Key::Enter, KeyEdge::Down};
    CHECK(nav.accept(enter, old, context).action == LocalAction::None);
    context.bleTrial.phase = BleTrialPhase::Scanning;
    CHECK(!nav.item(1, context).enabled && nav.item(2, context).enabled);
    context.bleTrial.phase = BleTrialPhase::RestartRequired;
    auto view = menuView(nav, context);
    CHECK(view.rowCount == 4 && std::strcmp(view.rows[3].label, "Restart required") == 0);
    CHECK(std::strcmp(view.notice, "Restart required; see USB log") == 0);
    for (unsigned n = 0; n < 3; ++n)
        CHECK(!view.rows[n].enabled);
    context.bleTrial = {BleTrialPhase::On, 7, true};
    view = menuView(nav, context);
    CHECK(std::strcmp(view.rows[3].label, "Scan done: 7") == 0 && !view.rows[3].selected);
    CHECK(std::strstr(view.notice, "7 reports") && std::strstr(view.notice, "Scan finished"));
    context.bleTrial.phase = BleTrialPhase::Off;
    view = menuView(nav, context);
    CHECK(std::strstr(view.rows[3].label, "Off") && std::strstr(view.rows[3].label, "7"));
    context.inSession = false;
    for (unsigned n = 0; n < 3; ++n)
        CHECK(!nav.item(n, context).enabled);
    std::puts("PASS diagnostic BLE menu: gated entry, actions, stale context, persistent results");
}
