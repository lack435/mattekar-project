#pragma once

#include "Math/IntRect.h"

class FRDGBuilder;
class FRDGTexture;

namespace AcOriginalView
{
	ACORIGINALVIEWRENDER_API void AddBrightnessPass(FRDGBuilder& Graph, FRDGTexture& Output,
		const FIntRect& Viewport, float Brightness);
}
