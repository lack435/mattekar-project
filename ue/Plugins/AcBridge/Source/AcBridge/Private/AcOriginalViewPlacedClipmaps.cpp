#include "AcOriginalViewPlacedClipmaps.h"

#include "AcRuntimeContentArchive.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeMaterialBinding.h"
#include "Engine/Texture2D.h"

UTexture2D* AcOriginalView::FindPlacedClipmapTexture(UAcRuntimeContentCacheDomain& Cache,
	FAcRuntimeMaterialBindingData& Binding, bool bPreferStandardDetail, uint32& OutPending)
{
	if (Binding.SurfaceType != ClipmapSurface)
	{
		return nullptr;
	}
	const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive = Cache.GetArchive();
	if (!Archive)
	{
		return nullptr;
	}
	const uint32 Source = Binding.TextureSourceId;
	const uint32 Variant = Binding.TextureVariant | PlacedClipmapTextureVariant;
	const uint32 StandardVariant = Variant | FAcRuntimeMaterialBinding::StandardObjectTextureVariant;
	const uint32 Selected = bPreferStandardDetail &&
		Archive->Contains(EAcRuntimeContentKind::Texture2D, Source, StandardVariant) ? StandardVariant : Variant;
	if (!Archive->Contains(EAcRuntimeContentKind::Texture2D, Source, Selected))
	{
		return nullptr;
	}
	if (UTexture2D* Texture = Cache.FindRuntimeTexture(Source, Selected); Texture && Texture->GetResource())
	{
		Binding.TextureVariant = Selected;
		return Texture;
	}
	if (Cache.RequestRuntimeTexture(Source, Selected, false) && Cache.IsRequestPending(Source, Selected))
	{
		++OutPending;
	}
	return nullptr;
}
