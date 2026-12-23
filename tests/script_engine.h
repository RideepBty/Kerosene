// A stand-in for the memory of the game's script engine, laid out as Kerosene's src/mission_timer.h reads it: programs with
// their types and the programs they use, two heaps full of other scripts' objects, and a mission's clock with the sums its
// own script does. For mission_timer_test.cpp and sim/missiontimer_test.cpp.
#pragma once

#include "builds/builds.h"
#include "mission_timer.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <random>
#include <utility>
#include <vector>

namespace scripts {

using builds::Clock;

inline uint8_t* pages(size_t n) {
#if defined(_WIN32) && defined(_MSC_VER)
    return static_cast<uint8_t*>(VirtualAlloc(nullptr, n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
#else
    uint8_t* p = static_cast<uint8_t*>(aligned_alloc(0x1000, n));
    memset(p, 0, n);
    mtimer::testMemory().push_back({reinterpret_cast<uintptr_t>(p), reinterpret_cast<uintptr_t>(p) + n});
    return p;
#endif
}
template <class T> void put(uint8_t* p, size_t off, T v) { memcpy(p + off, &v, sizeof v); }
template <class T> T get(const uint8_t* p, size_t off) { T v; memcpy(&v, p + off, sizeof v); return v; }
inline uint64_t address(const uint8_t* p) { return reinterpret_cast<uint64_t>(p); }

struct Program {
    uint8_t* self = nullptr;
    uint8_t* types = nullptr;
    uint64_t type(int index) const { return address(types) + uint64_t(index) * 0x88; }
};
inline Program program(uint32_t name, int types, const Program* uses = nullptr, uint32_t usedName = 0) {
    Program p;
    p.self = pages(0x1000);
    p.types = pages((size_t(types) * 0x88 + 0xFFF) & ~size_t(0xFFF));
    put(p.self, 0x10, name);
    put(p.self, 0x30, address(p.types));
    for (int i = 0; i < types; ++i) {
        put(p.types, size_t(i) * 0x88 + 0x1C, uint32_t(i));
        put(p.types, size_t(i) * 0x88 + 0x50, address(p.self));
    }
    put(p.self, 0x144, uint32_t(uses ? 3 : 1));  // itself, another one, and USES
    put(p.self, 0x148, address(p.self) + 0x800);
    put(p.self, 0x800, address(p.self));
    put(p.self, 0x808, name);
    if (uses) {
        put(p.self, 0x818, address(p.self));
        put(p.self, 0x820, uint32_t(0x48391B87));
        put(p.self, 0x830, address(uses->self));
        put(p.self, 0x838, usedName);
    }
    return p;
}
inline uint32_t joaat(const char* s) {
    uint32_t h = 0;
    for (; *s; ++s) { h += uint8_t(*s); h += h << 10; h ^= h >> 6; }
    h += h << 3; h ^= h >> 11; h += h << 15;
    return h;
}

struct Heap {
    uint8_t* base = nullptr;
    size_t size = 0, used = 0;
};
inline std::mt19937 g_rng(20261223);

struct Engine {
    Heap young, old;
    Program other;                 // whose objects the heaps are full of
    int32_t now = 7200000;         // the game time: two hours in
    int bits = 0;

    Engine(size_t youngSize, size_t oldSize) : other(program(0x5EEDu, 64)) {
        young = {pages(youngSize), youngSize, 0};
        old = {pages(oldSize), oldSize, 0};
        litter(young, youngSize / 3);
        litter(old, oldSize / 2);
    }
    uint8_t* make(Heap& h, uint64_t type, size_t fields) {
        const size_t n = (8 + fields + 15) & ~size_t(15);
        if (h.used + n > h.size) h.used = h.size / 2;  // round again (the tests keep nothing there that long)
        uint8_t* p = h.base + h.used;
        h.used += n;
        memset(p, 0, n);
        put(p, 0, type | (uint64_t(++bits & 0x7F) << 56));  // the collector's own bits
        return p;
    }
    // Other scripts' objects: numbers of every size, times, and references.
    void litter(Heap& h, size_t bytes) {
        for (const size_t end = h.used + bytes; h.used + 0x400 < end;) {
            const size_t n = 8 * (2 + g_rng() % 60);
            uint8_t* p = make(h, other.type(int(g_rng() % 64)), n);
            for (size_t at = 8; at + 4 <= n; at += 4) {
                const uint32_t r = g_rng();
                put(p, at, r % 3 == 0 ? r : r % 3 == 1 ? r % 100000 : uint32_t(now) - r % 100000);
            }
        }
    }
    void heaps(uint64_t (&at)[2]) const { at[0] = address(young.base); at[1] = address(old.base); }
};

// ---- a mission's clock, as its script has it ------------------------------------------------------------------------------
struct Played {
    Engine& e;
    const builds::MissionClock& c;
    uint64_t type, inner[2] = {};
    uint8_t* object = nullptr;
    uint8_t* to[2] = {};            // what its fields refer to
    int32_t limit = 0;
    bool started = false;
    std::vector<std::pair<uint8_t*, size_t>> behind;  // old copies of all that

    Played(Engine& engine, const builds::MissionClock& clock, const Program& own, const Program& shared, int watch)
        : e(engine), c(clock), type((clock.shared ? shared : own).type(clock.type)) {
        for (int i = 0; i < 2; ++i) inner[i] = c.field[i].kind == Clock::Stopwatch ? shared.type(watch) : own.type(c.field[i].type);
        object = e.make(e.young, type, 0xDC0);
        for (int i = 0; i < 2; ++i) {
            const builds::ClockField& f = c.field[i];
            if (f.kind == Clock::Stopwatch) to[i] = e.make(e.young, inner[i], 20);
            else if (f.type) to[i] = e.make(e.young, inner[i], 0x128);
            else if (f.list) {
                to[i] = e.make(e.young, e.other.type(7), 0x20 + size_t(f.list) * 4);
                put(to[i], 0x08, uint32_t(f.list));
                put(to[i], 0x10, uint32_t(4));
            }
            if (to[i]) put(object, size_t(8 + f.at), address(to[i]));
        }
    }
    bool has(int i) const { return c.field[i].kind != Clock::None; }
    volatile int32_t& number(int i) const {
        const builds::ClockField& f = c.field[i];
        uint8_t* p = f.kind == Clock::Stopwatch ? to[i] + 0x0C : f.list ? to[i] + 0x28 : f.type ? to[i] + 8 + f.in : object + 8 + f.at;
        return *reinterpret_cast<volatile int32_t*>(p);
    }
    void start(int32_t ms) {
        limit = ms;
        started = true;
        if (c.limitAt >= 0) put(object, size_t(8 + c.limitAt), ms);
        if (c.whileSet >= 0) put(object, size_t(8 + c.whileSet), uint8_t(1));
        for (int i = 0; i < 2; ++i) {
            if (!has(i)) continue;
            const Clock k = c.field[i].kind;
            if (k == Clock::Stopwatch) { put(to[i], 0x08, uint32_t(1)); put(to[i], 0x10, 0); }
            number(i) = k == Clock::Countdown ? ms : k == Clock::Deadline ? e.now + ms : e.now;
        }
    }
    void end() {
        started = false;
        if (c.whileSet >= 0) { put(object, size_t(8 + c.whileSet), uint8_t(0)); return; }  // the number stays there
        for (int i = 0; i < 2; ++i) {
            if (!has(i)) continue;
            if (c.field[i].kind == Clock::Stopwatch) put(to[i], 0x08, uint32_t(0));
            number(i) = 0;
        }
    }
    void frame(int32_t ms) {
        if (!started || c.field[0].kind != Clock::Countdown) return;
        const int32_t left = number(0) - ms;
        number(0) = left > 0 ? left : 0;
    }
    int32_t left(int i) const {
        const Clock k = c.field[i].kind;
        if (k == Clock::Countdown) return number(i);
        if (k == Clock::Deadline) return number(i) - e.now;
        if (k == Clock::Stopwatch && get<uint32_t>(to[i], 0x08) & 2) return limit - (get<int32_t>(to[i], 0x10) - number(i));
        return limit - (e.now - number(i));
    }
    // The collector moves it all to the other heap, and leaves the memory it was in as WHAT: 0 as it was (an old copy, still
    // with its type), 1 cleared, 2 used for something else that keeps the first word; 3: as 0, and what its fields refer
    // to stays where it is.
    void move(int what) {
        Heap& h = e.old;
        auto carry = [&](uint8_t*& p, uint64_t t, size_t n) {
            uint8_t* q = e.make(h, t, n);
            memcpy(q + 8, p + 8, n);
            if (what != 1) behind.push_back({p, 8 + n});
            if (what == 1) memset(p, 0, 8 + n);
            if (what == 2) for (size_t at = 8; at + 4 <= 8 + n; at += 4) put(p, at, uint32_t(g_rng()) % 200000);
            p = q;
        };
        carry(object, type, 0xDC0);
        for (int i = 0; i < 2; ++i) {
            const builds::ClockField& f = c.field[i];
            if (!to[i] || what == 3) continue;
            carry(to[i], f.list ? e.other.type(7) : inner[i], f.kind == Clock::Stopwatch ? 20 : f.list ? 0x20 + size_t(f.list) * 4 : 0x128);
            put(object, size_t(8 + f.at), address(to[i]));
        }
    }
};

// The collector clears the old copies too.
inline void clean(Played& p) {
    for (const auto& b : p.behind) memset(b.first, 0, b.second);
    p.behind.clear();
}

}  // namespace scripts
