// Commands for testing on the Mac ("cmd <text>" in the scripted gamepad's file). Not in the iOS app.
//
//   place <n>                      start at entry n (0 to 157) of the developers' list of start points
//   start <act> <zone> <checkpoint>   the same with any of them
//   cheat <n>                      switch cheat n of cheats.cpp, or ask for it
//   peek/poke <address> [value]    one word
//   dump <address> [words]
//   find <word>                    where a word is in the game's memory
//   snap, keep down|up|same|moved [most]   a memory search: remember everything, then narrow it down
//   call <function> [r3 r4 ...]    call a function of the game on its main thread
//   send <object> <message> [words...]     send a message to an object of the game
#include "spidermaneot_pch.h"

#include <mach/mach.h>
#include <mach/mach_vm.h>

#include <cstdint>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "cheats.h"


namespace {

constexpr uintptr_t kGuestBase = 0x7000000000;  // where the runtime maps guest memory on the Mac
constexpr uint32_t kHeap = 0xE0000000, kHeapEnd = 0xFFF00000;

std::mutex g_mutex;
std::vector<std::string> g_queue;  // for the game's main thread

uint32_t Load(uint32_t address) {
  uint32_t value = 0;
  mach_vm_size_t size = 0;
  if (mach_vm_read_overwrite(mach_task_self(), kGuestBase + address, 4,
                             reinterpret_cast<mach_vm_address_t>(&value), &size) != KERN_SUCCESS) {
    return 0xBAD0BAD0;
  }
  return __builtin_bswap32(value);
}

void Store(uint32_t address, uint32_t value) {
  *reinterpret_cast<volatile uint32_t*>(kGuestBase + address) = __builtin_bswap32(value);
}

struct Snapshot {
  std::vector<uint32_t> words;
  void Take() {
    words.assign((kHeapEnd - kHeap) / 4, 0);
    constexpr uint32_t kStep = 0x10000;
    for (uint32_t at = 0; at < kHeapEnd - kHeap; at += kStep) {
      mach_vm_size_t size = 0;
      mach_vm_read_overwrite(mach_task_self(), kGuestBase + kHeap + at, kStep,
                             reinterpret_cast<mach_vm_address_t>(words.data() + at / 4), &size);
    }
  }
};
Snapshot g_before;
std::vector<uint32_t> g_kept;  // word indices
bool g_all = true;

void Keep(const std::string& how, uint32_t most) {
  Snapshot now;
  now.Take();
  std::vector<uint32_t> kept;
  const auto test = [&](uint32_t i) {
    const uint32_t a = __builtin_bswap32(g_before.words[i]), b = __builtin_bswap32(now.words[i]);
    float fa, fb;
    memcpy(&fa, &a, 4);
    memcpy(&fb, &b, 4);
    const bool small = a < 100000 && b < 100000;
    const bool real = fa > 1e-3f && fa < 1e6f && fb >= 0 && fb < 1e6f;
    if (how == "same") return a == b;
    if (how == "moved") return a != b;
    if (how == "down") return a != b && ((small && b < a && a - b <= most) || (real && fb < fa));
    return a != b && ((small && b > a && b - a <= most) || (real && fb > fa));
  };
  if (g_all) {
    for (uint32_t i = 0; i < now.words.size(); ++i) {
      if (test(i)) kept.push_back(i);
    }
  } else {
    for (const uint32_t i : g_kept) {
      if (test(i)) kept.push_back(i);
    }
  }
  std::fprintf(stderr, "test command: %zu left\n", kept.size());
  for (size_t i = 0; i < kept.size() && i < 60; ++i) {
    std::fprintf(stderr, "test command: %08X %08X -> %08X\n", kHeap + 4 * kept[i],
                 __builtin_bswap32(g_before.words[kept[i]]), __builtin_bswap32(now.words[kept[i]]));
  }
  g_kept = std::move(kept);
  g_all = false;
  g_before = std::move(now);
}

void Start(PPCContext& ctx, uint8_t* base, uint32_t act, uint32_t zone,
           uint32_t checkpoint) {
  // As the developers' page of start points does it (sub_88246DA8).
  Store(0x883C2154, act);
  Store(0x883C9960, act);
  ctx.r3.u64 = zone;
  ctx.r4.u64 = checkpoint;
  REX_CALL_INDIRECT_FUNC(0x88217E30);  // makes them the ones to start from
  Store(0x883C9864, 0);
  *reinterpret_cast<volatile uint8_t*>(kGuestBase + 0x883CA101) = 0;
  Store(0x883C21A0, 0);
  REX_CALL_INDIRECT_FUNC(0x88282738);
  ctx.r3.u64 = 89 + act;  // the act's level
  ctx.r4.u64 = 0;
  REX_CALL_INDIRECT_FUNC(0x881F0240);  // starts them
}

}  // namespace

// On the game's main thread, once per frame (cheats.cpp).
void RunTestCommands(PPCContext& ctx, uint8_t* base) {
  std::vector<std::string> queue;
  {
    std::lock_guard lock(g_mutex);
    queue.swap(g_queue);
  }
  // In play: the game state is 2 and the player has a health manager. A start asked for while a
  // level still loads never finishes, so it waits.
  const uint32_t which = Load(0x883C2268);  // of the two Spider-Men; 2 for neither
  const uint32_t level = Load(0x883C2214);  // 90 to 92; -1 in the title's own scenes
  const bool in_play =
      Load(0x883CA0FC) == 2 && level - 90 < 3 && which < 2 && Load(0x883EBDE0 + which * 204) != 0xFFFFFFFF;
  static bool was_in_play = false;
  static auto since = std::chrono::steady_clock::now();
  if (!in_play) since = std::chrono::steady_clock::now();
  const bool settled = std::chrono::steady_clock::now() - since > std::chrono::seconds(5);
  if (in_play != was_in_play) {
    was_in_play = in_play;
    std::fprintf(stderr, "test command: %s\n", in_play ? "in play" : "not in play");
  }
  for (const std::string& text : queue) {
    std::istringstream words(text);
    std::string name;
    words >> name;
    if (name == "place" || name == "start") {
      if (!settled) {
        std::lock_guard lock(g_mutex);
        g_queue.push_back(text);
        continue;
      }
      uint32_t act = 1, zone = 0, checkpoint = 0;
      if (name == "place") {
        words >> zone;
        act = Load(0x883C1750 + 16 * zone);
        checkpoint = Load(0x883C1750 + 16 * zone + 12);
        zone = Load(0x883C1750 + 16 * zone + 8);
      } else {
        words >> act >> zone >> checkpoint;
      }
      std::fprintf(stderr, "test command: start act %u zone %u checkpoint %u\n", act, zone, checkpoint);
      Start(ctx, base, act, zone, checkpoint);
    } else {
      words >> std::hex;
      uint32_t function = 0, value = 0;
      words >> function;
      if (name == "send") {
        const uint32_t object = function;
        uint32_t message = 0;
        words >> message;
        const uint32_t payload = ctx.r1.u32 + 128;
        for (uint32_t i = 0; i < 8; ++i) Store(payload + 4 * i, words >> value ? value : 0);
        ctx.r3.u64 = object;
        ctx.r4.u64 = 0;
        ctx.r5.u64 = message;
        ctx.r6.u64 = payload;
        function = Load(Load(0x883CA22C));
        REX_CALL_INDIRECT_FUNC(function);
        std::fprintf(stderr, "test command: r3 %08X, answer %08X %08X\n", ctx.r3.u32, Load(payload), Load(payload + 4));
      } else {
        PPCRegister* registers[] = {&ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7, &ctx.r8};
        for (PPCRegister* r : registers) r->u64 = words >> value ? value : 0;
        REX_CALL_INDIRECT_FUNC(function);
        std::fprintf(stderr, "test command: r3 %08X\n", ctx.r3.u32);
      }
    }
  }
}

void RunTestCommand(const std::string& text) {
  std::istringstream words(text);
  std::string name;
  words >> name;
  if (name == "peek" || name == "poke") {
    uint32_t address = 0, value = 0;
    words >> std::hex >> address;
    if (words >> value && name == "poke") {
      Store(address, value);
    }
    std::fprintf(stderr, "test command: [%08X] = %08X\n", address, Load(address));
  } else if (name == "dump") {
    uint32_t address = 0, count = 32;
    words >> std::hex >> address >> std::dec >> count;
    for (uint32_t i = 0; i < count; i += 8) {
      std::fprintf(stderr, "test command: %08X +%4u:", address + 4 * i, 4 * i);
      for (uint32_t j = i; j < i + 8; ++j) std::fprintf(stderr, " %08X", Load(address + 4 * j));
      std::fprintf(stderr, "\n");
    }
  } else if (name == "find") {
    uint32_t value = 0;
    words >> std::hex >> value;
    Snapshot now;
    now.Take();
    int found = 0;
    for (uint32_t i = 0; i < now.words.size(); ++i) {
      if (__builtin_bswap32(now.words[i]) == value && found++ < 40) {
        std::fprintf(stderr, "test command: %08X at %08X\n", value, kHeap + 4 * i);
      }
    }
    std::fprintf(stderr, "test command: %d found\n", found);
  } else if (name == "snap") {
    g_before.Take();
    g_all = true;
    std::fprintf(stderr, "test command: snapshot taken\n");
  } else if (name == "keep") {
    std::string how;
    uint32_t most = 100000;
    words >> how >> most;
    Keep(how, most);
  } else if (name == "cheat") {
    size_t index = 0;
    words >> index;
    if (index < spidermaneot::Cheats().size()) {
      if (spidermaneot::Cheats()[index].is_switch) {
        spidermaneot::SetCheat(index, !spidermaneot::CheatIsOn(index));
      } else {
        spidermaneot::RunCheat(index);
      }
      std::fprintf(stderr, "test command: cheat %zu, %s\n", index, spidermaneot::Cheats()[index].name);
    }
  } else if (name == "place" || name == "start" || name == "call" || name == "send") {
    std::lock_guard lock(g_mutex);
    g_queue.push_back(text);
  } else {
    std::fprintf(stderr, "test command: unknown '%s'\n", text.c_str());
  }
}
