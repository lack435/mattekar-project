#include "AcParticleMaterials.h"

#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

static const TCHAR* ParticleMasterPath(const FAcRuntimeMaterialBindingData& Binding, float Opacity)
{
	// Classification keeps clipped subsets in the first alpha bucket even when
	// SetSurface replaces alpha test/depth writes with a fading alpha-over blend.
	if (Binding.SurfaceType & 0x4)
	{
		if (!AcParticleMaterials::UsesClipTest(Binding, Opacity))
		{
			return TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleClipFading.M_RuntimeParticleClipFading");
		}
		if (Binding.SurfaceType & 0x10000)
		{
			return TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleClipAdditive.M_RuntimeParticleClipAdditive");
		}
		if (Binding.SurfaceType & 0x300)
		{
			return TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleClipAlpha.M_RuntimeParticleClipAlpha");
		}
		return TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleClip.M_RuntimeParticleClip");
	}
	switch (AcParticleMaterials::BlendForOpacity(Binding, Opacity))
	{
	case EAcRuntimeMaterialBlendMode::Opaque:
		return TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleOpaque.M_RuntimeParticleOpaque");
	case EAcRuntimeMaterialBlendMode::Masked:
		return TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleMasked.M_RuntimeParticleMasked");
	case EAcRuntimeMaterialBlendMode::Translucent:
		return TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleTranslucent.M_RuntimeParticleTranslucent");
	case EAcRuntimeMaterialBlendMode::Additive:
		// Retail draws texel * min(1, light + luminosity). At full luminosity no light shows, and the
		// add is composed after the tone curve as retail's display-space add (#8349). Below it (the
		// blue portal swirl is luminosity 0) the light share needs the scene's exposure and tone
		// curve, so the Lit twin draws in the pre-tonemap pass.
		return Binding.Luminosity >= 1.0f
			? TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleAdditive.M_RuntimeParticleAdditive")
			: TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleAdditiveLit.M_RuntimeParticleAdditiveLit");
	default:
		return nullptr;
	}
}

static UMaterialInstanceDynamic* CreateParticleSurface(const FAcRuntimeMaterialBindingData& Binding,
	UTexture2D* Texture, float Opacity)
{
	const TCHAR* Path = ParticleMasterPath(Binding, Opacity);
	UMaterialInterface* Master = Path ? LoadObject<UMaterialInterface>(nullptr, Path) : nullptr;
	if (!Master)
	{
		return nullptr;
	}
	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Master, GetTransientPackage());
	const FColor Color(static_cast<uint8>(Binding.ColorArgb >> 16),
		static_cast<uint8>(Binding.ColorArgb >> 8), static_cast<uint8>(Binding.ColorArgb),
		static_cast<uint8>(Binding.ColorArgb >> 24));
	const FLinearColor Factor = Texture ? FLinearColor::White : FLinearColor::FromSRGBColor(Color);
	Material->SetVectorParameterValue(TEXT("BaseColorFactor"), Factor);
	// SetSurface builds solid-color alpha from translucency, not the packed color's A.
	Material->SetScalarParameterValue(TEXT("BaseAlphaFactor"), 1.0f);
	Material->SetScalarParameterValue(TEXT("HasTexture"), Texture ? 1.0f : 0.0f);
	// ACTX variants invert texture alpha for generic materials. Recover the source
	// here, then apply retail's inverse blend after the per-particle alpha multiply.
	Material->SetScalarParameterValue(TEXT("DecodeInvertedAlpha"), (Binding.TextureFlags & 1) ? 1.0f : 0.0f);
	Material->SetScalarParameterValue(TEXT("InverseAlphaBlend"), AcParticleMaterials::UsesInverseAlpha(Binding, Opacity) ? 1.0f : 0.0f);
	Material->SetScalarParameterValue(TEXT("SourceAlphaBlend"), (Binding.SurfaceType & 0x300) ? 1.0f : 0.0f);
	Material->SetScalarParameterValue(TEXT("DiffuseScale"), FMath::Clamp(Binding.Diffuse, 0.0f, 1.0f));
	Material->SetScalarParameterValue(TEXT("EmissiveScale"), FMath::Max(Binding.Luminosity, 0.0f));
	Material->SetScalarParameterValue(TEXT("OpacityScale"), 1.0f - FMath::Clamp(Binding.Translucency, 0.0f, 1.0f));
	// Retail's GEQUAL alpha-test defaults: 100 for paletted textures and 200 otherwise.
	Material->SetScalarParameterValue(TEXT("MaskThreshold"), (Binding.PaletteId ? 100.0f : 200.0f) / 255.0f);
	Material->SetScalarParameterValue(TEXT("VFlip"), 1.0f);
	if (Texture)
	{
		Material->SetTextureParameterValue(TEXT("BaseColor"), Texture);
	}
	return Material;
}

void AcParticleMaterials::ApplyAdditiveBoost(UMaterialInterface* Material, float Boost)
{
	UMaterialInstanceDynamic* Dynamic = Cast<UMaterialInstanceDynamic>(Material);
	if (!Dynamic || Dynamic->GetBlendMode() != BLEND_Additive)
	{
		return;
	}
	Dynamic->SetScalarParameterValue(TEXT("Boost"), Boost);
}

bool AcParticleMaterials::Create(const FAcRuntimeMaterialBindingData& Binding, UTexture2D* Texture,
	FAcParticleSurfaceMaterials& OutMaterials, FString& OutError)
{
	OutMaterials = {};
	OutError.Reset();
	if ((Binding.TextureSourceId != 0) != (Texture != nullptr))
	{
		OutError = TEXT("particle surface texture disagrees with its binding");
		return false;
	}
	OutMaterials.FullOpacity = CreateParticleSurface(Binding, Texture, 1.0f);
	const bool bSameAlphaPolicy = UsesInverseAlpha(Binding, 1.0f) == UsesInverseAlpha(Binding, 0.5f);
	const TCHAR* FullPath = ParticleMasterPath(Binding, 1.0f);
	const TCHAR* FadedPath = ParticleMasterPath(Binding, 0.5f);
	const bool bSameMaster = FullPath && FadedPath && FCString::Strcmp(FullPath, FadedPath) == 0;
	OutMaterials.Fading = bSameMaster && bSameAlphaPolicy ? OutMaterials.FullOpacity.Get()
		: CreateParticleSurface(Binding, Texture, 0.5f);
	if (!OutMaterials.FullOpacity || !OutMaterials.Fading)
	{
		OutMaterials = {};
		OutError = TEXT("particle surface masters are missing; regenerate RuntimeContent base materials");
		return false;
	}
	return true;
}
