// Kerosene - what one game build needs: the numbers that change from build to build.
//
// Only engine adapters read these. A feature names a setting (engine::combat::Flag::AlwaysFight); the table
// says what id that is in this build. -1 means "not known for this build": the adapter skips it.
#pragma once
#include <cstdint>
#include <vector>

#include "../engine.h"

namespace builds {

// ---- the clocks of timed missions (Stop Mission Timer; mission_timer.h reads them) ----
// A mission is a script, and it keeps its time limit in an object of its own: no native knows it. Where, and as what,
// differs from mission to mission. Offsets count from the object's first field, as in the script's own code.
enum class Clock : uint8_t {
    None,
    Start,      // the game time it started at: the limit less the time since then is what's left
    Deadline,   // the game time it runs out at
    Countdown,  // the milliseconds left, which the script takes down every frame
    Stopwatch,  // a reference to one of the game's own stopwatches, which has the time it started at
};
struct ClockField {
    Clock kind = Clock::None;
    int at = 0;    // the number itself, or a reference to what has it:
    int list = 0;  // not 0: a list of this many numbers, the clock being the first
    int type = 0;  // not 0: an object of this type of the mission's own, with the number at `in`
    int in = 0;
};
struct MissionClock {
    int type = 0;         // the type of the object with the clock, by its index in its script; 0: no clock
    bool shared = false;  // a type of the shared script (a minigame), not of the mission's own
    int limit = 0;        // milliseconds: the most the clock can have
    int limitAt = -1;     // the field with the limit it has now; -1: only `limit` is known
    int whileSet = -1;    // it runs only while this byte is set; -1: there's no such byte
    ClockField field[2];  // the clock; a mission that shows one and checks another has two, and both are held
};
struct TimedMission {
    const char* script = "";  // the script's name; the game lists running scripts by its joaat hash
    MissionClock clock[3];
};

struct BuildData {
    uint32_t build = 0;       // the game executable's PE timestamp
    const char* name = "";    // "Xbox Series 1.0.2.1"

    // Combat settings: the game's own enum values (found in its executable; tools/re/combat).
    int flag[int(engine::combat::Flag::Count)];
    int fl[int(engine::combat::Float::Count)];
    int movement[int(engine::combat::Movement::Count)];
    int ability[int(engine::combat::Ability::Count)];
    int range[int(engine::combat::Range::Count)];
    int targetLoss[int(engine::combat::TargetLoss::Count)];

    // When a ped counts as out of a fight. This build leaves peds "alive" at a handful of health.
    int downHealth = 20;             // at or below: down
    int downRagdollHealth = 100;     // at or below while ragdolled: down

    // Natives whose SDK wrapper is wrong for this build: the hook's id, called by hand.
    struct {
        uint64_t getPlayerWantedLevel = 0;  // (int player) -> int
    } vicehook;

    // The script engine's memory, and the missions with a clock in it. Empty: not known for this build, so Stop
    // Mission Timer isn't available (these are never taken from another build's table: they say where to write).
    struct {
        const char* heaps = "";       // code that loads where the two heaps of script objects are; it must match once
        int youngAt = 0, oldAt = 0;   // the two addresses in that code (32 bits, from the end of those 32 bits)
        uint32_t shared = 0;          // the shared script's name hash
        int stopwatch = 0;            // the type of its stopwatch
    } scripts;
    std::vector<TimedMission> timed;

    BuildData() {
        for (int& v : flag) v = -1;
        for (int& v : fl) v = -1;
        for (int& v : movement) v = -1;
        for (int& v : ability) v = -1;
        for (int& v : range) v = -1;
        for (int& v : targetLoss) v = -1;
    }
    int& operator[](engine::combat::Flag f) { return flag[int(f)]; }
    int& operator[](engine::combat::Float f) { return fl[int(f)]; }
};

}  // namespace builds
