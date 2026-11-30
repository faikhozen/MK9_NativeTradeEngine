# MK9 Native Physical Trade Engine — v0.6710b-rc1 (Candidate Release)

## Changes

### Super Meter Override & Menu Bar Placement
- **Moved to top menu bar:** Relocated the `Super Meter` (`NORMAL` / `FULL` / `REFILL`) selector to the main console top menu bar right next to `Display:` (removed duplicate dropdowns from the Reversal Settings and Record/Replay tabs).
- **Available in Training Mode regardless of P2 Dummy control:** The `Super Meter` override is now usable in Practice / Training Mode even when Player 2 Dummy is not set to `Human` (e.g., `AI / Stand`).
- **Native FULL guard:** Automatically disabled when the in-game Practice Options `Super Meter` is set to `FULL`, or when outside Practice / Training Mode.

### Gore / Blood Disabling (`Clean Fighters`)
- **Blood particle & decal suppression:** Hooks native `SetTemplate` (`0x007D0500`) and `ActivateSystem` (`0x007CE610`) to synchronously intercept and clear blood `ParticleSystem` templates before they can emit particles or decals, and sweeps already-active blood `ParticleSystemComponent` instances when toggled on mid-match.
- **Targeted asset filtering:** Restricted to `FX_Blood` packages and explicitly named `Blood_*` / `FX_Blood*` particle assets inside `FightingArt`, `CHAR_*`, and `FX_CHAR_*` packages so fighter projectiles and non-blood VFX remain unaffected.
- **Cosmetic battle-damage mesh reset:** Monitors P1/P2 `SkeletalMeshComponent` damage regions and invokes the native no-damage preset reset (`0x00894960`, `CDRPRESET_NoDamage`) to keep fighters clean without touching health, hit reactions, or gameplay logic.
- **Preset persistence & UI:** Exposed via `Clean fighters: no blood or battle damage` with live counters (`Blood effects cleared`, `Mesh resets`, `Faults`) and persisted in preset configs (`disableBlood`).

### Three-Level Fatality Disabling (`FatalityControl`)
Exposed under **Clean Fighters & Fatality Control** in the **3D Visualizer & Display** tab and persisted in presets (`fatalityDisableMode`):
- **Level 1 — No Fatalities Code (Skip Finish Him/Her):** Behaves like a "No Fatalities" Kombat Kode is always active. Blocks all fatality/stage-fatality/babality triggers and immediately resolves Finish Him/Her (`phase == 11` / `0x00E89B80 & 0x00400000`) to a clean stumble-back KO via the native sequence (`0x0089B270` dizzy check -> `0x00E89B80 |= 0x00200000` -> `r_common_death_header_stumble_back` via `0x008A0090`).
- **Level 2 — Block During Finish Him/Her (Human & CPU):** Finish Him/Her plays out normally so the dizzy opponent can be finished with regular attacks, but neither Human players nor CPU AI can trigger or execute any Fatality, Stage Fatality, or Babality. Enforced across native move eligibility (`0x008A1EF0`, `type == 15` `fatality_attack`), scripted command queries (`0x008CBD10`), and fighter VM transfers (`MKScriptVM_SwitchThreadFunction` at `0x0045C610`).
- **Level 3 — Allow Fatalities (Pitch Black Screen):** Fatalities execute normally, but the game viewport turns 100% pitch black for the duration of the fatality via `FatalityCinemaPdata` constructor/destructor hooks (`0x00897EB0` / `0x00898070`) and active fatality script tracking, restoring automatically once the fatality ends.

## Verification
- **Binary:** `dinput8.dll` (x86)
- **SHA-256:** `9cc1ce8e3291179b2db194b4b0eadfb0ccbf140842a389f4f27c072b24e43e43`
