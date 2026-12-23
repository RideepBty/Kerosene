// Kerosene - build 1794606036: Xbox Series 1.0.2.1 (game_scarlett_master.exe).
//
// Combat ids are the game's own enum values, read from its executable (tools/re/combat/README.md):
// BehaviourFlags table at 0x62E6B10, CombatFloats beside it. Verified in game 2026-12-03 (bg state).
#pragma once
#include "build_data.h"

namespace builds {

inline BuildData b1794606036() {
    using engine::combat::Flag;
    using engine::combat::Float;
    BuildData d;
    d.build = 1794606036u;
    d.name = "Xbox Series 1.0.2.1";

    d[Flag::AlwaysFight] = 7;
    d[Flag::AlwaysFlee] = 8;
    d[Flag::CanBeOverwhelmed] = 15;
    d[Flag::CanCharge] = 16;
    d[Flag::CanChaseTargetOnFoot] = 17;
    d[Flag::CanCommandeerVehicles] = 19;
    d[Flag::CanFightArmedPedsWhenNotArmed] = 23;
    d[Flag::CanInvestigate] = 25;
    d[Flag::DisableBulletReactions] = 38;
    d[Flag::DisableEntryReactions] = 42;
    d[Flag::DisableFleeFromCombat] = 43;
    d[Flag::DisablePinnedDown] = 48;
    d[Flag::DisableReactToBuddyShot] = 50;
    d[Flag::DisableSeekDueToLineOfSight] = 54;
    d[Flag::DoDrivebys] = 61;
    d[Flag::FleeIfVehicleDamaged] = 64;
    d[Flag::FleeWhilstInVehicle] = 65;
    d[Flag::LeaveVehicles] = 75;
    d[Flag::MaintainMinDistanceToTarget] = 76;
    d[Flag::OpenCombatWhenDefensiveAreaIsReached] = 78;
    d[Flag::PermitChargeBeyondDefensiveArea] = 80;
    d[Flag::QuitWhenTargetFleesInteractionFight] = 90;
    d[Flag::SwitchToAdvanceIfCantFindCover] = 96;
    d[Flag::UseCover] = 102;
    d[Flag::UseVehicle] = 115;
    d[Flag::FleeIfAnyPassengerDamagedByTarget] = 122;
    d[Flag::WaitToFleeUntilSiege] = 123;
    d[Flag::WaitToFleeUntilBreach] = 124;
    d[Flag::CanShootFromBoat] = 127;
    d[Flag::AllowFleeAsAmbientBoatOwner] = 144;
    d[Flag::FleeIfAmbientAndInDifferentInteriorThanTarget] = 145;
    d[Flag::IntimidatedWhenDisarmed] = 161;
    d[Flag::CanArrest] = 13;
    d[Flag::CanExecuteTarget] = 22;
    d[Flag::UseSweptSphereFriendlyBlockingDetection] = 113;  // hold fire while a friend is in the way

    d[Float::BulletReactionChance] = 7;
    d[Float::ChanceOfLastManFleeFromCombat] = 8;
    d[Float::DisarmWhenShotChance] = 12;
    d[Float::MaxShootingDistance] = 30;
    d[Float::MinimumDistanceToTarget] = 44;
    d[Float::PinnedDownHeavilySuppressedAmount] = 48;
    d[Float::PinnedDownModeratelySuppressedAmount] = 50;
    d[Float::StartStandAndFireDistance] = 55;
    d[Float::TriggerChargeTimeFar] = 61;
    d[Float::TriggerChargeTimeNear] = 62;
    d[Float::StumbleOnShotAtChance] = 69;

    // CombatMovement, CombatAbility, AttackRanges, TargetLossResponse: in enum order in this build.
    for (int i = 0; i < int(engine::combat::Movement::Count); ++i) d.movement[i] = i;
    for (int i = 0; i < int(engine::combat::Ability::Count); ++i) d.ability[i] = i;
    for (int i = 0; i < int(engine::combat::Range::Count); ++i) d.range[i] = i;
    for (int i = 0; i < int(engine::combat::TargetLoss::Count); ++i) d.targetLoss[i] = i;

    d.downHealth = 20;          // peds left at 6-10 health, not ragdolled, not flagged dead
    d.downRagdollHealth = 100;  // spawned peds have about 150
    d.vicehook.getPlayerWantedLevel = 0xF6740262543ACD06ull;  // the SDK wrapper's signature is wrong

    // Stop Mission Timer. The code is the script engine's collector check, found by ViceHook (its patterns.cpp, MIT):
    // it loads the young space at game+0xABCE178 and the old one at game+0xABCE1E8. The missions are the scripts of this
    // build that fail, or end a minigame, when a time limit runs out; the numbers are those of their own code. Not here:
    // smugglerdeliverymission, whose delivery goes by the time of day (Freeze Clock stops that).
    d.scripts.heaps = "48 8B 05 ? ? ? ? 48 89 1E 48 8D 88 FF FF 1F 00 48 39 D8 0F 96 C0 48 39 D9 0F 93 C1 20 C1 80 F9 01 "
                      "75 ? 48 2B 35 ? ? ? ?";
    d.scripts.youngAt = 3;
    d.scripts.oldAt = 39;
    d.scripts.shared = 0x08D17348u;
    d.scripts.stopwatch = 0x4DEB;
    const MissionClock borescope{0x5034, true, 600000, -1, -1, {{Clock::Countdown, 0x40}}};  // find the failsafe trigger
    const MissionClock drill{0x6EA8, true, 60000, -1, -1, {{Clock::Countdown, 0x18}}};
    // {type, shared, limit ms, the limit's field, the byte that's set while it runs, {kind, field, list, type, in}}
    d.timed = {
        // VCIA Takedown: 5 minutes, or 3
        {"airportheistfinale", {{0x87, false, 300000, 0x2CC, -1, {{Clock::Start, 0x2D0}}}}},
        // The Cartel Heist: 10:50 less what each part took
        {"bankheistfinale", {{0x88, false, 1200000, 0x990, -1, {{Clock::Stopwatch, 0x3B0}}}, borescope, drill}},
        // Breakfast Run: 12.5 to 60 s a part; it checks the deadline and shows the time since the start
        {"motelmontage", {{0x1E, false, 60000, -1, -1, {{Clock::Deadline, 0x2E0, 36}, {Clock::Start, 0x2E8, 1}}}}},
        // The mall robbery on dirt bikes: 90 s; as above
        {"dirtracermallrobbery", {{0x25, false, 90000, 0x268, -1, {{Clock::Deadline, 0x2B4}, {Clock::Start, 0x2B8}}}}},
        // VC Baby: 3:40 to the hospital
        {"billionairepregnant", {{0x26, false, 220000, -1, 0x360, {{Clock::Countdown, 0x358, 0, 0x81, 0xA0}}}}},
        // Safe Word: 7:30 to find the safe, never shown
        {"bankheistprepstealsafe", {{0x48, false, 450000, -1, -1, {{Clock::Stopwatch, 0x2F0}}}}},
        // Practice with the safe
        {"heistcrackerborescopepractice", {borescope, drill}},
    };
    return d;
}

}  // namespace builds
