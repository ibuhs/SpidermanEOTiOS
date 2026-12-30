// Cheats: the game's own functions and leftover developer switches, plus two hooks in the game's
// module (game-fixes/gamelogic_fixes.cpp).
//
// Everything runs on the game's main thread, from the module's frame (see gamelogic_hooks.h).
// Addresses at 0x88000000 belong to data/gamelogic.dll, the rest to default.xex 0.0.0.2 (title
// 415608B2, media 13B1B679).

#include "spidermaneot_pch.h"

#include "cheats.h"
#include "gamelogic_hooks.h"

#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstring>

#include <rex/logging/log_category.h>

#ifdef SPIDERMANEOT_TEST_COMMANDS
// Queued commands of the macOS build (mac-app/test_commands.cpp).
void RunTestCommands(PPCContext& ctx, uint8_t* base);
#endif

namespace spidermaneot {
namespace {

enum class Act { kInvincible, kEnergy, kOneHit, kHeal, kPortalEnergy, kGoldenSpiders, kSkip };

struct Entry {
  Cheat cheat;
  Act act;
  uint32_t value;  // an amount
};

constexpr const char* kFight = "While switched on";
constexpr const char* kGifts = "Gifts, saved at the next checkpoint";
constexpr const char* kStuck = "Stuck?";

constexpr std::array kEntries{
    Entry{{kFight, "Invincible", "Hits take no health and no shield.", true}, Act::kInvincible, 0},
    Entry{{kFight, "Unlimited stamina", "Special moves cost nothing.", true}, Act::kEnergy, 0},
    Entry{{kFight, "One-hit kills", "", true}, Act::kOneHit, 0},
    Entry{{kGifts, "Full health and shield", "", false}, Act::kHeal, 0},
    Entry{{kGifts, "10,000 Portal Energy", "Buys combat abilities", false}, Act::kPortalEnergy, 10000},
    Entry{{kGifts, "100,000 Portal Energy", "", false}, Act::kPortalEnergy, 100000},
    Entry{{kGifts, "25 Golden Spiders", "Buy health and stamina", false}, Act::kGoldenSpiders, 25},
    Entry{{kStuck, "Skip this part", "Loads the next checkpoint", false}, Act::kSkip, 0},
};

constexpr auto kCheats = [] {
  std::array<Cheat, kEntries.size()> cheats{};
  for (size_t i = 0; i < cheats.size(); ++i) {
    cheats[i] = kEntries[i].cheat;
  }
  return cheats;
}();

constexpr uint32_t kMessages = 0x883CA22C;       // table of the message functions
constexpr uint32_t kGameState = 0x883CA0FC;      // 2 in play
constexpr uint32_t kStoryLevel = 0x883C2214;     // 90 to 92, one for each act; -1 in the menus
// The game has a record for each of its two Spider-Men and says which one is played; 2 is neither.
constexpr uint32_t kWhichPlayer = 0x883C2268;
constexpr uint32_t kPlayerRecordSize = 204;
constexpr uint32_t kPlayerHealth = 0x883EBDE0;   // the first one's health manager, -1 for none
constexpr uint32_t kShield = 0x883CA2FC;         // the shield's maximum, then what is left of it
constexpr uint32_t kFreeSpecials = 0x883CA037;   // a byte: special moves cost nothing
constexpr uint32_t kHealFully = 0xA05DE14A;      // a message to the health manager
constexpr uint32_t kAddPortalEnergy = 0x88266D70;
constexpr uint32_t kAddGoldenSpiders = 0x88266E00;

// The developers' level selector: 158 rows of act, chapter, zone and checkpoint, in story order.
constexpr uint32_t kPlaces = 0x883C1750;
constexpr uint32_t kPlaceCount = 158;
constexpr uint32_t kZone = 0x883C2168;
constexpr uint32_t kCheckpoint = 0x883C216C;

constexpr auto kPatience = std::chrono::seconds(2);
// A checkpoint asked for as a level begins never finishes loading.
constexpr auto kSettled = std::chrono::seconds(5);
constexpr auto kSkipPause = std::chrono::seconds(15);  // a second tap must not skip twice

std::array<std::atomic<bool>, kEntries.size()> g_on{};
std::atomic<uint32_t> g_requests{0};  // one bit per gift asked for and not given yet
std::atomic<CheatState> g_state{CheatState::kIdle};
std::atomic<int64_t> g_requested_at{0};
bool g_free_specials = false;  // game thread only: the byte was set here
ModuleSwitches g_switches;
int64_t g_in_play_since = 0;  // only read in play, on the game's main thread

int64_t Now() { return std::chrono::steady_clock::now().time_since_epoch().count(); }

uint32_t Load(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, sizeof(value));
  return __builtin_bswap32(value);
}

void Store(uint8_t* base, uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(base + address, &value, sizeof(value));
}

void Call(PPCContext& ctx, uint8_t* base, uint32_t function, uint32_t r3, uint32_t r4 = 0) {
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  REX_CALL_INDIRECT_FUNC(function);
}

uint32_t PlayerHealth(const uint8_t* base) {
  const uint32_t which = Load(base, kWhichPlayer);
  return which < 2 ? Load(base, kPlayerHealth + which * kPlayerRecordSize) : 0xFFFFFFFF;
}

bool InPlay(const uint8_t* base) {
  const uint32_t level = Load(base, kStoryLevel);
  return Load(base, kGameState) == 2 && level >= 90 && level <= 92 && PlayerHealth(base) != 0xFFFFFFFF;
}

void ApplySwitches(uint8_t* base) {
  const auto on = [](Act act) {
    for (size_t i = 0; i < kEntries.size(); ++i) {
      if (kEntries[i].act == act) {
        return g_on[i].load(std::memory_order_relaxed);
      }
    }
    return false;
  };
  g_switches.invincible.store(on(Act::kInvincible));
  g_switches.one_hit_kills.store(on(Act::kOneHit));
  // The game's own boss scenes set and clear this byte too, so only a value set here is cleared.
  if (on(Act::kEnergy)) {
    base[kFreeSpecials] = 1;
    g_free_specials = true;
  } else if (g_free_specials) {
    base[kFreeSpecials] = 0;
    g_free_specials = false;
  }
}

// Starts the row after the current zone and checkpoint, as the level selector starts one
// (sub_88246DA8).
bool SkipPlace(PPCContext& ctx, uint8_t* base) {
  static int64_t last = 0;
  if (last && g_requested_at.load() - last < std::chrono::nanoseconds(kSkipPause).count()) {
    return false;
  }
  const uint32_t zone = Load(base, kZone), checkpoint = Load(base, kCheckpoint);
  uint32_t place = 0;
  while (place < kPlaceCount && (Load(base, kPlaces + 16 * place + 8) != zone ||
                                 Load(base, kPlaces + 16 * place + 12) != checkpoint)) {
    ++place;
  }
  if (place + 1 >= kPlaceCount) {
    REXLOG_INFO("Cheats: no part after zone {} checkpoint {}", zone, checkpoint);
    return false;
  }
  const uint32_t row = kPlaces + 16 * (place + 1), act = Load(base, row);
  REXLOG_INFO("Cheats: part {} -> {}", place, place + 1);
  last = Now();
  Store(base, 0x883C2154, act);
  Store(base, 0x883C9960, act);
  Call(ctx, base, 0x88217E30, Load(base, row + 8), Load(base, row + 12));
  Store(base, 0x883C9864, 0);
  base[0x883CA101] = 0;
  Store(base, 0x883C21A0, 0);
  Call(ctx, base, 0x88282738, 0);
  Call(ctx, base, 0x881F0240, 89 + act, 0);
  return true;
}

bool Give(PPCContext& ctx, uint8_t* base, const Entry& entry) {
  if (!InPlay(base)) {
    return false;
  }
  switch (entry.act) {
    case Act::kHeal:
      ctx.r5.u64 = kHealFully;
      ctx.r6.u64 = 0;
      Call(ctx, base, Load(base, Load(base, kMessages)), PlayerHealth(base));
      Store(base, kShield + 4, Load(base, kShield));
      return true;
    case Act::kPortalEnergy:
      Call(ctx, base, kAddPortalEnergy, entry.value);
      return true;
    case Act::kGoldenSpiders:
      Call(ctx, base, kAddGoldenSpiders, entry.value);
      return true;
    case Act::kSkip:
      return Now() - g_in_play_since > std::chrono::nanoseconds(kSettled).count() &&
             SkipPlace(ctx, base);
    default:
      return false;
  }
}

void Frame(PPCContext& ctx, uint8_t* base) {
  ApplySwitches(base);
  if (!InPlay(base)) {
    g_in_play_since = Now();
  }
  const uint32_t requests = g_requests.load(std::memory_order_acquire);
  if (!requests) {
    return;
  }
  const int request = std::countr_zero(requests);  // one a frame
  const bool given = Give(ctx, base, kEntries[request]);
  if (given || Now() - g_requested_at.load() > std::chrono::nanoseconds(kPatience).count()) {
    REXLOG_INFO("Cheats: {}: {}", kEntries[request].cheat.name, given ? "done" : "not possible now");
    g_requests.fetch_and(~(1u << request));
    g_state.store(given ? CheatState::kDone : CheatState::kNotNow);
  }
}
}  // namespace

std::span<const Cheat> Cheats() { return kCheats; }

void SetCheat(size_t index, bool on) {
  if (index < g_on.size() && kEntries[index].cheat.is_switch) {
    g_on[index].store(on, std::memory_order_relaxed);
    REXLOG_INFO("Cheats: {} {}", kEntries[index].cheat.name, on ? "on" : "off");
  }
}

bool CheatIsOn(size_t index) {
  return index < g_on.size() && g_on[index].load(std::memory_order_relaxed);
}

void RunCheat(size_t index) {
  if (index >= kEntries.size() || kEntries[index].cheat.is_switch) {
    return;
  }
  g_requested_at.store(Now());
  g_state.store(CheatState::kWaiting);
  g_requests.fetch_or(1u << index, std::memory_order_release);
}

CheatState GetCheatState() {
  // The frame stops in some loading screens; do not leave the panel waiting.
  if (g_state.load() == CheatState::kWaiting &&
      Now() - g_requested_at.load() > 2 * std::chrono::nanoseconds(kPatience).count()) {
    if (g_requests.exchange(0)) {
      g_state.store(CheatState::kNotNow);
    }
  }
  return g_state.load();
}

void ForgetCheats() {
  for (auto& on : g_on) {
    on.store(false);
  }
  g_free_specials = false;
  g_requests.store(0);
  g_state.store(CheatState::kIdle);
}

}  // namespace spidermaneot

// The game's XInputGetState wrapper; with kFrameMagic for a port number it is the module's frame,
// which has already put its caller's registers aside.
REX_EXTERN(__imp__sub_82247EF8);
REX_HOOK_RAW(sub_82247EF8) {
  if (ctx.r3.u32 != spidermaneot::kFrameMagic) {
    __imp__sub_82247EF8(ctx, base);
    return;
  }
#ifdef SPIDERMANEOT_TEST_COMMANDS
  RunTestCommands(ctx, base);
#endif
  spidermaneot::Frame(ctx, base);
  ctx.r3.u64 = reinterpret_cast<uint64_t>(&spidermaneot::g_switches);
}
