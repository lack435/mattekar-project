#pragma once

#include "CoreTypes.h"

class UAcRuntimeContentCacheDomain;
class UTexture2D;
struct FAcRuntimeMaterialBindingData;

namespace AcOriginalView
{
	inline constexpr uint32 ClipmapSurface = 0x4u;
	// Mirrors the optional ACTX record in the bound Setup archive.
	inline constexpr uint32 PlacedClipmapTextureVariant = 1u << 27;

	UTexture2D* FindPlacedClipmapTexture(UAcRuntimeContentCacheDomain& Cache,
		FAcRuntimeMaterialBindingData& Binding, bool bPreferStandardDetail, uint32& OutPending);
}
