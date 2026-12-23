// Mission > Stop Mission Timer through the menu (KEROSENE_SIM_MTIMER=1): what it says when it can't work, a timed mission
// from its script's start to its end, tried again, and the ways the option goes off. The game's script engine is a
// stand-in (../script_engine.h), reached through ViceHook's functions as the real one is: patternFind on a page of "game
// code", scriptList, scriptStatics. How each mission's clock is found and held is in ../mission_timer_test.cpp.
#include "kerosene.h"
#include "../script_engine.h"
#include "workshop_harness.h"

#include <fstream>
#include <memory>

namespace ui {
int testPageByTitle(const char* title);
int testRowToggle(int menu, const char* key);
std::string testRowValue(int menu, const char* key);
}  // namespace ui
namespace remember { bool& enabled(); }

namespace {
using namespace scripts;

uint8_t* gCode = nullptr;  // a page of "game code"
constexpr size_t kCodeSize = 0x1000, kHeapsAt = 0x800;  // and in it, where the game keeps the two heaps' addresses
struct Thread { uint32_t id, name; uint8_t* statics; };
std::vector<Thread> gThreads;

std::vector<int> bytesOf(const char* pattern) {  // -1: any
    std::vector<int> v;
    for (const char* p = pattern; *p; ++p) {
        if (*p == ' ') continue;
        v.push_back(*p == '?' ? -1 : int(strtol(std::string(p, 2).c_str(), nullptr, 16)));
        while (p[1] && p[1] != ' ') ++p;
    }
    return v;
}
void* find(const char* pattern, int* count) {
    const std::vector<int> want = bytesOf(pattern);
    void* first = nullptr;
    int n = 0;
    for (size_t at = 0; at + want.size() <= kHeapsAt; ++at) {
        bool same = true;
        for (size_t i = 0; i < want.size() && same; ++i) same = want[i] < 0 || gCode[at + i] == want[i];
        if (!same) continue;
        if (!n++) first = gCode + at;
    }
    if (count) *count = n;
    return first;
}
// The code the pattern is of, at AT: it reads the two heaps' addresses, each relative to the end of the 4 bytes saying where.
void assemble(const builds::BuildData& b, size_t at) {
    const std::vector<int> bytes = bytesOf(b.scripts.heaps);
    for (size_t i = 0; i < bytes.size(); ++i) gCode[at + i] = uint8_t(bytes[i] < 0 ? 0 : bytes[i]);
    const int where[2] = {b.scripts.youngAt, b.scripts.oldAt};
    for (int i = 0; i < 2; ++i) put(gCode, at + size_t(where[i]), int32_t(kHeapsAt + size_t(i) * 8) - int32_t(at + size_t(where[i]) + 4));
}
int list(uint32_t* ids, uint32_t* names, int cap) {
    for (int i = 0; i < cap && i < int(gThreads.size()); ++i) ids[i] = gThreads[size_t(i)].id, names[i] = gThreads[size_t(i)].name;
    return int(gThreads.size());
}
void* statics(uint32_t id, uint32_t script) {
    for (const Thread& t : gThreads) if (t.id == id && !script) return t.statics;
    return nullptr;
}
}  // namespace

bool missionTimerTest(WsHarness& h) {
    bool known = false;
    const builds::BuildData& b = builds::find(getGameVersion(), &known);
    const builds::TimedMission& airport = b.timed[0];  // VCIA Takedown: 5 minutes
    gCode = pages(kCodeSize);
    Engine e(0x80000, 0x100000);
    const Program shared = program(b.scripts.shared, 0x7000);
    const Program own = program(joaat(airport.script), 0x200, &shared, b.scripts.shared);
    put(gCode, kHeapsAt, address(e.young.base) + 0x1230);  // somewhere in each, as the game has it
    put(gCode, kHeapsAt + 8, address(e.old.base) + 0x4560);
    const std::vector<Thread> others = {{11, joaat("main"), pages(0x1000)}, {12, joaat("shop_controller"), pages(0x1000)}};
    auto startUp = [&](uint8_t* to) { put(to, 0x10, address(e.make(e.old, own.type(0x0D), 16))); };  // its static fields are set

    h.attach();
    remember::enabled() = true;
    auto noted = [&](const std::string& s, size_t from) { for (size_t i = from; i < h.notes->size(); ++i) if ((*h.notes)[i].find(s) != std::string::npos) return true; return false; };
    auto logged = [&](const std::string& s, size_t from) { for (size_t i = from; i < h.logs->size(); ++i) if ((*h.logs)[i].find(s) != std::string::npos) return true; return false; };
    std::unique_ptr<Played> clock;
    bool failed = false;
    auto play = [&](double seconds) {
        for (int i = 0; i < int(seconds * 60); ++i) {
            h.frames(1);
            e.now = MISC::GET_GAME_TIMER();
            failed = failed || (clock && clock->started && clock->left(0) <= 0);  // as the mission's script looks every frame
        }
    };
    auto enter = [&](const char* row) { const bool ok = h.select(row, 40); h.tap(VK_RETURN); play(0.1); return ok; };
    const char* const kRow = "Stop Mission Timer";
    const int page = ui::testPageByTitle("Mission");
    auto on = [&] { return ui::testRowToggle(page, kRow) == 1; };
    auto status = [&] { return ui::testRowValue(page, "Mission Timer"); };
    auto stopped = [&](int seconds) {  // it says so, and the mission's clock says the same (a second either way: it's cut to seconds)
        const int left = clock->left(0);
        for (int s = seconds - 2; s <= seconds; ++s)
            if (status() == util::fmt("Stopped at %d:%02d", s / 60, s % 60) && std::abs(left / 1000 - s) <= 1) return true;
        return false;
    };

    printf("== Mission > Stop Mission Timer\n");
    h.tap(VK_F7); h.frames(10);
    h.check(h.open("Mission") && page >= 0 && !on() && status() == "-", "Mission has it, off");
    const std::vector<std::string> rows = h.labels();
    h.check(rows.size() > 2 && rows[0].find("Force Mission Fail") == 0 && rows[1].find(kRow) == 0 && rows[2].find("Mission Timer") == 0,
            "below Force Mission Fail, which is still the first row: " + (rows.empty() ? std::string("no rows") : rows[0]));
    size_t n = h.notes->size();
    h.check(enter(kRow) && !on() && noted("Stop Mission Timer isn't available: needs ViceHook 0.19.0 or later", n), "an older ViceHook: it says so and stays off");
    simVhExports()["patternFind"] = reinterpret_cast<FARPROC>(&find);
    simVhExports()["scriptList"] = reinterpret_cast<FARPROC>(&list);
    simVhExports()["scriptStatics"] = reinterpret_cast<FARPROC>(&statics);
    n = h.notes->size();
    h.check(enter(kRow) && !on() && noted("isn't available: the script code isn't where 1.0.2.1 has it", n), "code that isn't the game's: the same");
    assemble(b, 0x100);
    assemble(b, 0x300);
    n = h.notes->size();
    h.check(enter(kRow) && !on() && noted("isn't available: the script code isn't where 1.0.2.1 has it", n), "or that's there twice");
    memset(gCode + 0x300, 0, 0x100);
    gThreads = others;
    n = h.notes->size();
    h.check(enter(kRow) && on() && h.notes->size() == n, "the game's code found: on");
    play(3);
    h.check(status() == "No timed mission", "no mission with a time limit: " + status());

    printf("-- a mission with a time limit\n");
    size_t l = h.logs->size();
    uint8_t* fields = pages(0x1000);
    gThreads.push_back({40, joaat(airport.script), fields});
    play(3);
    h.check(status() == "Not running" && !logged("looking for its clock", l), "its script starts up: " + status());
    startUp(fields);
    clock = std::make_unique<Played>(e, airport.clock[0], own, shared, b.scripts.stopwatch);
    play(12);
    h.check(status() == "Not running" && logged("airportheistfinale runs: looking for its clock", l) && logged("no clock runs yet (1 objects", l), "before its timer starts: " + status());
    n = h.notes->size();
    clock->start(60000);
    play(2);
    h.check(stopped(60) && noted("Mission timer stopped at 0:59", n) && logged("held with ", l), "the timer starts, and stands: " + status());
    n = h.notes->size();
    play(65);
    h.check(!failed && stopped(60), "65 seconds later the minute isn't over: " + status());
    h.check(h.notes->size() == n, "and it was said once");
    clock->move(1);
    play(3);
    h.check(!failed && stopped(60), "nor when the script engine has moved it: " + status());

    printf("-- off, on, and the mission tried again\n");
    const int before = clock->left(0);
    h.check(enter(kRow) && !on() && status() == "-", "off");
    play(10);
    h.check(std::abs(before - 10000 - clock->left(0)) < 500, util::fmt("it goes on from there: %.1f s after 10", clock->left(0) / 1000.0));
    n = h.notes->size();
    h.check(enter(kRow) && on(), "on again");
    play(5);
    h.check(!failed && stopped(49) && noted("Mission timer stopped at 0:4", n), "and it stands again: " + status());
    gThreads = others;
    clock.reset();  // it stays in memory as it was, still running
    l = h.logs->size();
    play(2);
    h.check(status() == "No timed mission" && logged("airportheistfinale is over", l), "the mission is over: " + status());
    fields = pages(0x1000);
    startUp(fields);
    gThreads.push_back({57, joaat(airport.script), fields});
    clock = std::make_unique<Played>(e, airport.clock[0], own, shared, b.scripts.stopwatch);
    n = h.notes->size();
    play(4);
    h.check(status() == "Not running" && h.notes->size() == n, "tried again: nothing about the first try's timer: " + status());
    clock->start(30000);
    play(35);
    h.check(!failed && stopped(30) && noted("Mission timer stopped at 0:29", n), "the new one's stands: " + status());
    clock->end();
    play(2);
    h.check(status() == "Not running" && clock->number(0) == 0, "the mission stops its timer: left at that: " + status());
    clock->start(180000);
    play(2);
    h.check(stopped(180), "and starts it with 3 minutes for the next part: " + status());

    printf("-- the ways it goes off\n");
    play(2);  // settings are written once a second
    bool kept = false;
    { std::ifstream in(h.root + "mods/Kerosene/settings.ini"); for (std::string line; std::getline(in, line);) kept = kept || line.find("Mission Timer") != std::string::npos; }
    h.check(!kept, "Remember Options doesn't keep it for the next session");
    h.tap(VK_BACK); h.frames(3);
    const int left = clock->left(0);
    h.check(h.open("Settings") && h.select("Turn Everything Off", 80), "Settings > Turn Everything Off");
    h.tap(VK_RETURN);
    play(5);
    h.check(!on() && std::abs(left - 5000 - clock->left(0)) < 2000, util::fmt("off with the rest, and the timer goes on: %.1f s, was %.1f", clock->left(0) / 1000.0, left / 1000.0));

    printf("-- Force Mission Fail, beside it\n");
    h.tap(VK_BACK); h.frames(3);
    const bool there = h.open("Mission") && h.select("Force Mission Fail", 40);
    h.tap(VK_RETURN); h.frames(2);
    const int armed = ENTITY::GET_ENTITY_HEALTH(game::me());
    h.tap(VK_RETURN); h.frames(2);
    h.check(there && armed > 0 && ENTITY::GET_ENTITY_HEALTH(game::me()) == 0, util::fmt("works as before: the first press only arms it (health %d), the second gets you wasted", armed));
    simVhExports().clear();
    return true;
}
