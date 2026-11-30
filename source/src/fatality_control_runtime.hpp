#pragma once
// Included only by extra_gameplay.cpp.
// Two-level native Fatality control:
//   Mode 0 (OFF):                Vanilla behavior (fatalities enabled).
//   Mode 1 (BLOCK_TO_JAB):       Hooks MK9's 4 dedicated native finisher eligibility checks
//                                BEFORE input acceptance or Finish-Him timer lock:
//                                  - 0x008A70D0: CPU AI Fatality check (ret 0)
//                                  - 0x008A9F90: Fatality & Stage Fatality eligibility (ret 0x1C)
//                                  - 0x008AA0D0: Babality eligibility (ret 0x1C)
//                                  - 0x0089BA50: Babality condition check (ret 8)
//                                Human & Ladder CPU finishers cleanly fall through to normal
//                                attacks (Jab / FP / 1) without affecting specials or hanging.
//   Mode 2 (INVISIBLE_FATALITY): Fatalities execute natively (zero UE3 SetHidden calls) while
//                                D3D9 DrawIndexedPrimitive skips skinned fighters, gore props &
//                                3D VFX during the fatality.
#include <atomic>
#include <cctype>
#include <cstring>
#include "hook_pair.hpp"

namespace MK9TradeFix { namespace FatalityControl {

    static std::atomic<int>      s_Mode{0};
    static std::atomic<bool>     s_VMHookReady{false};
    static std::atomic<bool>     s_FinisherHooksReady{false};
    static std::atomic<bool>     s_FatalityVisualHideActive{false};
    static std::atomic<uint64_t> s_FatalityHideUntilMs{0};
    static std::atomic<unsigned> s_BlockedCommands{0};
    static std::atomic<unsigned> s_HiddenDraws{0};
    static std::atomic<unsigned> s_Faults{0};

    static inline bool ContainsInsensitive(const char* haystack, const char* needle) {
        if (!haystack || !needle || !*needle) return false;
        const size_t nlen = std::strlen(needle);
        for (size_t i = 0; haystack[i]; ++i) {
            size_t j = 0;
            while (j < nlen && haystack[i + j] &&
                   std::tolower((unsigned char)haystack[i + j]) == std::tolower((unsigned char)needle[j])) {
                ++j;
            }
            if (j == nlen) return true;
        }
        return false;
    }

    inline bool IsFatalityName(const char* name) {
        if (!name || !*name) return false;
        if (ContainsInsensitive(name, "no_fatality") ||
            ContainsInsensitive(name, "fatality_background")) {
            return false;
        }
        return ContainsInsensitive(name, "fatality") ||
               ContainsInsensitive(name, "babality") ||
               ContainsInsensitive(name, "stage_fatal") ||
               ContainsInsensitive(name, "animality") ||
               ContainsInsensitive(name, "friendship");
    }

    inline bool IsEndOfFatalityName(const char* name) {
        if (!name || !*name) return false;
        return ContainsInsensitive(name, "winpose") ||
               ContainsInsensitive(name, "victory") ||
               ContainsInsensitive(name, "return_to_stance");
    }

    static int FighterIndexForVM(void* vm) {
        if (!vm || (uintptr_t)vm < 0x01000000) return -1;
        void* fighters[2] = { GetP1Char(), GetP2Char() };
        __try {
            for (int i = 0; i < 2; ++i) {
                void* f = fighters[i];
                if (!f || (uintptr_t)f < 0x01000000) continue;
                void* fvm = *(void**)((uintptr_t)f + 0x2FA4);
                if (fvm == vm) return i;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) { ++s_Faults; }
        return -1;
    }

    // Mirrors native MKScriptVM_LoadFunctionIntoThread (0x0045A570) name resolution.
    static bool ResolveScriptFuncName(void* scriptPkg, int funcIdx, char* outBuf, size_t outSize) {
        if (!scriptPkg || (uintptr_t)scriptPkg < 0x00400000 || funcIdx == 0 || !outBuf || outSize == 0) return false;
        outBuf[0] = '\0';
        __try {
            uintptr_t pkg = (uintptr_t)scriptPkg;
            const char* sym = nullptr;
            if (funcIdx > 0) {
                uint32_t count = *(uint32_t*)(pkg + 0x20);
                uintptr_t table = *(uintptr_t*)(pkg + 0x8C);
                if ((uint32_t)funcIdx <= count && table >= 0x00400000 && table < 0x7FFE0000) {
                    uintptr_t desc = *(uintptr_t*)(table + ((uint32_t)funcIdx - 1u) * 4u);
                    if (desc >= 0x00400000 && desc < 0x7FFE0000) {
                        sym = *(const char**)desc;
                    }
                }
            } else {
                uint32_t idx = (uint32_t)funcIdx & 0x7FFFFFFFu;
                uintptr_t impTable = *(uintptr_t*)(pkg + 0x94);
                if (idx > 0 && idx < 4096 && impTable >= 0x00400000 && impTable < 0x7FFE0000) {
                    uintptr_t impEntry = *(uintptr_t*)(impTable + (idx - 1u) * 4u);
                    if (impEntry >= 0x00400000 && impEntry < 0x7FFE0000) {
                        sym = *(const char**)impEntry;
                    }
                }
            }
            if (!sym || (uintptr_t)sym < 0x00400000 || (uintptr_t)sym >= 0x7FFE0000) return false;
            size_t len = 0;
            while (len + 1 < outSize) {
                char c = sym[len];
                if (c == '\0') break;
                if ((unsigned char)c < 0x20 || (unsigned char)c > 0x7E) return false;
                outBuf[len++] = c;
            }
            outBuf[len] = '\0';
            return len > 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ++s_Faults;
            outBuf[0] = '\0';
            return false;
        }
    }

    static uint32_t ReadU32Safe(uintptr_t addr, bool& ok) {
        __try { ok = true; return *(uint32_t*)addr; }
        __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; ++s_Faults; return 0; }
    }

    // --- Native Hooks ---

    // 1. CPU AI Fatality check (0x008A70D0): int __thiscall(void* self), ret 0
    typedef int (__fastcall *CheckAIFatalityFn)(void* self, void* edx);
    static CheckAIFatalityFn s_OrigCheckAIFatality = nullptr;

    static int __fastcall HookCheckAIFatality(void* self, void* edx) {
        if (s_Mode.load(std::memory_order_relaxed) == 1) {
            ++s_BlockedCommands;
            return 0;
        }
        return s_OrigCheckAIFatality ? s_OrigCheckAIFatality(self, edx) : 0;
    }

    // 2. Fatality & Stage Fatality eligibility (0x008A9F90): int __thiscall(PlayerInfo*, 7 args), ret 0x1C
    typedef int (__fastcall *CheckFinisherEligFn)(void* self, void* edx, void* a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7);
    static CheckFinisherEligFn s_OrigCheckFatalityElig = nullptr;
    static CheckFinisherEligFn s_OrigCheckBabalityElig = nullptr;

    static int __fastcall HookCheckFatalityElig(void* self, void* edx, void* a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7) {
        if (s_Mode.load(std::memory_order_relaxed) == 1) {
            ++s_BlockedCommands;
            return 0;
        }
        return s_OrigCheckFatalityElig ? s_OrigCheckFatalityElig(self, edx, a1, a2, a3, a4, a5, a6, a7) : 0;
    }

    // 3. Babality eligibility (0x008AA0D0): int __thiscall(PlayerInfo*, 7 args), ret 0x1C
    static int __fastcall HookCheckBabalityElig(void* self, void* edx, void* a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7) {
        if (s_Mode.load(std::memory_order_relaxed) == 1) {
            ++s_BlockedCommands;
            return 0;
        }
        return s_OrigCheckBabalityElig ? s_OrigCheckBabalityElig(self, edx, a1, a2, a3, a4, a5, a6, a7) : 0;
    }

    // 4. Babality condition check (0x0089BA50): int __thiscall(PlayerInfo*, void*, void*), ret 8
    typedef int (__fastcall *CheckBabalityCondFn)(void* self, void* edx, void* a1, void* a2);
    static CheckBabalityCondFn s_OrigCheckBabalityCond = nullptr;

    static int __fastcall HookCheckBabalityCond(void* self, void* edx, void* a1, void* a2) {
        if (s_Mode.load(std::memory_order_relaxed) == 1) {
            ++s_BlockedCommands;
            return 0;
        }
        return s_OrigCheckBabalityCond ? s_OrigCheckBabalityCond(self, edx, a1, a2) : 0;
    }

    // 5. MKScriptVM_SwitchThreadFunction (0x0045C610): __thiscall(void* vm, void* scriptPkg, int funcIdx)
    // Used ONLY to detect Fatality start/end for Mode 2 (Invisible Fatality).
    typedef void (__fastcall *VMXferFn)(void* vm, void* edx, void* scriptPkg, int funcIdx);
    static VMXferFn s_OrigVMXfer = nullptr;

    static void __fastcall HookVMXfer(void* vm, void* edx, void* scriptPkg, int funcIdx) {
        if (s_Mode.load(std::memory_order_relaxed) == 2) {
            const int playerIdx = FighterIndexForVM(vm);
            if (playerIdx >= 0) {
                char funcName[96] = {};
                if (ResolveScriptFuncName(scriptPkg, funcIdx, funcName, sizeof(funcName))) {
                    if (IsFatalityName(funcName)) {
                        s_FatalityHideUntilMs.store(GetTickCount64() + 12000, std::memory_order_relaxed);
                        if (!s_FatalityVisualHideActive.exchange(true)) {
                            LogTrace("[FATALITY CONTROL] Invisible Fatality: '%s' started -> D3D9 hiding fighters, props & VFX", funcName);
                        }
                    } else if (s_FatalityVisualHideActive.load(std::memory_order_relaxed) &&
                               IsEndOfFatalityName(funcName)) {
                        s_FatalityVisualHideActive.store(false, std::memory_order_relaxed);
                        LogTrace("[FATALITY CONTROL] Invisible Fatality: '%s' -> restoring D3D9 draws", funcName);
                    }
                }
            }
        }
        if (s_OrigVMXfer) s_OrigVMXfer(vm, edx, scriptPkg, funcIdx);
    }

    static void Initialize() {
        static const BYTE sigVMXfer[]       = {0x55,0x8B,0xEC,0x53,0x8B,0x5D,0x08,0x56,0x8B,0xF1};
        static const BYTE sigAIFatality[]   = {0x55,0x8B,0xEC,0x51,0xA1,0xB4,0xF4,0xDE,0x00,0x83,0xB8,0x94,0x01,0x00,0x00,0x00};
        static const BYTE sigFatalityElig[] = {0x55,0x8B,0xEC,0x51,0xA1,0xB4,0xF4,0xDE,0x00,0x83,0xB8,0x94,0x01,0x00,0x00,0x00};
        static const BYTE sigBabalityElig[] = {0x55,0x8B,0xEC,0x51,0x56,0x8B,0xF1,0xE8,0x74,0x18,0xFF,0xFF,0x85,0xC0,0x75,0x07};
        static const BYTE sigBabalityCond[] = {0x55,0x8B,0xEC,0x57,0x8B,0xF9,0xE8,0xF5,0xFE,0xFF,0xFF,0x85,0xC0,0x75,0x07,0x33};

        if (std::memcmp((void*)0x0045C610, sigVMXfer, sizeof(sigVMXfer)) == 0) {
            if (MH_CreateHook((void*)0x0045C610, (void*)HookVMXfer, (void**)&s_OrigVMXfer) == MH_OK &&
                MH_EnableHook((void*)0x0045C610) == MH_OK) {
                s_VMHookReady.store(true);
            } else {
                MH_RemoveHook((void*)0x0045C610);
                s_OrigVMXfer = nullptr;
            }
        }

        struct Entry { const char* name; uintptr_t addr; const BYTE* sig; void* detour; void** orig; };
        const Entry finishers[] = {
            {"CheckAIFatality",   0x008A70D0, sigAIFatality,   (void*)HookCheckAIFatality,   (void**)&s_OrigCheckAIFatality},
            {"CheckFatalityElig", 0x008A9F90, sigFatalityElig, (void*)HookCheckFatalityElig, (void**)&s_OrigCheckFatalityElig},
            {"CheckBabalityElig", 0x008AA0D0, sigBabalityElig, (void*)HookCheckBabalityElig, (void**)&s_OrigCheckBabalityElig},
            {"CheckBabalityCond", 0x0089BA50, sigBabalityCond, (void*)HookCheckBabalityCond, (void**)&s_OrigCheckBabalityCond},
        };

        bool sigsOk = true;
        for (const auto& e : finishers) {
            if (std::memcmp((void*)e.addr, e.sig, 16) != 0) {
                LogTrace("[FATALITY CONTROL] Signature mismatch for %s at 0x%08X", e.name, (unsigned)e.addr);
                sigsOk = false;
            }
        }
        if (sigsOk) {
            bool created[4] = {};
            bool ok = true;
            for (int i = 0; i < 4; ++i) {
                if (MH_CreateHook((void*)finishers[i].addr, finishers[i].detour, finishers[i].orig) != MH_OK) {
                    ok = false; break;
                }
                created[i] = true;
            }
            if (ok) {
                for (int i = 0; i < 4; ++i) {
                    if (MH_EnableHook((void*)finishers[i].addr) != MH_OK) { ok = false; break; }
                }
            }
            if (!ok) {
                for (int i = 3; i >= 0; --i) {
                    if (!created[i]) continue;
                    MH_DisableHook((void*)finishers[i].addr);
                    MH_RemoveHook((void*)finishers[i].addr);
                    *finishers[i].orig = nullptr;
                }
            } else {
                s_FinisherHooksReady.store(true);
            }
        }

        LogTrace("[FATALITY CONTROL] Hooks initialized (VMXfer=%s, FinisherCheck=%s)",
                 s_VMHookReady.load() ? "ready" : "unavailable",
                 s_FinisherHooksReady.load() ? "ready" : "unavailable");
    }

    static void Tick(void* /*p1*/, void* /*p2*/, int requestedMode) {
        if (requestedMode < 0 || requestedMode > 2) requestedMode = 0;
        s_Mode.store(requestedMode, std::memory_order_relaxed);

        if (!IsMatchActive()) {
            s_FatalityVisualHideActive.store(false, std::memory_order_relaxed);
            return;
        }

        bool ok = false;
        const uint32_t phase = ReadU32Safe(0x00E89B74, ok);
        if (!ok) return;

        if ((phase != 8 && phase != 11) || requestedMode != 2) {
            s_FatalityVisualHideActive.store(false, std::memory_order_relaxed);
        }
    }

    static void ApplyPendingJabInput(int /*playerIdx*/, XINPUT_STATE* /*pState*/) {}

    inline bool ShouldBlockFatalityExecution() {
        return s_Mode.load(std::memory_order_relaxed) == 1;
    }

    inline bool IsVisualHideActive() {
        if (s_Mode.load(std::memory_order_relaxed) != 2) return false;
        if (!s_FatalityVisualHideActive.load(std::memory_order_relaxed)) return false;
        if (!IsMatchActive()) {
            s_FatalityVisualHideActive.store(false, std::memory_order_relaxed);
            return false;
        }
        bool ok = false;
        const uint32_t phase = ReadU32Safe(0x00E89B74, ok);
        if (!ok || (phase != 8 && phase != 11)) {
            s_FatalityVisualHideActive.store(false, std::memory_order_relaxed);
            return false;
        }
        if (GetTickCount64() > s_FatalityHideUntilMs.load(std::memory_order_relaxed)) {
            s_FatalityVisualHideActive.store(false, std::memory_order_relaxed);
            return false;
        }
        return true;
    }

    inline bool IsBlackoutActive() {
        return false;
    }

} } // namespace MK9TradeFix::FatalityControl
