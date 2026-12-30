// Hooks compiled into the library of data/gamelogic.dll. Every address belongs to the disc's version
// (title 415608B2, media 13B1B679), as pinned in disc-manifest.json.
#include "spidermaneot_gamelogic_pch.h"

#include <rex/logging/log_category.h>

#include "gamelogic_hooks.h"

namespace {
std::atomic<const spidermaneot::ModuleSwitches*> g_switches{nullptr};

bool On(std::atomic<bool> spidermaneot::ModuleSwitches::*which) {
  const spidermaneot::ModuleSwitches* switches = g_switches.load(std::memory_order_relaxed);
  return switches && (switches->*which).load(std::memory_order_relaxed);
}

// Damage of -1 is the game's own way to end the player (a fall out of the world, a failed scene);
// it still counts, or the scene would wait for ever.
void NoDamage(uint8_t* base, uint32_t damage) {
  if (On(&spidermaneot::ModuleSwitches::invincible) && REX_LOAD_U32(damage) != 0xFFFFFFFF) {
    REX_STORE_U32(damage, 0);
  }
}
}  // namespace

// HealthManager and ShieldManager: take the damage in the first word at r4 from the player's health
// or shield.
REX_EXTERN(__imp__sub_88149928);
REX_HOOK_RAW(sub_88149928) {
  NoDamage(base, ctx.r4.u32);
  __imp__sub_88149928(ctx, base);
}

REX_EXTERN(__imp__sub_881A8CF8);
REX_HOOK_RAW(sub_881A8CF8) {
  NoDamage(base, ctx.r4.u32);
  __imp__sub_881A8CF8(ctx, base);
}

// The module's frame, on the game's main thread. The caller's registers are put back before the
// game's own work.
REX_EXTERN(__imp__sub_88229C50);
REX_HOOK_RAW(sub_88229C50) {
  const PPCContext saved = ctx;
  ctx.r1.u64 -= 512;  // below the caller's frame
  ctx.r3.u64 = spidermaneot::kFrameMagic;
  REX_CALL_INDIRECT_FUNC(spidermaneot::kFrameCall);
  g_switches.store(reinterpret_cast<const spidermaneot::ModuleSwitches*>(ctx.r3.u64),
                   std::memory_order_relaxed);
  ctx = saved;
  __imp__sub_88229C50(ctx, base);
}

// The enemies' base class, for soldiers, robots and bosses: applies the strike at r4 to the enemy at
// r3. The strike holds the damage at +16 and the handles of the attacker and its owner at +28 and
// +32; the enemy's health is the integer at +92.
constexpr uint32_t kPlayers[] = {0x883EBD68, 0x883EBE34};  // handles of the two Spider-Men
constexpr int32_t kDeadly = 1'000'000;

REX_EXTERN(__imp__sub_880F11B8);
REX_HOOK_RAW(sub_880F11B8) {
  if (On(&spidermaneot::ModuleSwitches::one_hit_kills)) {
    const uint32_t strike = ctx.r4.u32;
    const uint32_t attacker = REX_LOAD_U32(strike + 28), owner = REX_LOAD_U32(strike + 32);
    for (const uint32_t address : kPlayers) {
      const uint32_t player = REX_LOAD_U32(address);
      if (player != 0xFFFFFFFF && (attacker == player || owner == player)) {
        REX_STORE_U32(strike + 16, kDeadly);
      }
    }
  }
  __imp__sub_880F11B8(ctx, base);
}
