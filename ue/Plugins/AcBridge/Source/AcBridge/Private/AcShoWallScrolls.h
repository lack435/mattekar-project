#pragma once

#include "HAL/Platform.h"

class UAcRuntimeContentCacheDomain;
class UMeshComponent;
class UTexture;

namespace AcShoWallScrolls
{
	uint32 PaintingSurface(uint32 ModelId);
	UTexture* FindPainting(uint32 ModelId, UAcRuntimeContentCacheDomain& Cache);
	bool Bind(UMeshComponent& Source, uint32 ModelId, UTexture& Painting);
	void Attach(UMeshComponent& Source, uint32 ModelId);
}
