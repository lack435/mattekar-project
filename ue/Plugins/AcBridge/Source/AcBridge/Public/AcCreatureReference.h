#pragma once

#include "Containers/UnrealString.h"

class UWorld;

/**
 * Reference views and measurements of any live mirrored creature, with or without an
 * authored replacement: five orthographic views (front, back, left, right, above) at one
 * shared scale, all rendered in one call so they hold one pose, plus visual extents from
 * the posed and rest meshes. Mode is "neutral" (flat unlit, the default) or "world"
 * (scene lighting). An empty ObjectId uses the current selection. Returns JSON and writes
 * the same JSON beside the PNGs as reference.json. Physics height and radius are Setup
 * data the bridge does not publish; `datpipe inspect <setup>` prints them.
 */
ACBRIDGE_API FString AcCaptureCreatureReference(UWorld& World, const FString& ObjectId, const FString& Mode);
