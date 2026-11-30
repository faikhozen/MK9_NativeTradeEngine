#pragma once
#include "engine_common.hpp"
#include <cctype>
#include <cstdint>

namespace MK9TradeFix {
namespace GrabTradePolicy {

    struct AttackSnapshot {
        MoveClass   moveClass = MOVE_CLASS_NORMAL_LIMB;
        uint32_t    atkType = 0;
        bool        isProjectile = false;
        bool        isBlocked = false;
        bool        isAttackerPrivateReaction = false;
        const char* reactionFuncName = nullptr;
    };

    enum class ClashOutcome {
        MutualTrade = 0,
        CurrentWins,
        DeferredWins
    };

    inline bool ContainsCaseInsensitive(const char* haystack, const char* needle) {
        if (!haystack || !needle || !needle[0]) return false;
        for (const char* h = haystack; *h; ++h) {
            const char* hp = h;
            const char* np = needle;
            while (*hp && *np &&
                   std::tolower(static_cast<unsigned char>(*hp)) ==
                   std::tolower(static_cast<unsigned char>(*np))) {
                ++hp;
                ++np;
            }
            if (*np == '\0') return true;
        }
        return false;
    }

    inline bool IsCoupledGrabReactionName(const char* rxName) {
        if (!rxName || !rxName[0]) return false;
        return ContainsCaseInsensitive(rxName, "grab") ||
               ContainsCaseInsensitive(rxName, "throw") ||
               ContainsCaseInsensitive(rxName, "takedown") ||
               ContainsCaseInsensitive(rxName, "choke") ||
               ContainsCaseInsensitive(rxName, "gotcha") ||
               ContainsCaseInsensitive(rxName, "backbreaker") ||
               ContainsCaseInsensitive(rxName, "neckbite");
    }

    // Detects two-actor coupled hit-grabs / throw-reaction moves whose victim
    // reaction depends on the attacker's script thread staying alive to finish
    // and release the victim (e.g. Jax Air Grab, Stryker Baton Takedown, Kano Choke).
    inline bool IsCoupledHitGrab(const AttackSnapshot& snap) {
        if (snap.isBlocked || snap.isProjectile) return false;

        // 1. Reaction function lives directly in the attacker's character script package.
        if (snap.isAttackerPrivateReaction) return true;

        // 2. Native throw_attack (11) property on non-normal moves (keeps Jade b+BP
        //    normal weapon sweep trade-eligible while catching all command grabs).
        if (snap.atkType == 11 &&
            snap.moveClass != MOVE_CLASS_NORMAL_LIMB &&
            snap.moveClass != MOVE_CLASS_NORMAL_WEAPON) {
            return true;
        }

        // 3. Fallback: shared reaction symbol explicitly denotes a coupled grab/throw.
        if (IsCoupledGrabReactionName(snap.reactionFuncName)) return true;

        return false;
    }

    // Option A (Clean Winner Priority):
    // Coupled hit-grabs must never resolve as two-way mutual trades where both
    // threads are aborted, because aborting the grabber's script thread strands
    // the victim in a locked slave reaction.
    inline ClashOutcome ResolveCoupledGrabClash(
        bool curIsCoupledGrab,
        bool defIsCoupledGrab,
        uint64_t curStartFrame,
        uint64_t defStartFrame,
        int curPlr,
        int defPlr,
        uint64_t currentFrame
    ) {
        if (!curIsCoupledGrab && !defIsCoupledGrab) {
            return ClashOutcome::MutualTrade;
        }
        if (curIsCoupledGrab && !defIsCoupledGrab) {
            return ClashOutcome::CurrentWins;
        }
        if (!curIsCoupledGrab && defIsCoupledGrab) {
            return ClashOutcome::DeferredWins;
        }

        // Grab vs Grab: earlier startup wins; exact tie uses deterministic 50/50 parity.
        if (curStartFrame != 0 && defStartFrame != 0 && curStartFrame != defStartFrame) {
            return (curStartFrame < defStartFrame) ? ClashOutcome::CurrentWins : ClashOutcome::DeferredWins;
        }
        const int winnerPlr = (currentFrame % 2 == 0) ? 1 : 2;
        if (winnerPlr == curPlr) return ClashOutcome::CurrentWins;
        if (winnerPlr == defPlr) return ClashOutcome::DeferredWins;
        return ClashOutcome::CurrentWins;
    }

} // namespace GrabTradePolicy
} // namespace MK9TradeFix
