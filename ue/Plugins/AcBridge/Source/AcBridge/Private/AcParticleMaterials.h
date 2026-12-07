#pragma once

#include "AcRuntimeMaterialBinding.h"
#include "AcParticlePresentation.h"

namespace AcParticleMaterials
{
	inline bool UsesClipTest(const FAcRuntimeMaterialBindingData& Binding, float Opacity)
	{
		return (Binding.SurfaceType & 0x4) != 0 && (Binding.SurfaceType & 0x10) == 0 && Opacity >= 1.0f;
	}

	/** Retail 0x59D807: material alpha overrides every clip blend, including additive. */
	inline EAcRuntimeMaterialBlendMode BlendForOpacity(const FAcRuntimeMaterialBindingData& Binding, float Opacity)
	{
		// Raw retail/ACMB bit, also decoded as AcmbBaseClipMap in AcRuntimeMaterialBinding.cpp.
		constexpr uint32 ClipMapFlag = 0x4;
		const bool bClipAlphaOverride = (Binding.SurfaceType & ClipMapFlag) != 0 &&
			(Opacity < 1.0f || (Binding.SurfaceType & 0x10) != 0);
		return bClipAlphaOverride || (Opacity < 1.0f && (
			Binding.BlendMode == EAcRuntimeMaterialBlendMode::Opaque ||
			Binding.BlendMode == EAcRuntimeMaterialBlendMode::Masked))
			? EAcRuntimeMaterialBlendMode::Translucent : Binding.BlendMode;
	}

	/** Inverse source alpha is a blend operation, after texture/material modulation. */
	inline bool UsesInverseAlpha(const FAcRuntimeMaterialBindingData& Binding, float Opacity)
	{
		const bool bClip = (Binding.SurfaceType & 0x4) != 0;
		// Alpha wins over InvAlpha. Surface translucency and material alpha both
		// replace an alpha-tested inverse blend with ordinary alpha-over.
		return (Binding.SurfaceType & 0x300) == 0x200 &&
			!(bClip && (Opacity < 1.0f || (Binding.SurfaceType & 0x10) != 0));
	}

	bool Create(const FAcRuntimeMaterialBindingData& Binding, UTexture2D* Texture,
		FAcParticleSurfaceMaterials& OutMaterials, FString& OutError);

	/** Scale one particle MID's additive contribution (retail's gamma-space add against the scene
	 * behind the quad) by Boost; a no-op unless the MID is additive. Shared by the initial resolve
	 * and the per-frame boost refresh. */
	void ApplyAdditiveBoost(class UMaterialInterface* Material, float Boost);
}
