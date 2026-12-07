#pragma once

#include "RHIResources.h"

namespace MattekarViewportRenderTarget
{
	// Only call for the game viewport's own target, on the render thread.
	inline void EnsureName(FRHITexture* Texture)
	{
		if (!Texture || !Texture->GetName().IsNone())
		{
			return;
		}
		// UE disables RHI resource-name initialization in Shipping, but Streamline
		// still uses the engine's viewport names to validate tracked game views.
		// SetName remains available in Shipping and does not rename the native resource.
		const bool bPresentable = EnumHasAnyFlags(
			Texture->GetDesc().Flags, ETextureCreateFlags::Presentable);
		Texture->SetName(bPresentable ? FName(TEXT("BackbufferReference")) : FName(TEXT("BufferedRT")));
	}
}
