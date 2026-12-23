// Kerosene - Stop Mission Timer's search and hold (src/mission_timer.h) on made-up scripts, without the game.
//
// g++:  g++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread -Isrc tests/mission_timer_test.cpp -o build/mission_timer_test
// MSVC: cl /nologo /std:c++17 /O2 /EHsc /W4 /Isrc tests\mission_timer_test.cpp /Fe:build\mission_timer_test.exe
//
// The memory is laid out as the game's script engine has it (script_engine.h). Every clock of every timed mission in the
// build table is played on it, with the sums the mission's own script does, 60 frames a second and Kerosene on every
// third. Checked: the clock stands still and goes on from there; what the mission does with it itself (a new limit, a
// pause, the end) stays done; an object the collector moves is found again with nothing lost; nothing else in the heaps
// is ever written, whatever is in the memory a clock used to be in; and a clock that another thread is changing is never
// written over.
#include "script_engine.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

using namespace scripts;

static int g_fail = 0, g_pass = 0;
static std::string g_case;
#define CHECK(c, ...) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL %s: ", g_case.c_str()); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

// Everything in the heaps but the clock's own numbers, to see that nothing else changes.
static uint64_t sum(const Engine& e, const Played& p) {
    uint64_t h = 1469598103934665603ull;
    for (const Heap* heap : {&e.young, &e.old})
        for (size_t at = 0; at < heap->size; at += 4) {
            const uint8_t* q = heap->base + at;
            bool own = false;
            for (int i = 0; i < 2; ++i) own = own || (p.has(i) && static_cast<const volatile void*>(q) == &p.number(i));
            h = (h ^ (own ? 0u : get<uint32_t>(q, 0))) * 1099511628211ull;
        }
    return h;
}

struct Stage {
    const builds::BuildData& build;
    const builds::TimedMission& mission;
    Program shared, own;
    uint8_t* statics;
    Engine e;
    mtimer::Keeper keeper;
    int frames = 0;

    Stage(const builds::BuildData& b, const builds::TimedMission& m, const Program& sharedProgram, size_t young, size_t old)
        : build(b), mission(m), shared(sharedProgram), own(program(joaat(m.script), 0x200, &shared, b.scripts.shared)),
          statics(pages(0x1000)), e(young, old) {
        put(statics, 0x00, uint64_t(0x1234));                                          // not an object
        put(statics, 0x08, address(e.make(e.old, shared.type(0x44), 16)));             // another script's
        put(statics, 0x10, address(e.make(e.old, own.type(0x0D), 16)));                // its own
    }
    bool start(int32_t since = INT32_MIN) { return keeper.start(build, mission, joaat(mission.script), address(statics), since); }
    void tick() {
        uint64_t at[2];
        e.heaps(at);
        keeper.tick(e.now, at);
    }
    // Plays SECONDS of the mission; each(): after every frame, as the mission's next one finds the clock.
    template <class Each> void play(Played& p, double seconds, bool held, Each each) {
        for (int i = 0; i < int(seconds * 60); ++i) {
            const int32_t ms = 16 + (++frames % 3 != 0);  // 60 a second
            e.now += ms;
            p.frame(ms);
            if (held && frames % 3 == 0) tick();
            each();
        }
    }
};

static bool around(int32_t a, int32_t b, int32_t by) { return std::abs(a - b) <= by; }
constexpr int32_t kTick = 51;    // ms between two ticks: what a held clock can be ahead by, till the next one
constexpr int32_t kFound = 1600; // ms: a clock is found, or found again, within this

// ---- one clock of one mission ---------------------------------------------------------------------------------------------
static void playClock(const builds::BuildData& b, const builds::TimedMission& m, const builds::MissionClock& c, const Program& shared) {
    Stage s(b, m, shared, 0x80000, 0x100000);
    Played p(s.e, c, s.own, s.shared, b.scripts.stopwatch);
    auto lefts = [&](int32_t from, int32_t to) {
        for (int i = 0; i < 2; ++i) if (p.has(i) && (p.left(i) < from || p.left(i) > to)) return false;
        return true;
    };
    auto nothing = [] {};
    int32_t shown = 0;
    // The mission's own limit where the clock tells it, else the table's.
    const bool fixed = c.limitAt < 0 && (c.field[0].kind == Clock::Start || c.field[0].kind == Clock::Stopwatch);
    const int32_t limit = fixed || c.limit < 100000 ? c.limit : 100000;

    // Off: it runs. On: it's found, and stands still for longer than the whole limit.
    p.start(limit);
    s.play(p, 5, false, nothing);
    CHECK(lefts(limit - 5010, limit - 4990), "the clock runs by itself: %d of %d ms", p.left(0), limit);
    CHECK(s.start(), "the mission's script is recognized");
    CHECK(!s.keeper.held(&shown), "nothing held before the first tick");
    s.play(p, kFound / 1000.0, true, nothing);
    CHECK(s.keeper.held(&shown) && around(shown, limit - 5000, kFound) && shown < limit - 4990, "found and held: %d ms", shown);
    const int32_t stands = shown;
    bool still = true;
    s.play(p, limit / 1000.0 + 30, true, [&] { still = still && lefts(stands - kTick, stands); });
    CHECK(still, "it stands still for longer than its limit (now %d, held at %d)", p.left(0), stands);
    CHECK(s.keeper.held(&shown) && shown == stands, "and the menu says so: %d", shown);

    // Off again: it goes on from there.
    s.keeper.stop();
    s.play(p, 3, false, nothing);
    CHECK(lefts(stands - 3000 - 2 * kTick, stands - 3000 + kTick), "let go, it goes on from there: %d", p.left(0));
    CHECK(!s.keeper.held(&shown), "nothing held any more");

    // The mission sets it anew, again and again: it's held where the mission put it.
    CHECK(s.start(), "on again");
    s.play(p, kFound / 1000.0, true, nothing);
    for (int32_t part : {1, 2, 3, 1}) {
        const int32_t anew = fixed ? limit : limit / part;
        p.start(anew);
        s.play(p, 1, true, nothing);
        CHECK(lefts(anew - 2 * kTick, anew) && s.keeper.held(&shown) && around(shown, anew, 2 * kTick), "a new limit of %d ms: held at %d", anew, shown);
    }

    // The collector moves the object: at most the time to find it again is lost, and then given back.
    for (int what : {0, 1, 2, 3, 0, 1, 2, 3, 3, 0}) {
        CHECK(s.keeper.held(&shown), "held before the move");
        const int32_t before = shown;
        p.move(what);
        if (what == 1) s.e.litter(s.e.young, 0x8000);
        still = true;
        s.play(p, kFound / 1000.0, true, [&] { still = still && lefts(before - kFound - kTick, before) && s.keeper.held(&shown); });
        CHECK(still, "moved (%d): never far off, and still held", what);
        still = true;
        s.play(p, 5, true, [&] { still = still && lefts(before - kTick, before); });
        CHECK(still && s.keeper.held(&shown) && shown == before, "moved (%d): back where it stood: %d, was %d", what, shown, before);
        // The mission starts it anew in the new copy, with less time gone by than in the old ones, and it's moved again.
        if (what != 0) continue;
        p.start(limit);
        s.play(p, 2, true, nothing);
        CHECK(s.keeper.held(&shown) && around(shown, limit, 2 * kTick), "moved and set anew: held at %d", shown);
        const int32_t fresh = shown;
        p.move(0);
        s.play(p, kFound / 1000.0, true, nothing);
        CHECK(lefts(fresh - kTick, fresh) && s.keeper.held(&shown) && shown == fresh, "moved, set anew and moved: %d, was %d", p.left(0), fresh);
    }

    // The end of it: never written again, and nothing else ever is.
    p.end();
    s.play(p, 1, true, nothing);
    const int32_t rest[2] = {p.has(0) ? p.number(0) : 0, p.has(1) ? p.number(1) : 0};
    CHECK(!s.keeper.held(&shown), "ended, with old copies about: not held");
    clean(p);
    const uint64_t all = sum(s.e, p);
    s.play(p, 10, true, nothing);
    CHECK(!s.keeper.held(&shown), "ended: not held");
    CHECK((!p.has(0) || p.number(0) == rest[0]) && (!p.has(1) || p.number(1) == rest[1]), "ended: left alone");
    CHECK(sum(s.e, p) == all, "nothing is written any more");
    p.start(limit);
    s.play(p, 1, true, nothing);
    CHECK(lefts(limit - 2 * kTick, limit) && s.keeper.held(&shown), "and started again: held");
    const uint64_t one = sum(s.e, p);
    s.play(p, 10, true, nothing);
    CHECK(sum(s.e, p) == one, "nothing but the clock is written while it's held");

    // Numbers that are no clock with that limit: left alone.
    p.end();
    s.play(p, 1, true, nothing);
    p.start(limit);
    for (int32_t odd : {-1, 0, -s.e.now, INT32_MIN, INT32_MAX, s.e.now + 5 * c.limit, s.e.now - 5 * c.limit}) {
        for (int i = 0; i < 2; ++i) if (p.has(i)) p.number(i) = odd;
        s.tick();
        s.tick();
        CHECK((!p.has(0) || p.number(0) == odd) && (!p.has(1) || p.number(1) == odd) && !s.keeper.held(&shown), "the number %d: left alone", odd);
    }
    if (c.limitAt >= 0) {
        p.start(limit);
        for (int32_t odd : {-5, 0, c.limit + 1, INT32_MAX}) {
            put(p.object, size_t(8 + c.limitAt), odd);
            const int32_t n = p.number(0);
            s.play(p, 0.5, true, nothing);
            CHECK(p.number(0) == n, "a limit of %d: left alone", odd);
        }
    }

    // One of the game's stopwatches, paused by the mission: left alone, and held where it was once it goes on.
    if (c.field[0].kind == Clock::Stopwatch) {
        p.start(limit);
        s.play(p, 1, true, nothing);
        put(p.to[0], 0x10, s.e.now);
        put(p.to[0], 0x08, uint32_t(3));
        const int32_t began = p.number(0), left = p.left(0);
        s.play(p, 20, true, nothing);
        CHECK(p.number(0) == began && p.left(0) == left, "paused: left alone");
        p.number(0) = s.e.now - (get<int32_t>(p.to[0], 0x10) - began);
        put(p.to[0], 0x10, 0);
        put(p.to[0], 0x08, uint32_t(1));
        s.play(p, 20, true, nothing);
        CHECK(lefts(left - 2 * kTick, left), "going on: held at %d, was %d", p.left(0), left);
    }
}

// ---- what doesn't depend on the clock's kind ----------------------------------------------------------------------------------
static void notItsScript(const builds::BuildData& b, const Program& shared) {
    const builds::TimedMission& m = b.timed[1];
    const uint32_t name = joaat(m.script);
    Stage s(b, m, shared, 0x80000, 0x80000);
    uint8_t* empty = pages(0x1000);
    CHECK(!s.keeper.start(b, m, name, address(empty), 0) && !s.keeper.started(), "no static fields set yet: not started");
    CHECK(!s.keeper.start(b, m, name, 0, 0) && !s.keeper.start(b, m, name, 0x10000, 0), "no static fields at all: not started");
    CHECK(!s.keeper.start(b, m, name + 1, address(s.statics), 0), "another script's static fields: not started");
    put(s.own.types, size_t(m.clock[0].type) * 0x88 + 0x1C, uint32_t(0x7777));
    CHECK(!s.start(), "a type that isn't where it should be: not started");
    put(s.own.types, size_t(m.clock[0].type) * 0x88 + 0x1C, uint32_t(m.clock[0].type));
    CHECK(s.start(), "as it should be: started");
    put(s.own.self, 0x838, uint32_t(0x1234));
    CHECK(!s.start(), "the shared script not used: not started");
    int32_t ms = 0;
    s.tick();
    CHECK(!s.keeper.held(&ms), "and not started, a tick does nothing");
}

// The heist and the minigame in it: both stand still, and the menu shows the one that began last.
static void minigame(const builds::BuildData& b, const Program& shared) {
    const builds::TimedMission& m = b.timed[1];
    Stage s(b, m, shared, 0x80000, 0x100000);
    Played heist(s.e, m.clock[0], s.own, s.shared, b.scripts.stopwatch);
    Played safe(s.e, m.clock[1], s.own, s.shared, b.scripts.stopwatch);
    heist.start(650000);
    CHECK(s.start(), "started");
    int32_t ms = 0;
    s.play(safe, 3, true, [] {});
    CHECK(s.keeper.held(&ms) && ms > 640000 && ms <= 650000, "the heist's clock: %d", ms);
    safe.start(100000);
    s.play(safe, 60, true, [] {});
    CHECK(s.keeper.held(&ms) && around(ms, 100000, 2 * kTick) && around(safe.left(0), 100000, 2 * kTick), "the minigame's clock is shown: %d", ms);
    CHECK(heist.left(0) > 640000, "and the heist's stands too: %d", heist.left(0));
    safe.started = false;  // done: its number stays as it is
    s.play(safe, 10, true, [] {});
    CHECK(s.keeper.held(&ms) && ms > 640000 && heist.left(0) > 640000, "done, it's the heist's again: %d", ms);
    Played drill(s.e, m.clock[2], s.own, s.shared, b.scripts.stopwatch);
    drill.start(60000);
    s.play(drill, 30, true, [] {});
    CHECK(s.keeper.held(&ms) && around(ms, 60000, 1600) && around(drill.left(0), ms, 2 * kTick), "the drill's: %d", ms);
    drill.end();
    s.play(drill, 1, true, [] {});
    CHECK(s.keeper.held(&ms) && ms > 640000 && heist.left(0) > 640000, "over, it's the heist's: %d", ms);
    // A part of the heist ends: the script takes what it took off the limit, and starts the stopwatch over.
    const int32_t was = heist.left(0);
    heist.start(was);
    s.play(safe, 60, true, [] {});
    CHECK(around(heist.left(0), was, 2 * kTick) && s.keeper.held(&ms) && around(ms, was, 2 * kTick), "the next part goes on with what was left: %d of %d", ms, was);
}

// A mission tried again leaves its old object behind, with a clock that looks as if it ran: the new one isn't mixed up with it.
static void oldCopy(const builds::BuildData& b, const Program& shared) {
    for (size_t k : {size_t(0), size_t(2), size_t(3), size_t(4), size_t(5), size_t(6)}) {
        const builds::TimedMission& m = b.timed[k];
        g_case = std::string("an old copy, ") + m.script;
        Stage s(b, m, shared, 0x80000, 0x100000);
        Played old(s.e, m.clock[0], s.own, s.shared, b.scripts.stopwatch);
        const int32_t limit = m.clock[0].limit;
        old.start(limit);
        s.play(old, limit / 2000.0, false, [] {});
        Played now(s.e, m.clock[0], s.own, s.shared, b.scripts.stopwatch);
        CHECK(s.start(s.e.now), "started");
        int32_t ms = 0;
        s.play(now, 5, true, [] {});
        CHECK(!s.keeper.held(&ms), "the new try's clock doesn't run yet, and the old one's isn't shown: %d", ms);
        now.start(limit);
        s.play(now, limit / 1000.0 + 5, true, [] {});
        CHECK(now.left(0) > limit - 2 * kTick && now.left(0) <= limit, "the new clock stands where it was found: %d of %d", now.left(0), limit);
        CHECK(s.keeper.held(&ms) && around(ms, limit, 2 * kTick), "and is the one shown: %d", ms);
        s.keeper.stop();
        CHECK(s.start(), "and with the option switched on in the middle of it");
        s.play(now, 5, true, [] {});
        CHECK(s.keeper.held(&ms) && ms > limit - kFound - 2 * kTick && around(now.left(0), ms, kTick), "shown too: %d", ms);
    }
}

// Breakfast Run has a minute for one part and 12.5 seconds for the next, with an old copy of its object still about: the
// menu goes by the start it keeps beside the deadline, not by which runs out last.
static void shortStage(const builds::BuildData& b, const Program& shared) {
    const builds::TimedMission& m = b.timed[2];
    Stage s(b, m, shared, 0x80000, 0x100000);
    Played p(s.e, m.clock[0], s.own, s.shared, b.scripts.stopwatch);
    p.start(60000);
    s.play(p, 10, false, [] {});
    p.move(0);
    p.start(12500);
    CHECK(s.start(), "started");
    int32_t ms = 0;
    s.play(p, 60, true, [] {});
    CHECK(s.keeper.held(&ms) && around(ms, 12500, kFound) && around(p.left(0), ms, kTick), "the short part's clock: %d, shown %d", p.left(0), ms);
    p.start(60000);
    s.play(p, 1, true, [] {});
    p.start(12500);
    s.play(p, 60, true, [] {});
    CHECK(s.keeper.held(&ms) && around(ms, 12500, 2 * kTick) && around(p.left(0), ms, kTick), "and again, while on: %d, shown %d", p.left(0), ms);
}

// A long mission: the object is moved more often than copies are kept track of, some 40 old ones of clocks that stood at
// other times are about at once, and now and then the memory they're in is used again.
static void manyMoves(const builds::BuildData& b, const Program& shared) {
    const builds::TimedMission& m = b.timed[0];
    Stage s(b, m, shared, 0x80000, 0x200000);
    Played p(s.e, m.clock[0], s.own, s.shared, b.scripts.stopwatch);
    CHECK(s.start(), "started");
    int32_t ms = 0, stands = 0;
    int off = 0;
    for (int i = 0; i < 150; ++i) {
        if (i % 3 == 0) {
            p.start(300000);
            s.play(p, 0.2 * (i % 20), false, [] {});
            s.play(p, kFound / 1000.0, true, [] {});
            off += !s.keeper.held(&stands);
        }
        p.move(0);
        if (p.behind.size() > 40) clean(p);
        s.play(p, kFound / 1000.0, true, [] {});
        off += !(s.keeper.held(&ms) && ms == stands && p.left(0) <= stands && p.left(0) >= stands - kTick);
    }
    CHECK(off == 0, "%d of 150 times it wasn't held where it stood", off);
    CHECK(s.keeper.objects() <= mtimer::kMaxFound, "%d kept track of", int(s.keeper.objects()));
}

// Memory that isn't there is neither read nor written, and nothing crashes: on Windows that's what the guards are for.
static void noMemory() {
    const uint64_t record = 0;
    uint32_t hits[mtimer::kMaxHits];
    std::vector<mtimer::Range> heap;
    for (const uint64_t at : {uint64_t(0), uint64_t(0x1000), uint64_t(1) << 63}) {
        uint64_t v = 0;
        const unsigned long long where = at;
        CHECK(!mtimer::peek(at, &v, sizeof v), "read at %llX", where);
        CHECK(!mtimer::swap32(at, 0, 6), "written at %llX", where);
        CHECK(mtimer::scan(uintptr_t(at), 0x1000, &record, 1, hits) == 0, "searched at %llX", where);
        mtimer::regionsOf(at, &heap);
        CHECK(heap.empty(), "a heap at %llX", where);
    }
}

// The script on a thread of its own, ending its clock just when it's being held: once it has, the clock stays ended.
static void anotherThread(const builds::BuildData& b, const Program& shared) {
    const builds::TimedMission& m = b.timed[0];
    Stage s(b, m, shared, 0x4000, 0x4000);  // small, for many ticks
    Played p(s.e, m.clock[0], s.own, s.shared, b.scripts.stopwatch);
    p.start(300000);
    put(s.statics, 0x18, int32_t(5));
    CHECK(!mtimer::swap32(address(s.statics) + 0x18, 4, 6) && get<int32_t>(s.statics, 0x18) == 5, "a number that has changed isn't written");
    CHECK(mtimer::swap32(address(s.statics) + 0x18, 5, 6) && get<int32_t>(s.statics, 0x18) == 6, "one that hasn't is");
    CHECK(s.start(), "started");
    std::atomic<bool> stop{false};
    std::atomic<int32_t> now{s.e.now};
    std::atomic<int> ends{0}, broken{0}, ticks{0};
    std::thread script([&] {
        std::atomic<int32_t>& number = *reinterpret_cast<std::atomic<int32_t>*>(const_cast<int32_t*>(&p.number(0)));
        std::mt19937 rng(1);
        auto nextTick = [&] { for (const int t = ticks; ticks == t && !stop;) {} };
        while (!stop) {
            const int32_t mine = now.load() - 1000;
            number.store(mine);
            while (number.load() == mine && !stop) {}                    // until it's held,
            for (uint32_t i = rng() % 20000; i--;) std::atomic_signal_fence(std::memory_order_seq_cst);  // and at any moment after
            number.store(0);
            nextTick();
            nextTick();
            broken += number.load() != 0 && !stop;
            ++ends;
        }
    });
    uint64_t at[2];
    s.e.heaps(at);
    const auto from = std::chrono::steady_clock::now();  // about a second; longer on a busy machine
    while (ends < 5000 && std::chrono::steady_clock::now() - from < std::chrono::seconds(60)) {
        now += 1;
        s.keeper.tick(now, at);
        ++ticks;
    }
    stop = true;
    script.join();
    CHECK(broken == 0 && ends >= 5000, "%d of %d ends written over", broken.load(), ends.load());
    std::printf("  another thread: ended %d times in %d ticks, written over %d times\n", ends.load(), ticks.load(), broken.load());
}

// Both heaps at the game's size: how long a tick takes, and that a clock at the very end is found in a second.
static void fullSize(const builds::BuildData& b, const Program& shared) {
    const builds::TimedMission& m = b.timed[1];
    Stage s(b, m, shared, 0x200000, 0x1000000);
    s.e.old.used = s.e.old.size - 0x2000;
    Played p(s.e, m.clock[0], s.own, s.shared, b.scripts.stopwatch);
    p.move(1);
    p.start(650000);
    CHECK(s.start(), "started");
    int32_t ms = 0;
    int ticks = 0;
    while (ticks < 200 && !s.keeper.held(&ms)) { s.e.now += 50; s.tick(); ++ticks; }
    CHECK(ticks <= 24, "the end of the last heap is reached in %d ticks", ticks);
    const auto from = std::chrono::steady_clock::now();
    for (int i = 0; i < 400; ++i) { s.e.now += 50; s.tick(); }
    const double each = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count() / 400;
    std::printf("  full size: found in %d ticks, %.3f ms a tick, %d KB a pass\n", ticks, each, int(s.keeper.searched() / 1024));
    CHECK(s.keeper.searched() == 0x1200000 && s.keeper.held(&ms) && ms > 640000, "both heaps searched, and it's held: %d", ms);
}

int main() {
    bool known = false;
    const builds::BuildData& b = builds::find(1794606036u, &known);
    CHECK(known && !b.timed.empty() && b.scripts.shared && b.scripts.stopwatch && *b.scripts.heaps, "the build's table has the timed missions");
    const Program shared = program(b.scripts.shared, 0x7000);
    for (const builds::TimedMission& m : b.timed)
        for (const builds::MissionClock& c : m.clock) {
            if (!c.type) continue;
            char what[80];
            std::snprintf(what, sizeof what, "%s %X", m.script, unsigned(c.type));
            g_case = what;
            playClock(b, m, c, shared);
        }
    g_case = "no memory";
    noMemory();
    g_case = "not its script";
    notItsScript(b, shared);
    g_case = "a minigame";
    minigame(b, shared);
    oldCopy(b, shared);
    g_case = "a short part";
    shortStage(b, shared);
    g_case = "many moves";
    manyMoves(b, shared);
    g_case = "another thread";
    anotherThread(b, shared);
    g_case = "full size";
    fullSize(b, shared);
    std::printf("mission_timer_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
