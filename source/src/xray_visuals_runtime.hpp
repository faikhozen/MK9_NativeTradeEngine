#pragma once
// Included only by extra_gameplay.cpp (after stage_visibility_runtime.hpp).
// Suppresses X-Ray skeletal/organ visuals, translucent skin overrides, fighter B&W
// OutputDesaturation, and screen post-process filters while keeping the X-Ray attack,
// weapons/props, VFX, hits, damage, and camera intact.
#include "xray_visuals_policy.hpp"
#include "minhook/include/MinHook.h"
#include <atomic>
#include <cstdint>
#include <cstring>

namespace MK9TradeFix {
namespace XRayVisuals {

static std::atomic<bool> s_Enabled{false};
static std::atomic<bool> s_Ready{false};
static std::atomic<unsigned> s_FilterBlocks{0};
static std::atomic<unsigned> s_MaterialBlocks{0};
static std::atomic<unsigned> s_ActorHides{0};
static std::atomic<unsigned> s_ParticleBlocks{0};
static std::atomic<unsigned> s_Faults{0};

// Active X-Ray tracking (works even when cooked into CHAR_*.xxx where Outer names lack "XRay").
static std::atomic<bool> s_XRayCinemaActive{false};
static std::atomic<uint64_t> s_XRayActiveUntilMs{0};
static std::atomic<uintptr_t> s_ActiveXRaySequence{0};

// Customizable post-process filter state (configured from UI in extra_gameplay.cpp).
static std::atomic<bool> s_UseCustomFilter{false};
static std::atomic<bool> s_PreviewFilterAlways{false};
static std::atomic<float> s_FilterDesaturation{0.0f};   // 0.0 = full color, 1.0 = black & white
static std::atomic<float> s_FilterBrightness{1.0f};     // 1.0 = normal
static std::atomic<float> s_FilterTintR{1.0f};          // 0.0..1.0
static std::atomic<float> s_FilterTintG{1.0f};          // 0.0..1.0
static std::atomic<float> s_FilterTintB{1.0f};          // 0.0..1.0

using UpdateTrackFn = void(__thiscall*)(void*, float, void*, int);
using SeqActActivatedFn = void(__thiscall*)(void*);
using UpdatePostProcessFn = void(__thiscall*)(void*, void*);
using DestroyXRayActorsFn = void(__thiscall*)(void*);
using ActorSetHiddenFn = void(__thiscall*)(void*, uint32_t);

static UpdateTrackFn s_BgndPostFxUpdate = nullptr;
static UpdateTrackFn s_MaterialOverrideUpdate = nullptr;
static UpdateTrackFn s_PlayerMaterialsUpdate = nullptr;
static UpdateTrackFn s_MaterialScalarUpdate = nullptr;
static UpdateTrackFn s_FloatMatParamUpdate = nullptr;
static UpdateTrackFn s_VectorMatParamUpdate = nullptr;
static UpdateTrackFn s_FloatPropUpdate = nullptr;
static UpdateTrackFn s_FadeTranslucencyUpdate = nullptr;
static SeqActActivatedFn s_PostProcessChainActivated = nullptr;
static SeqActActivatedFn s_SpawnXRayActorsActivated = nullptr;
static DestroyXRayActorsFn s_DestroyXRayActors = nullptr;
static ActorSetHiddenFn s_ActorSetHidden = nullptr;
static UpdatePostProcessFn s_UpdatePostProcessSettings = nullptr;

static bool IsEnabled() {
    return s_Enabled.load(std::memory_order_relaxed) && s_Ready.load(std::memory_order_relaxed);
}

static uintptr_t ResolveWeakHandleActor(void* character, uintptr_t offset) {
    __try {
        if (!character || (uintptr_t)character < 0x01000000) return 0;
        const uintptr_t handle = (uintptr_t)character + offset;
        const uintptr_t obj = *(uintptr_t*)(handle + 4);
        if (obj < 0x01000000 || obj == 0xDEADBEEF) return 0;
        const int serial = *(int*)(handle + 8);
        if (serial == -1 || *(int*)(obj + 4) != serial) return 0;
        return obj;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static bool IsFighterInXRayAnim(void* character) {
    __try {
        if (!character || (uintptr_t)character < 0x01000000) return false;
        if (ResolveWeakHandleActor(character, 0xA950) || ResolveWeakHandleActor(character, 0xA968)) {
            return true;
        }
        const uintptr_t mesh = *(uintptr_t*)((uintptr_t)character + 0x10C);
        if (mesh >= 0x01000000 && mesh != 0xDEADBEEF) {
            const uintptr_t animNode = *(uintptr_t*)(mesh + 0x2F8);
            if (animNode >= 0x01000000 && animNode != 0xDEADBEEF) {
                char buf[128] = {};
                if (StageVisibility::Name(animNode, buf, sizeof(buf)) && IsXRayName(buf)) return true;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ++s_Faults;
    }
    return false;
}

static bool IsXRayActiveNow() {
    if (s_XRayCinemaActive.load(std::memory_order_relaxed)) {
        const uint64_t until = s_XRayActiveUntilMs.load(std::memory_order_relaxed);
        if (GetTickCount64() <= until) return true;
        s_XRayCinemaActive.store(false, std::memory_order_relaxed);
    }
    if (IsFighterInXRayAnim(GetP1Char()) || IsFighterInXRayAnim(GetP2Char())) {
        return true;
    }
    return false;
}

static bool HasXRayInOuterChain(uintptr_t object) {
    __try {
        const uintptr_t activeSeq = s_ActiveXRaySequence.load(std::memory_order_relaxed);
        char name[128];
        for (int i = 0; i < 16 && object >= 0x01000000 && object != 0xDEADBEEF; ++i) {
            if (activeSeq && object == activeSeq) return true;
            if (StageVisibility::Name(object, name, sizeof(name)) && IsXRayName(name)) {
                return true;
            }
            const uintptr_t outer = *(uintptr_t*)(object + 0x24);
            if (!outer || outer == object) break;
            object = outer;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ++s_Faults;
    }
    return false;
}

static bool TrackHasXRayBgndMaterial(void* track) {
    __try {
        if (!track || (uintptr_t)track < 0x01000000) return false;
        const int count = *(int*)((uintptr_t)track + 0x60);
        const uintptr_t data = *(uintptr_t*)((uintptr_t)track + 0x5C);
        if (count <= 0 || count > 128 || data < 0x01000000) return false;
        for (int i = 0; i < count; ++i) {
            const uintptr_t mat = *(uintptr_t*)(data + i * 32 + 0x0C);
            if (mat >= 0x01000000 && mat != 0xDEADBEEF && HasXRayInOuterChain(mat)) {
                return true;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ++s_Faults;
    }
    return false;
}

static bool IsXRayCinemaTrack(void* track, void* trInst) {
    if (IsXRayActiveNow()) return true;
    if (HasXRayInOuterChain((uintptr_t)track) || HasXRayInOuterChain((uintptr_t)trInst)) {
        s_XRayCinemaActive.store(true, std::memory_order_relaxed);
        s_XRayActiveUntilMs.store(GetTickCount64() + 5000, std::memory_order_relaxed);
        return true;
    }
    return false;
}

static bool IsFighterActor(uintptr_t actor) {
    if (actor < 0x01000000 || actor == 0xDEADBEEF) return false;
    void* chars[2] = { GetP1Char(), GetP2Char() };
    for (void* ch : chars) {
        if (!ch) continue;
        if ((uintptr_t)ch == actor) return true;
        if (StageVisibility::Actor(ch) == actor) return true;
    }
    return false;
}

static bool IsFighterXRayHandle(uintptr_t actor) {
    if (actor < 0x01000000 || actor == 0xDEADBEEF) return false;
    void* chars[2] = { GetP1Char(), GetP2Char() };
    for (void* ch : chars) {
        if (!ch) continue;
        const uintptr_t skully = ResolveWeakHandleActor(ch, 0xA950);
        const uintptr_t meaty = ResolveWeakHandleActor(ch, 0xA968);
        if (skully == actor || meaty == actor) return true;
        __try {
            if (skully >= 0x01000000 && *(uintptr_t*)(skully + 8) == actor) return true;
            if (meaty >= 0x01000000 && *(uintptr_t*)(meaty + 8) == actor) return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return false;
}

static bool IsXRayComponent(uintptr_t component) {
    if (!IsEnabled()) return false;
    __try {
        if (component < 0x01000000 || component == 0xDEADBEEF) return false;
        char type[64];
        if (!StageVisibility::Name(*(uintptr_t*)(component + 0x30), type, sizeof(type))) return false;
        const bool isSkel = !std::strcmp(type, "SkeletalMeshComponent");
        const bool isStatic = !std::strcmp(type, "StaticMeshComponent");
        if (!isSkel && !isStatic) return false;

        const uintptr_t owner = *(uintptr_t*)(component + 0x48);
        // Never hide a main fighter actor's own body components!
        if (IsFighterActor(owner)) return false;
        if (IsFighterXRayHandle(owner)) return true;

        char ownerName[128] = {};
        char ownerPkg[128] = {};
        if (owner >= 0x01000000 && owner != 0xDEADBEEF) {
            StageVisibility::Name(owner, ownerName, sizeof(ownerName));
            StageVisibility::Name(StageVisibility::Root(owner), ownerPkg, sizeof(ownerPkg));
            if (IsXRayActorOrAsset(ownerPkg, ownerName)) return true;
        }

        const uintptr_t assetOff = isSkel ? 0x280 : 0x288;
        const uintptr_t asset = *(uintptr_t*)(component + assetOff);
        if (asset >= 0x01000000 && asset != 0xDEADBEEF) {
            char assetName[128] = {};
            char assetPkg[128] = {};
            StageVisibility::Name(asset, assetName, sizeof(assetName));
            StageVisibility::Name(StageVisibility::Root(asset), assetPkg, sizeof(assetPkg));
            if (IsXRayActorOrAsset(assetPkg, assetName)) return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ++s_Faults;
    }
    return false;
}

// Keep non-blood X-Ray VFX (like Raiden's teleport lightning) intact; blood is handled by Clean Fighters.
static bool ShouldSuppressParticle(uintptr_t /*asset*/) {
    return false;
}

static uint8_t FloatToByte(float v) {
    if (v <= 0.0f) return 0;
    if (v >= 1.0f) return 255;
    return (uint8_t)(v * 255.0f + 0.5f);
}

static void SetActorOutputDesaturation(uintptr_t actor, float value) {
    __try {
        if (actor < 0x01000000 || actor == 0xDEADBEEF) return;
        const uintptr_t vtbl = *(uintptr_t*)actor;
        if (vtbl < 0x00400000 || vtbl == 0xDEADBEEF) return;
        using SetDesatFn = void(__thiscall*)(void*, float);
        const SetDesatFn fn = *(SetDesatFn*)(vtbl + 0x150);
        if ((uintptr_t)fn >= 0x00400000 && (uintptr_t)fn < 0x00C60000) {
            fn((void*)actor, value);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ++s_Faults;
    }
}

// --- Native Hooks ---

static void __fastcall hkSpawnXRayActorsActivated(void* self, void*) {
    __try {
        if (self && (uintptr_t)self >= 0x01000000) {
            const uintptr_t seq = *(uintptr_t*)((uintptr_t)self + 0x24);
            if (seq >= 0x01000000 && seq != 0xDEADBEEF) {
                s_ActiveXRaySequence.store(seq, std::memory_order_relaxed);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ++s_Faults;
    }
    s_XRayCinemaActive.store(true, std::memory_order_relaxed);
    s_XRayActiveUntilMs.store(GetTickCount64() + 10000, std::memory_order_relaxed);
    s_SpawnXRayActorsActivated(self);
}

static void __fastcall hkDestroyXRayActors(void* self, void*) {
    s_DestroyXRayActors(self);
    s_XRayCinemaActive.store(false, std::memory_order_relaxed);
    s_XRayActiveUntilMs.store(0, std::memory_order_relaxed);
    s_ActiveXRaySequence.store(0, std::memory_order_relaxed);
    // Ensure fighters are never left desaturated after an X-Ray ends.
    if (IsEnabled()) {
        SetActorOutputDesaturation(StageVisibility::Actor(GetP1Char()), 0.0f);
        SetActorOutputDesaturation(StageVisibility::Actor(GetP2Char()), 0.0f);
    }
}

static void __fastcall hkActorSetHidden(void* actor, void*, uint32_t hidden) {
    if (IsEnabled() && IsXRayActiveNow()) {
        // Only force Skully/Meaty to stay hidden; never interfere with fighters or weapon props.
        if (!hidden && IsFighterXRayHandle((uintptr_t)actor)) {
            ++s_ActorHides;
            hidden = 1;
        }
    }
    s_ActorSetHidden(actor, hidden);
}

static void __fastcall hkBgndPostFxUpdate(void* self, void*, float pos, void* trInst, int bJump) {
    if (IsEnabled() && (IsXRayCinemaTrack(self, trInst) || TrackHasXRayBgndMaterial(self))) {
        s_XRayCinemaActive.store(true, std::memory_order_relaxed);
        s_XRayActiveUntilMs.store(GetTickCount64() + 5000, std::memory_order_relaxed);
        ++s_FilterBlocks;
        return;
    }
    s_BgndPostFxUpdate(self, pos, trInst, bJump);
}

static void __fastcall hkMaterialOverrideUpdate(void* self, void*, float pos, void* trInst, int bJump) {
    if (IsEnabled() && IsXRayCinemaTrack(self, trInst)) {
        ++s_MaterialBlocks;
        return;
    }
    s_MaterialOverrideUpdate(self, pos, trInst, bJump);
}

static void __fastcall hkPlayerMaterialsUpdate(void* self, void*, float pos, void* trInst, int bJump) {
    if (IsEnabled() && IsXRayCinemaTrack(self, trInst)) {
        ++s_MaterialBlocks;
        return;
    }
    s_PlayerMaterialsUpdate(self, pos, trInst, bJump);
}

static void __fastcall hkMaterialScalarUpdate(void* self, void*, float pos, void* trInst, int bJump) {
    if (IsEnabled() && IsXRayCinemaTrack(self, trInst)) {
        ++s_MaterialBlocks;
        return;
    }
    s_MaterialScalarUpdate(self, pos, trInst, bJump);
}

static void __fastcall hkFloatMatParamUpdate(void* self, void*, float pos, void* trInst, int bJump) {
    if (IsEnabled() && IsXRayCinemaTrack(self, trInst)) {
        ++s_MaterialBlocks;
        return;
    }
    s_FloatMatParamUpdate(self, pos, trInst, bJump);
}

static void __fastcall hkVectorMatParamUpdate(void* self, void*, float pos, void* trInst, int bJump) {
    if (IsEnabled() && IsXRayCinemaTrack(self, trInst)) {
        ++s_MaterialBlocks;
        return;
    }
    s_VectorMatParamUpdate(self, pos, trInst, bJump);
}

// UInterpTrackFloatProp::UpdateTrack (0x007A4110):
// Bit 3 (0x8) at [this + 0x78] is MK9's dedicated OutputDesaturation flag that drives the
// fighter Black & White filter via actor->vtable[+0x150](float desaturation).
static void __fastcall hkFloatPropUpdate(void* self, void*, float pos, void* trInst, int bJump) {
    if (IsEnabled()) {
        bool isDesatTrack = false;
        uintptr_t targetActor = 0;
        __try {
            if (self && (uintptr_t)self >= 0x01000000) {
                isDesatTrack = ((*(uint32_t*)((uintptr_t)self + 0x78)) & 8u) != 0;
            }
            if (isDesatTrack && trInst && (uintptr_t)trInst >= 0x01000000) {
                const uintptr_t groupInst = *(uintptr_t*)((uintptr_t)trInst + 0x24);
                if (groupInst >= 0x01000000 && groupInst != 0xDEADBEEF) {
                    targetActor = *(uintptr_t*)(groupInst + 0x3C);
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ++s_Faults;
        }
        if (isDesatTrack) {
            const float desiredDesat = s_UseCustomFilter.load(std::memory_order_relaxed)
                ? s_FilterDesaturation.load(std::memory_order_relaxed)
                : 0.0f;
            if (targetActor) {
                SetActorOutputDesaturation(targetActor, desiredDesat);
            }
            ++s_FilterBlocks;
            return;
        }
    }
    s_FloatPropUpdate(self, pos, trInst, bJump);
}

static void __fastcall hkFadeTranslucencyUpdate(void* self, void*, float pos, void* trInst, int bJump) {
    if (IsEnabled() && IsXRayCinemaTrack(self, trInst)) {
        ++s_FilterBlocks;
        return;
    }
    s_FadeTranslucencyUpdate(self, pos, trInst, bJump);
}

static void __fastcall hkPostProcessChainActivated(void* self, void*) {
    if (IsEnabled()) {
        bool isXRay = IsXRayActiveNow() || HasXRayInOuterChain((uintptr_t)self);
        if (!isXRay) {
            __try {
                const uintptr_t chain = *(uintptr_t*)((uintptr_t)self + 0xE4);
                if (chain >= 0x01000000 && chain != 0xDEADBEEF) {
                    isXRay = HasXRayInOuterChain(chain);
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                ++s_Faults;
            }
        }
        if (isXRay) {
            __try {
                const uintptr_t outLinks = *(uintptr_t*)((uintptr_t)self + 0xA0);
                if (outLinks >= 0x01000000 && outLinks != 0xDEADBEEF) {
                    *(uint32_t*)(outLinks + 0x18) |= 1u;
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                ++s_Faults;
            }
            ++s_FilterBlocks;
            return;
        }
    }
    s_PostProcessChainActivated(self);
}

static void __fastcall hkUpdatePostProcessSettings(void* self, void*, void* viewLocation) {
    const bool enabled = IsEnabled();
    const bool xrayNow = enabled && IsXRayActiveNow();
    const bool customAlways = enabled && s_UseCustomFilter.load(std::memory_order_relaxed) &&
                              s_PreviewFilterAlways.load(std::memory_order_relaxed);
    if (!enabled) {
        s_UpdatePostProcessSettings(self, viewLocation);
        return;
    }

    uintptr_t camActor = 0;
    uint32_t savedCamFlags = 0;
    bool strippedCamPP = false;

    uintptr_t playerCam = 0;
    uint32_t savedPlayerCamFlags = 0;
    bool strippedFadeTrans = false;

    __try {
        const uintptr_t pc = *(uintptr_t*)((uintptr_t)self + 0x3C);
        if (pc >= 0x01000000 && pc != 0xDEADBEEF) {
            const uintptr_t viewTarget = *(uintptr_t*)(pc + 0x1FC);
            if (viewTarget >= 0x01000000 && viewTarget != 0xDEADBEEF) {
                using CastCameraFn = uintptr_t(__cdecl*)(uintptr_t);
                camActor = ((CastCameraFn)0x0040EAF0)(viewTarget);
                if (camActor >= 0x01000000 && camActor != 0xDEADBEEF) {
                    const uint32_t flags = *(uint32_t*)(camActor + 0x1CC);
                    if ((flags & 4u) && (xrayNow || HasXRayInOuterChain(camActor))) {
                        savedCamFlags = flags;
                        *(uint32_t*)(camActor + 0x1CC) = flags & ~4u;
                        strippedCamPP = true;
                        ++s_FilterBlocks;
                    }
                }
            }
            playerCam = *(uintptr_t*)(pc + 0x1E8);
            if (playerCam >= 0x01000000 && playerCam != 0xDEADBEEF && xrayNow) {
                const uint32_t pflags = *(uint32_t*)(playerCam + 0x1DC);
                if (pflags & 4u) {
                    savedPlayerCamFlags = pflags;
                    *(uint32_t*)(playerCam + 0x1DC) = pflags & ~4u;
                    strippedFadeTrans = true;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ++s_Faults;
    }

    s_UpdatePostProcessSettings(self, viewLocation);

    __try {
        if (strippedCamPP && camActor) {
            *(uint32_t*)(camActor + 0x1CC) = savedCamFlags;
        }
        if (strippedFadeTrans && playerCam) {
            *(uint32_t*)(playerCam + 0x1DC) = savedPlayerCamFlags;
        }

        // Verified ULocalPlayer CurrentPPInfo (+0x74) offsets:
        //   +0xD8 = Desaturation (float 0.0..1.0)
        //   +0xDC = Brightness (float)
        //   +0xE0 = Tint FColor (B=+0xE0, G=+0xE1, R=+0xE2, A=+0xE3)
        if (xrayNow || customAlways) {
            if (s_UseCustomFilter.load(std::memory_order_relaxed)) {
                *(float*)((uintptr_t)self + 0xD8) = s_FilterDesaturation.load(std::memory_order_relaxed);
                *(float*)((uintptr_t)self + 0xDC) = s_FilterBrightness.load(std::memory_order_relaxed);
                uint8_t* tint = (uint8_t*)((uintptr_t)self + 0xE0);
                tint[0] = FloatToByte(s_FilterTintB.load(std::memory_order_relaxed));
                tint[1] = FloatToByte(s_FilterTintG.load(std::memory_order_relaxed));
                tint[2] = FloatToByte(s_FilterTintR.load(std::memory_order_relaxed));
                tint[3] = 255;
            } else if (xrayNow) {
                *(float*)((uintptr_t)self + 0xD8) = 0.0f;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ++s_Faults;
    }
}

static bool HideComponentPredicate(uintptr_t component) {
    if (!IsXRayComponent(component)) return false;
    ++s_ActorHides;
    return true;
}

static void Initialize() {
    static const BYTE sigBgndPostFx[]     = {0x53,0x8B,0xDC,0x83,0xEC,0x08,0x83,0xE4,0xF0,0x83,0xC4,0x04,0x55,0x8B,0x6B,0x04};
    static const BYTE sigMatOverride[]    = {0x55,0x8B,0xEC,0x6A,0xFF,0x68,0xD4,0x8F,0xBF,0x00,0x64,0xA1,0x00,0x00,0x00,0x00};
    static const BYTE sigPlayerMats[]     = {0x55,0x8B,0xEC,0x6A,0xFF,0x68,0x88,0x8B,0xBF,0x00,0x64,0xA1,0x00,0x00,0x00,0x00};
    static const BYTE sigMatScalar[]      = {0x55,0x8B,0xEC,0x6A,0xFF,0x68,0x00,0x95,0xBF,0x00,0x64,0xA1,0x00,0x00,0x00,0x00};
    static const BYTE sigFloatMatParam[]  = {0x55,0x8B,0xEC,0x53,0x57,0x8B,0xF9,0x8B,0x4D,0x0C,0x8B,0x41,0x24,0x8B,0x40,0x3C};
    static const BYTE sigVectorMatParam[] = {0x55,0x8B,0xEC,0x83,0xEC,0x1C,0x53,0x56,0x57,0x8B,0xF9,0x8B,0x4D,0x0C,0x8B,0x41};
    static const BYTE sigFloatProp[]      = {0x55,0x8B,0xEC,0x56,0x57,0x8B,0x7D,0x0C,0x8B,0x47,0x24,0x8B,0x40,0x3C,0x8B,0xF1};
    static const BYTE sigFadeTrans[]      = {0x55,0x8B,0xEC,0x8B,0x45,0x0C,0x8B,0x40,0x24,0x8B,0x40,0x3C,0x56,0x57,0x8B,0xF9};
    static const BYTE sigPPChain[]        = {0x8B,0x91,0xE4,0x00,0x00,0x00,0x85,0xD2,0x74,0x43,0x8B,0x81,0x94,0x00,0x00,0x00};
    static const BYTE sigSpawnXRay[]      = {0x55,0x8B,0xEC,0x81,0xEC,0xA8,0x00,0x00,0x00,0x53,0x8B,0xD9,0x8B,0x83,0x94,0x00};
    static const BYTE sigDestroyXRay[]    = {0x53,0x8B,0xD9,0x57,0x8B,0xBB,0x54,0xA9,0x00,0x00,0x85,0xFF,0x74,0x5E,0x81,0xFF};
    static const BYTE sigActorSetHidden[] = {0x55,0x8B,0xEC,0x8B,0x81,0x80,0x00,0x00,0x00,0x8B,0x55,0x08,0x56,0x8B,0xF0,0xD1};
    static const BYTE sigUpdatePP[]       = {0x53,0x8B,0xDC,0x83,0xEC,0x08,0x83,0xE4,0xF0,0x83,0xC4,0x04,0x55,0x8B,0x6B,0x04};

    struct Entry {
        const char* name;
        uintptr_t addr;
        const BYTE* sig;
        void* detour;
        void** orig;
    };
    const Entry entries[] = {
        {"BgndPostFx",          0x004C71B0, sigBgndPostFx,     (void*)hkBgndPostFxUpdate,         (void**)&s_BgndPostFxUpdate},
        {"MaterialOverride",    0x004B9670, sigMatOverride,    (void*)hkMaterialOverrideUpdate,   (void**)&s_MaterialOverrideUpdate},
        {"PlayerMaterials",     0x004AF6E0, sigPlayerMats,     (void*)hkPlayerMaterialsUpdate,    (void**)&s_PlayerMaterialsUpdate},
        {"MaterialScalar",      0x004C8E10, sigMatScalar,      (void*)hkMaterialScalarUpdate,     (void**)&s_MaterialScalarUpdate},
        {"FloatMatParam",       0x007A5C50, sigFloatMatParam,  (void*)hkFloatMatParamUpdate,      (void**)&s_FloatMatParamUpdate},
        {"VectorMatParam",      0x007A5D60, sigVectorMatParam, (void*)hkVectorMatParamUpdate,     (void**)&s_VectorMatParamUpdate},
        {"FloatPropDesat",      0x007A4110, sigFloatProp,      (void*)hkFloatPropUpdate,          (void**)&s_FloatPropUpdate},
        {"FadeTranslucency",    0x007AA950, sigFadeTrans,      (void*)hkFadeTranslucencyUpdate,   (void**)&s_FadeTranslucencyUpdate},
        {"PostProcessChain",    0x0072B9F0, sigPPChain,        (void*)hkPostProcessChainActivated,(void**)&s_PostProcessChainActivated},
        {"SpawnXRayActors",     0x008FDB10, sigSpawnXRay,      (void*)hkSpawnXRayActorsActivated, (void**)&s_SpawnXRayActorsActivated},
        {"DestroyXRayActors",   0x008ADF10, sigDestroyXRay,    (void*)hkDestroyXRayActors,        (void**)&s_DestroyXRayActors},
        {"ActorSetHidden",      0x00790890, sigActorSetHidden, (void*)hkActorSetHidden,           (void**)&s_ActorSetHidden},
        {"UpdatePostProcess",   0x0072E340, sigUpdatePP,       (void*)hkUpdatePostProcessSettings,(void**)&s_UpdatePostProcessSettings},
    };

    for (const auto& e : entries) {
        if (std::memcmp((void*)e.addr, e.sig, 16) != 0) {
            LogTrace("[XRAY VISUALS] Signature mismatch for %s at 0x%08X; disabled", e.name, (unsigned)e.addr);
            return;
        }
    }

    constexpr size_t N = sizeof(entries) / sizeof(entries[0]);
    bool created[N] = {};
    auto rollback = [&]() {
        for (int i = (int)N - 1; i >= 0; --i) {
            if (!created[i]) continue;
            MH_DisableHook((void*)entries[i].addr);
            MH_RemoveHook((void*)entries[i].addr);
            *entries[i].orig = nullptr;
        }
    };

    for (size_t i = 0; i < N; ++i) {
        const MH_STATUS st = MH_CreateHook((void*)entries[i].addr, entries[i].detour, entries[i].orig);
        if (st != MH_OK) {
            LogTrace("[XRAY VISUALS] CreateHook %s failed: %d", entries[i].name, (int)st);
            rollback();
            return;
        }
        created[i] = true;
    }
    for (size_t i = 0; i < N; ++i) {
        const MH_STATUS st = MH_EnableHook((void*)entries[i].addr);
        if (st != MH_OK) {
            LogTrace("[XRAY VISUALS] EnableHook %s failed: %d", entries[i].name, (int)st);
            rollback();
            return;
        }
    }
    StageVisibility::s_ExtraHidePredicate = &HideComponentPredicate;
    s_Ready.store(true, std::memory_order_release);
    LogTrace("[XRAY VISUALS] Native X-Ray visual & filter suppression hooks active (%u hooks)", (unsigned)N);
}

static void Tick(bool requested, bool useCustomFilter, bool previewAlways,
                 float desaturation, float brightness, const float tintRgb[3]) {
    s_Enabled.store(requested && s_Ready.load(std::memory_order_relaxed), std::memory_order_relaxed);
    s_UseCustomFilter.store(useCustomFilter, std::memory_order_relaxed);
    s_PreviewFilterAlways.store(previewAlways, std::memory_order_relaxed);
    s_FilterDesaturation.store(desaturation, std::memory_order_relaxed);
    s_FilterBrightness.store(brightness, std::memory_order_relaxed);
    if (tintRgb) {
        s_FilterTintR.store(tintRgb[0], std::memory_order_relaxed);
        s_FilterTintG.store(tintRgb[1], std::memory_order_relaxed);
        s_FilterTintB.store(tintRgb[2], std::memory_order_relaxed);
    }
}

} // namespace XRayVisuals
} // namespace MK9TradeFix
