#pragma once

#include "Math/Color.h"
#include "Math/IntRect.h"

class FRDGBuilder;
class FRDGTexture;

namespace AcOriginalView
{
	/** Draws Held over Viewport of Output. Warp and Motion pull it in as the portal composite's do; 0 leaves it as it is. */
	ACORIGINALVIEWRENDER_API void AddHeldViewPass(FRDGBuilder& Graph, FRDGTexture& Output, const FIntRect& Viewport,
		FRDGTexture& Held, float Opacity, float Warp, const FLinearColor& Motion);
}
