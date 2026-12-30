// Metal renderer options Spider-Man: Edge of Time uses on every host.
#pragma once

#include <cstdlib>
#include <string>

namespace spidermaneot {

// Prebuild recorded pipelines in both modes. For unseen effects the default
// waits for an accurate draw. Background compilation may use a stand-in.
// Explicit developer options follow the saved preference.
inline constexpr bool kBackgroundByDefault = false;

inline void ConfigureShaders(bool background = kBackgroundByDefault) {
  std::string options = "--async_shader_compilation=";
  options += background ? "true" : "false";
  options += " --metal_prebuild_stored_pipelines=true";
  // Some cutscenes draw to over a hundred differently shaped targets within seconds. Kept until the
  // title ends, as the renderer does, they took 2.5 GB more after the first fight.
  options += " --free_unused_render_targets=true";
  if (const char* given = std::getenv("REX_METAL_OPTIONS"); given && *given) {
    options += std::string(" ") + given;
  }
  setenv("REX_METAL_OPTIONS", options.c_str(), 1);
}

// game_fixes.cpp: forgets the state of an earlier start in the same process.
void ResetGameFixes();

}  // namespace spidermaneot
