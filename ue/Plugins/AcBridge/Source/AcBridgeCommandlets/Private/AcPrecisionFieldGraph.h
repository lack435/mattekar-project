#pragma once

#include "HAL/Platform.h"

class UMaterial;
class UMaterialExpression;

// The sanctioned ways for generated material graphs to place world-anchored detail (#3975).
//
// The UE origin is rebased near the player, so WorldPosition is small, but a pattern built on it
// would jump at every rebase. Adding MPC_AcWorld.WorldOriginCm back recovers AC's absolute
// coordinates, which reach ~49 km: inside a custom node that sum is a float good only to about
// half a centimetre, and centimetre-scale noise or a sin hash on it degrades into blocks (#3953).
// So generators never hand absolute position to a custom node. They use these instead, which do
// the large-world arithmetic before anything is converted to float. The source-hygiene guard
// keeps raw WorldOriginCm reconstruction out of generator code.
namespace AcPrecisionField
{
	// AcHash13 / AcHash33 for procedural detail; add it to a custom node's IncludeFilePaths.
	inline constexpr const TCHAR* IncludePath = TEXT("/Plugin/AcBridge/Private/AcPrecisionField.ush");

	// WorldPosition - ObjectPositionWS in cm: a bounded frame for centimetre detail, stable across
	// rebases. In a pixel shader ObjectPositionWS is the primitive's bounds, not the instance, so an
	// instanced component's pieces share one continuous field; separate primitives do not, so it
	// suits detail that belongs to an object (stone, bark, leaves), not a surface spanning many
	// components. Returns the subtraction, or nullptr.
	UMaterialExpression* AddObjectFrameCm(UMaterial& Material, int32 X, int32 Y);

	// A world-anchored float2 for data maps and metre-scale texture UVs:
	// (WorldPosition + WorldOriginCm).xy * Scale + Offset, evaluated at large-world precision and
	// converted to float only at the end. Scale is a scalar or float2 expression; Offset, a float2,
	// may be null. Returns a float2 expression, or nullptr.
	UMaterialExpression* AddWorldAnchoredUv(UMaterial& Material, UMaterialExpression& Scale,
		UMaterialExpression* Offset, int32 X, int32 Y);
}
