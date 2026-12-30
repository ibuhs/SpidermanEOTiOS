// What the main program (cheats.cpp) and the game's own module (data/gamelogic.dll, a library of
// its own here) share. Once per frame the module calls kFrameCall, a function of default.xex that
// cheats.cpp replaces, with kFrameMagic in r3 and gets the switches back in r3.
#pragma once

#include <atomic>
#include <cstdint>

namespace spidermaneot {

constexpr uint32_t kFrameCall = 0x82247EF8;   // the game's XInputGetState wrapper; r3 is 0 to 3
constexpr uint32_t kFrameMagic = 0x45D9E07F;

struct ModuleSwitches {
  std::atomic<bool> invincible{false};
  std::atomic<bool> one_hit_kills{false};
};

}  // namespace spidermaneot
