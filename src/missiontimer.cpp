// Kerosene - Stop Mission Timer (Mission): the time limit of the mission you're in stands still. On the engine (core.h +
// engine.h only, no hook code; see ENGINE.md). mission_timer.h has how a mission's clock is found and held.
//
// It works in the missions of builds/b1794606036.h, which are the ones that fail when a time limit runs out, and in the
// borescope and drill minigames. Races and score attacks count time too, but they end by it, so they're left alone.
//
// Not remembered between sessions: a mission may count on its clock, and an option forgotten from last week is the last
// thing you'd look at. Off, the clock goes on from where it stood.
#include "core.h"
#include "engine.h"

namespace missiontimer {
namespace {
namespace clocks = engine::missiontimer;

constexpr double kSameClock = 5.0;  // seconds: held again within this, it's no news

bool g_on = false;
clocks::State g_now;
double g_heldAt = -1e9;

std::string left(int ms) { return util::fmt("%d:%02d", ms / 60000, ms / 1000 % 60); }

std::string status() {
    if (!g_on) return "-";
    if (g_now.held) return util::fmt(i18n::tr("Stopped at %s").c_str(), left(g_now.leftMs).c_str());
    return i18n::tr(g_now.mission ? "Not running" : "No timed mission");
}

void switched() {
    std::string why;
    if (g_on && !clocks::available(&why)) {
        g_on = false;
        util::notify("Stop Mission Timer isn't available: %s", i18n::tr(why).c_str());
        return;
    }
    if (!g_on) clocks::letGo();
    g_now = {};
    g_heldAt = -1e9;
    util::log("mission timer: %s", g_on ? "on" : "off");
}
}  // namespace

void addItems(int missionMenu) {
    ui::get(missionMenu)
        .toggle("Stop Mission Timer", &g_on,
                "Stops the clock of the missions that fail when time runs out, and of the safe and drill minigames. It "
                "goes on from there when you turn this off. Not for races. If a mission gets stuck, turn this off.",
                switched)
        .exp()
        .noSave()
        .info("Mission Timer", "What Stop Mission Timer is doing in the mission you're in.", status);
}

void tick(double now) {
    if (!g_on) return;
    g_now = clocks::hold();
    if (!g_now.held) return;
    if (now - g_heldAt > kSameClock) util::notify("Mission timer stopped at %s", left(g_now.leftMs).c_str());
    g_heldAt = now;
}

void off() {
    if (!g_on) return;
    g_on = false;
    switched();
}

}  // namespace missiontimer
