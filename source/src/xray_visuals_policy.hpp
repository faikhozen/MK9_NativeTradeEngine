#pragma once
#include <cctype>
#include <cstring>

namespace MK9TradeFix {
namespace XRayVisuals {

inline bool ContainsInsensitive(const char* haystack, const char* needle) {
    if (!haystack || !needle || !needle[0]) return false;
    const size_t nlen = std::strlen(needle);
    for (const char* p = haystack; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               std::tolower((unsigned char)p[i]) == std::tolower((unsigned char)needle[i])) {
            ++i;
        }
        if (i == nlen) return true;
    }
    return false;
}

// Matches X-Ray cinema sequences/maps such as Subzero_XRAY, Scorpion_XRAY,
// Cyrax_Boss_XRAY, Anims_XRay_*, PFX_Xray, MKSeqAct_SpawnXRayActors.
inline bool IsXRayName(const char* name) {
    if (!name || !name[0]) return false;
    return ContainsInsensitive(name, "xray") || ContainsInsensitive(name, "x_ray");
}

// Matches internal anatomy/filter actors & meshes that should never render when
// X-Ray visuals are disabled: Skully, Meaty, NPC_XRay_*, Organ_Xray*, PFX_Xray*.
inline bool IsXRayActorOrAsset(const char* package, const char* asset) {
    auto match = [](const char* s) -> bool {
        if (!s || !s[0]) return false;
        if (IsXRayName(s)) return true;
        if (ContainsInsensitive(s, "skully")) return true;
        if (ContainsInsensitive(s, "meaty")) return true;
        if (ContainsInsensitive(s, "skelactor")) return true;
        if (ContainsInsensitive(s, "meatactor")) return true;
        return false;
    };
    return match(package) || match(asset);
}

// Matches X-Ray-specific particle systems (e.g. Particles_XRay / XRay_*).
inline bool IsXRayParticle(const char* package, const char* asset) {
    if (!package && !asset) return false;
    return IsXRayName(package) || IsXRayName(asset);
}

} // namespace XRayVisuals
} // namespace MK9TradeFix
