// Kerosene - Stop Mission Timer: finding a mission's clock in the memory of the game's scripts, and holding it. In a
// header so tests/mission_timer_test.cpp runs it on made-up scripts without the game; missiontimer.cpp is the menu's side.
//
// GTA VI has no native for a mission's time limit. A mission is a script, and it keeps the clock in an object of its own,
// in one of four ways (builds::Clock): the game time it started at, the game time it runs out at, the milliseconds left,
// or one of the game's stopwatches. Which mission has it where is in the build's table (builds/b1794606036.h).
//
// Finding it: no static field of the script leads to the object, and the script engine's garbage collector moves objects.
//   - The script's program is found through its static fields: one of the first has an object of a type of its own. The
//     program has the records of its types, so the record of the type with the clock is known.
//   - An object starts with the address of its type's record. The two heaps the scripts' objects live in (2 and 16 MB) are
//     gone through for that address, a slice every frame and all of them in about a second, over and over: an object that
//     was moved is found again.
//
// Holding it: a start time or a deadline moves on with the game's time, and a countdown is put back to where it was. The
// mission and the timer on the screen then see the same time left. A number that isn't the one written here last time was
// set by the mission itself (a new limit, a pause, the end of it), and counts from then on.
//
// Being wrong is harmless: a number is only touched in an object of the right type, while it makes sense as a clock with
// that limit, and each write is a compare-and-swap of the value just read (under SEH). So memory the game has used for
// something else since isn't written, nor is a clock the script (on another thread) has just changed. The collector may
// leave the old copy of an object it moved. Nothing tells for certain which copy is in use, so every one with a running
// clock is held; the menu shows the clock that was started last.
#pragma once

#include "builds/build_data.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#if defined(_WIN32) && defined(_MSC_VER)
#include <windows.h>
#endif

namespace mtimer {

using builds::Clock;

// ---- how the script engine lays its memory out (game build 1.0.2.1; as ViceHook's flow.cpp reads it, MIT) -------------
constexpr uint64_t kAddress = 0x00FFFFFFFFFFFFFFull;  // of an object's first word: its type's record (the top byte is the collector's)
constexpr size_t kFields = 0x08;                      // its fields come after: a script's offsets count from here
constexpr size_t kRecordSize = 0x88;                  // the record of a type, in the program's array of them
constexpr size_t kRecordIndex = 0x1C;                 //   its index there
constexpr size_t kRecordProgram = 0x50;               //   the program
constexpr size_t kProgramName = 0x10;                 // a program (one script's code): the hash of its name
constexpr size_t kProgramTypes = 0x30;                //   the array of its types' records
constexpr size_t kProgramUses = 0x144;                //   how many programs it uses, itself included
constexpr size_t kProgramUsed = 0x148;                //   and which: an array of 24 bytes each
constexpr size_t kUsedSize = 24, kUsedName = 8;       //     the program, then the hash of its name
constexpr uint32_t kMaxUsed = 512;
constexpr size_t kListLength = 0x08, kListItemSize = 0x10, kListItems = 0x28;  // a list of numbers
constexpr size_t kWatchFlags = 0x08;                  // a stopwatch: bit 0 it was started, bit 1 it's paused
constexpr size_t kWatchStart = 0x0C;                  //   the game time it started at
constexpr size_t kStaticsSearched = 0x140;            // bytes of static fields looked through for an object of the script's own

constexpr size_t kChunk = 0x10000;     // searched in one guarded call
constexpr int kMaxHits = 64;           // objects noted in one chunk
constexpr size_t kTicksPerPass = 20;   // the heaps are gone through in this many ticks (plugins get about 20 a second),
constexpr size_t kMinSlice = 0x40000, kMaxSlice = 0x800000;  // but no less and no more than this in one (8 MB: about 1 ms)
constexpr size_t kMaxFound = 64;       // objects with a clock kept track of (old copies of one the collector moved included)
constexpr int32_t kMaxStep = 5000;     // ms: a countdown that fell by more since the last look was set anew, not counted down
constexpr int32_t kMissing = 3000;     // ms: a clock whose object was moved still counts as held this long

struct Range {
    uintptr_t from, to;
};

// The words (8 bytes each) that are the address of one of the records: the start of an object of that type.
inline int matches(const uint64_t* d, size_t words, const uint64_t* records, int count, uint32_t* hits) {
    int n = 0;
    for (size_t i = 0; i < words && n < kMaxHits; ++i) {
        const uint64_t w = d[i] & kAddress;
        for (int r = 0; r < count; ++r)
            if (w == records[r]) { hits[n++] = uint32_t(i); break; }
    }
    return n;
}

// ---- memory access: guarded in the game (no C++ objects in these functions: SEH rules); in the tests and the simulator
// only what they lay out can be read ------------------------------------------------------------------------------------
#if defined(_WIN32) && defined(_MSC_VER)
// What may fault is a function of its own, never inlined: in a __try, clang (the Makefile's build) guards the functions it
// calls, not a read or a write made right there. MSVC guards both.
__declspec(noinline) inline void rawCopy(void* dst, uint64_t src, size_t n) { memcpy(dst, reinterpret_cast<const void*>(src), n); }
__declspec(noinline) inline bool rawSwap32(uint64_t at, int32_t want, int32_t put) {
    return InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(at), put, want) == want;
}
__declspec(noinline) inline int rawScan(uintptr_t p, size_t bytes, const uint64_t* records, int count, uint32_t* hits) {
    return matches(reinterpret_cast<const uint64_t*>(p), bytes / 8, records, count, hits);
}
inline bool peek(uint64_t src, void* dst, size_t n) {
    __try {
        rawCopy(dst, src, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
inline bool swap32(uint64_t at, int32_t want, int32_t put) {  // writes put only if at still holds want (atomic)
    __try {
        return rawSwap32(at, want, put);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
inline int scan(uintptr_t p, size_t bytes, const uint64_t* records, int count, uint32_t* hits) {  // 0 when it can't be read
    __try {
        return rawScan(p, bytes, records, count, hits);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
// The memory in use of the heap that has HEAP in it: the committed parts of its allocation (it grows in steps).
inline void regionsOf(uint64_t heap, std::vector<Range>* out) {
    MEMORY_BASIC_INFORMATION mi{};
    if (!heap || !VirtualQuery(reinterpret_cast<const void*>(heap), &mi, sizeof mi) || mi.State == MEM_FREE) return;
    void* const base = mi.AllocationBase;
    uintptr_t at = reinterpret_cast<uintptr_t>(base);
    while (VirtualQuery(reinterpret_cast<const void*>(at), &mi, sizeof mi) && mi.State != MEM_FREE && mi.AllocationBase == base) {
        const uintptr_t end = reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize;
        if (end <= at) break;
        if (mi.State == MEM_COMMIT && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) && !(mi.Protect & PAGE_GUARD))
            out->push_back({at, end});
        at = end;
    }
}
#else
inline std::vector<Range>& testMemory() {
    static std::vector<Range> m;
    return m;
}
inline bool readable(uint64_t at, size_t n) {
    for (const Range& r : testMemory()) if (at >= r.from && at < r.to && n <= r.to - at) return true;
    return false;
}
inline bool peek(uint64_t src, void* dst, size_t n) {
    if (!readable(src, n)) return false;
    memcpy(dst, reinterpret_cast<const void*>(src), n);
    return true;
}
inline bool swap32(uint64_t at, int32_t want, int32_t put) {
    return readable(at, 4) && __sync_bool_compare_and_swap(reinterpret_cast<volatile int32_t*>(at), want, put);
}
inline int scan(uintptr_t p, size_t bytes, const uint64_t* records, int count, uint32_t* hits) {
    return readable(p, bytes) ? matches(reinterpret_cast<const uint64_t*>(p), bytes / 8, records, count, hits) : 0;
}
inline void regionsOf(uint64_t heap, std::vector<Range>* out) {
    for (const Range& r : testMemory()) if (heap >= r.from && heap < r.to) out->push_back(r);
}
#endif

template <class T>
T read(uint64_t at) {  // 0 when it can't be read
    T v{};
    return peek(at, &v, sizeof v) ? v : T{};
}

// ---- scripts, their types and their objects ---------------------------------------------------------------------------
inline bool isAddress(uint64_t a) { return a >= 0x10000 && a < (1ull << 47) && (a & 7) == 0; }

inline uint64_t typeOf(uint64_t object) { return isAddress(object) ? read<uint64_t>(object) & kAddress : 0; }

// The record of a program's type, by its index; 0 when there's no such record there.
inline uint64_t recordOf(uint64_t program, uint32_t index) {
    const uint64_t types = read<uint64_t>(program + kProgramTypes);
    if (!isAddress(types)) return 0;
    const uint64_t r = types + uint64_t(index) * kRecordSize;
    return read<uint32_t>(r + kRecordIndex) == index && read<uint64_t>(r + kRecordProgram) == program ? r : 0;
}
// The program of the running script with that name, from its static fields. 0: it isn't far enough with starting up yet.
inline uint64_t programOf(uint64_t statics, uint32_t name) {
    for (size_t at = 0; at < kStaticsSearched; at += 8) {
        const uint64_t record = typeOf(read<uint64_t>(statics + at));
        const uint64_t program = isAddress(record) ? read<uint64_t>(record + kRecordProgram) : 0;
        if (isAddress(program) && read<uint32_t>(program + kProgramName) == name &&
            recordOf(program, read<uint32_t>(record + kRecordIndex)) == record)
            return program;
    }
    return 0;
}
// A program that PROGRAM uses, by the hash of its name; 0: it doesn't use it.
inline uint64_t usedBy(uint64_t program, uint32_t name) {
    const uint64_t used = read<uint64_t>(program + kProgramUsed);
    const uint32_t count = read<uint32_t>(program + kProgramUses);
    for (uint32_t i = 0; isAddress(used) && i < count && i < kMaxUsed; ++i) {
        const uint64_t entry = used + uint64_t(i) * kUsedSize;
        if (read<uint32_t>(entry + kUsedName) != name) continue;
        const uint64_t p = read<uint64_t>(entry);
        return isAddress(p) && read<uint32_t>(p + kProgramName) == name ? p : 0;
    }
    return 0;
}

// ---- one clock ----------------------------------------------------------------------------------------------------------
// What a number says as a clock of that kind: the milliseconds gone by (a start time) or left (the others). False when it
// isn't running, has run out, or makes no sense.
inline bool reads(Clock kind, int32_t number, int32_t limit, int32_t now, int32_t* ms) {
    int64_t t = 0;
    switch (kind) {
    case Clock::Start:
    case Clock::Stopwatch:
        t = int64_t(now) - number;
        if (number <= 0 || t < 0 || t >= limit) return false;
        break;
    case Clock::Deadline:
        t = int64_t(number) - now;
        if (number <= 0 || t <= 0 || t > limit) return false;
        break;
    case Clock::Countdown:
        t = number;
        if (t <= 0 || t > limit) return false;
        break;
    default: return false;
    }
    *ms = int32_t(t);
    return true;
}
// And back: the number that says so at the game time NOW.
inline int32_t numberFor(Clock kind, int32_t ms, int32_t now) {
    return kind == Clock::Countdown ? ms : kind == Clock::Deadline ? now + ms : now - ms;
}

// A clock being held.
struct Hold {
    bool seen = false;             // looked at before
    bool on = false;               // it runs
    int32_t ms = 0;                // where it stands (as reads() gives it)
    int32_t wrote = 0;             // the number as it was left last time
    int32_t first = 0, last = 0;   // the game times it was first and last held at
    int32_t set = 0;               // the game time the mission started it, as far as can be told, or last counted it down
};
// NUMBER was left by HOLD at some time: the same clock, in another copy of the object.
inline bool leftBy(const Hold& h, Clock kind, int32_t number) {
    if (!h.on) return false;
    if (kind == Clock::Countdown) return number <= h.ms && h.ms - number <= kMaxStep;
    const int64_t at = kind == Clock::Deadline ? int64_t(number) - h.ms : int64_t(number) + h.ms;
    return at >= h.first && at <= h.last;
}

// ---- the clocks of the mission that runs ---------------------------------------------------------------------------------
class Keeper {
public:
    // The mission runs, with its static fields at STATICS: its clocks are looked for from now on. False: not yet (its
    // script is still starting up), or the script isn't the one the table is about. SINCE: a game time it didn't run at yet
    // (INT32_MIN: not known); a clock started before that is what an earlier try left in memory, and isn't shown.
    bool start(const builds::BuildData& build, const builds::TimedMission& mission, uint32_t name, uint64_t statics, int32_t since) {
        stop();
        const uint64_t program = programOf(statics, name);
        if (!program) return false;
        const uint64_t shared = usedBy(program, build.scripts.shared);
        for (const builds::MissionClock& c : mission.clock) {
            if (!c.type) continue;
            Wanted w;
            w.clock = &c;
            w.record = recordOf(c.shared ? shared : program, uint32_t(c.type));
            bool ok = w.record != 0;
            for (int i = 0; i < 2; ++i) {
                const builds::ClockField& f = c.field[i];
                if (f.kind == Clock::Stopwatch) w.inner[i] = recordOf(shared, uint32_t(build.scripts.stopwatch));
                else if (f.type) w.inner[i] = recordOf(program, uint32_t(f.type));
                else continue;
                ok = ok && w.inner[i];
            }
            if (!ok) { stop(); return false; }
            m_records[m_count] = w.record;
            m_ended[m_count] = since;
            m_wanted[m_count++] = w;
        }
        return m_count > 0;
    }
    void stop() {
        m_count = 0;
        m_found.clear();
        m_regions.clear();
        m_region = 0;
        m_passes = 0;
    }
    bool started() const { return m_count > 0; }

    // Once a frame: goes through the next slice of the heaps (HEAPS: an address in each) and holds every clock found so
    // far. NOW is the game time the scripts go by.
    void tick(int32_t now, const uint64_t (&heaps)[2]) {
        if (!m_count) return;
        m_now = now;
        look(heaps);
        for (size_t i = m_found.size(); i--;) hold(i);  // the copy found last comes first, see hold()
    }

    // A clock is held, with MS left on it: the one the mission started last (a minigame's while it runs, else its own).
    bool held(int32_t* ms) const {
        const Hold* newest = nullptr;
        for (const Found& f : m_found) {
            const Hold& h = f.hold[0];
            const Clock kind = m_wanted[f.wanted].clock->field[0].kind;
            const int64_t ran = kind == Clock::Countdown ? h.set : h.last;  // a countdown runs while the mission counts it down
            if (!h.on || h.set <= m_ended[f.wanted] || m_now - ran > kMissing || (newest && h.set <= newest->set)) continue;
            newest = &h;
            *ms = kind == Clock::Start || kind == Clock::Stopwatch ? f.limit - h.ms : h.ms;
        }
        return newest != nullptr;
    }
    size_t objects() const { return m_found.size(); }  // with a clock in them, found since the mission started
    int passes() const { return m_passes; }            // times the heaps were gone through
    size_t searched() const { return m_total; }        // bytes in one pass

private:
    static constexpr int kClocks = int(sizeof(builds::TimedMission::clock) / sizeof(builds::MissionClock));
    struct Wanted {
        const builds::MissionClock* clock = nullptr;
        uint64_t record = 0;      // the type of the object with the clock
        uint64_t inner[2] = {};   // the type of the object a field refers to (0: the field isn't such a reference)
    };
    struct Found {
        uint64_t object = 0;      // 0: it isn't there any more; what was held is kept for when it's found again
        int wanted = 0;
        int32_t limit = 0;
        uint64_t at[2] = {};      // the numbers of its clock held in this tick
        Hold hold[2];
    };

    void hold(size_t index) {
        Found& f = m_found[index];
        const Wanted& w = m_wanted[f.wanted];
        f.at[0] = f.at[1] = 0;
        if (f.object && typeOf(f.object) != w.record) f.object = 0;
        if (!f.object) return;
        const uint64_t fields = f.object + kFields;
        f.limit = w.clock->limitAt < 0 ? w.clock->limit : read<int32_t>(fields + uint64_t(w.clock->limitAt));
        if (f.limit > w.clock->limit) f.limit = 0;  // makes no sense
        const bool set = w.clock->whileSet < 0 || read<uint8_t>(fields + uint64_t(w.clock->whileSet));
        for (int i = 2; i--;) {
            const builds::ClockField& field = w.clock->field[i];
            if (field.kind == Clock::None) continue;
            bool runs = set;
            const uint64_t at = numberAt(fields, field, w.inner[i], &runs);
            if (!at) continue;
            bool taken = false;  // copies of the object can refer to the same stopwatch: it's held once
            for (size_t j = index + 1; j < m_found.size(); ++j) taken = taken || m_found[j].at[i] == at;
            if (taken) { f.hold[i] = {}; continue; }
            f.at[i] = at;
            keep(f, i, runs);
        }
    }
    // Where the number of a clock is; 0: what the field refers to isn't there (any more). RUNS: false when it's on a
    // stopwatch that was stopped or is paused.
    static uint64_t numberAt(uint64_t fields, const builds::ClockField& f, uint64_t inner, bool* runs) {
        const uint64_t at = fields + uint64_t(f.at);
        if (!f.list && !inner) return at;
        const uint64_t to = read<uint64_t>(at);
        if (f.list) {
            const bool list = typeOf(to) && read<uint32_t>(to + kListLength) == uint32_t(f.list) && read<uint32_t>(to + kListItemSize) == 4;
            return list ? to + kListItems : 0;
        }
        if (typeOf(to) != inner) return 0;
        if (f.kind != Clock::Stopwatch) return to + kFields + uint64_t(f.in);
        if ((read<uint8_t>(to + kWatchFlags) & 3) != 1) *runs = false;
        return to + kWatchStart;
    }
    void keep(Found& f, int i, bool runs) {
        const Clock kind = m_wanted[f.wanted].clock->field[i].kind;
        const int32_t number = read<int32_t>(f.at[i]);
        Hold h = f.hold[i];
        int32_t ms = 0;
        if (!runs || !reads(kind, number, f.limit, m_now, &ms)) {
            // The mission has ended it, or paused it: the copies that still have it running are old ones.
            if (h.on && !i && (!runs || number <= 0) && h.set > m_ended[f.wanted]) m_ended[f.wanted] = h.set;
            f.hold[i].seen = true;
            f.hold[i].on = false;
            return;
        }
        if (h.on && number != h.wrote) {
            if (kind == Clock::Countdown && number < h.wrote && h.wrote - number <= kMaxStep) h.set = m_now;  // counted down
            else h.on = false;                                                                               // set anew
        }
        if (!h.on) {
            const Hold* same = h.seen ? nullptr : leaver(f, i, kind, number);
            h = same ? *same : Hold{true, true, ms, number, m_now, m_now, h.seen ? m_now : startOf(f, i, kind, number)};
        }
        const int32_t put = numberFor(kind, h.ms, m_now);
        if (put != number && !swap32(f.at[i], number, put)) return;  // the script was faster: another look next time
        h.wrote = put;
        h.last = m_now;
        f.hold[i] = h;
    }
    // The hold that left NUMBER in another copy of the object: the clock that was started last, when several could have.
    const Hold* leaver(const Found& of, int i, Clock kind, int32_t number) const {
        const Hold* best = nullptr;
        for (const Found& f : m_found)
            if (&f != &of && f.wanted == of.wanted && leftBy(f.hold[i], kind, number) && (!best || f.hold[i].set > best->set))
                best = &f.hold[i];
        return best;
    }
    // The game time the mission started a clock at, going by its numbers.
    int32_t startOf(const Found& f, int i, Clock kind, int32_t number) const {
        if (kind == Clock::Countdown) return INT32_MIN;  // they don't say: it counts once it's seen to be counted down
        if (kind != Clock::Deadline) return number;
        return !i && f.hold[1].on ? f.hold[1].set : number - f.limit;  // the missions with a deadline keep the start beside it
    }

    void look(const uint64_t (&heaps)[2]) {
        if (m_region >= m_regions.size()) {  // from the start again; the heaps grow, so where they are is asked again
            m_regions.clear();
            for (uint64_t heap : heaps) {
                bool known = false;  // both can be in one allocation
                for (const Range& r : m_regions) known = known || (heap >= r.from && heap < r.to);
                if (!known) regionsOf(heap, &m_regions);
            }
            m_region = 0;
            m_at = m_regions.empty() ? 0 : m_regions[0].from;
            m_total = 0;
            for (const Range& r : m_regions) m_total += r.to - r.from;
        }
        size_t bytes = (m_total / kTicksPerPass + kChunk - 1) / kChunk * kChunk;
        if (bytes < kMinSlice) bytes = kMinSlice;
        if (bytes > kMaxSlice) bytes = kMaxSlice;
        while (bytes && m_region < m_regions.size()) {
            const uintptr_t end = m_regions[m_region].to;
            size_t n = end - m_at < kChunk ? size_t(end - m_at) : kChunk;
            if (n > bytes) n = bytes;
            uint32_t hits[kMaxHits];
            const int k = scan(m_at, n, m_records, m_count, hits);
            for (int i = 0; i < k; ++i) add(m_at + hits[i] * 8ull);
            m_at += n;
            bytes -= n;
            if (m_at < end) continue;
            if (++m_region < m_regions.size()) m_at = m_regions[m_region].from;
            else ++m_passes;
        }
    }
    void add(uint64_t object) {
        for (const Found& f : m_found) if (f.object == object) return;
        const uint64_t record = typeOf(object);
        for (int i = 0; i < m_count; ++i) {
            if (m_records[i] != record) continue;
            if (m_found.size() >= kMaxFound) {  // one that's gone makes room, or else the oldest clock's
                auto age = [](const Found& f) { return f.object ? f.hold[0].set : INT32_MIN; };
                size_t out = 0;
                for (size_t j = 1; j < m_found.size(); ++j) if (age(m_found[j]) < age(m_found[out])) out = j;
                m_found.erase(m_found.begin() + ptrdiff_t(out));
            }
            Found f;
            f.object = object;
            f.wanted = i;
            m_found.push_back(f);
            return;
        }
    }

    Wanted m_wanted[kClocks];
    uint64_t m_records[kClocks] = {};  // of m_wanted, side by side for the search
    int32_t m_ended[kClocks] = {};     // clocks started up to this game time have ended
    int m_count = 0;
    std::vector<Found> m_found;
    std::vector<Range> m_regions;
    size_t m_region = 0;
    uintptr_t m_at = 0;
    size_t m_total = 0;
    int m_passes = 0;
    int32_t m_now = 0;
};

}  // namespace mtimer
