#pragma once

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"

// AcBridge-module log categories, split by ADR 0010 domain so each domain's
// verbosity can be tuned independently (e.g. `Log LogAcRuntimeContent Verbose`)
// instead of drowning the editor log under one catch-all. Every category is
// declared here and DEFINE_LOG_CATEGORY'd once in AcBridgeModule.cpp -- module
// scope (not DEFINE_LOG_CATEGORY_STATIC per .cpp) because the unity build folds
// the module's .cpps into one TU, where duplicate static defines collide.
//
// LogAcBridge stays the core/subsystem category (frame pump, MCP server,
// settings, environment interaction). Everything else routes to its domain:
//   LogAcWorldStream    world streamer, terrain, envcells, placements, biome
//                       dressing, Holtburg town art
//   LogAcAssets         asset library + manifest loaders + mesh/portal/particle/
//                       palette/icon resolvers
//   LogAcRuntimeContent runtime content + skeletal caches, meshrep precompute,
//                       anim codec, package/stress proofs
//   LogAcAudio          audio domain + weather audio renderer
//   LogAcInventory      inventory domain + widgets + item shortcuts
//   LogAcWeather        weather domain + surface response (snow/water routes)
//   LogAcCharacter      character presentation + creature pilots + pre-world art
//   LogAcObjectMirror   object mirror, markers, native/environmental particles
//   LogAcLighting       lighting controller + moons + setup lights
//   LogAcCursor         cursor domain, cert journal, Mattekar cursor catalog
//   LogAcTeleport       teleport gate + portal visuals
//   LogAcCamera         camera domain, original-view probe, upscaler policy
//   LogAcUi             action bar, chat, map, settings widgets, UI model
DECLARE_LOG_CATEGORY_EXTERN(LogAcBridge, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogAcWorldStream, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogAcAssets, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogAcRuntimeContent, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogAcAudio, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogAcInventory, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogAcWeather, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogAcCharacter, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogAcObjectMirror, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogAcLighting, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogAcCursor, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogAcTeleport, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogAcCamera, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogAcUi, Log, All);
