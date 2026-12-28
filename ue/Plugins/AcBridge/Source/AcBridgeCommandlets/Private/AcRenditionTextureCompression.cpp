#include "AcRenditionTextureCompression.h"

#include "Engine/Texture2D.h"
#include "PixelFormat.h"
#include "TextureResource.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

const FName AcRenditionTextureCompression::MetadataTag(TEXT("Mattekar.RawTexture"));

namespace
{
bool IsBlockCompressedSetting(TextureCompressionSettings Settings)
{
	switch (Settings)
	{
	case TC_Default:
	case TC_Normalmap:
	case TC_Masks:
	case TC_BC7:
	case TC_Alpha:
	case TC_DistanceFieldFont:
		return true;
	default:
		return false;
	}
}

bool IsExemptPath(const FString& PackageName)
{
	// 18 raw TC_VectorDisplacementmap Rendition textures audited and kept uncompressed in PR #9402 (#9322).
	static const TCHAR* const RawDisplacementExempt[] = {
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_Forge_clay_normal"),
		TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/T_Stone_normal"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/DesertCoast/Shared/T_DesertCoastBeds"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/DesertCoast/Shared/T_DesertCoastMinerals"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/DesertCoast/Shared/T_DesertCoastRipples"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/DesertCoast/Shared/T_DesertCoastStraw"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/CutEarth/T_clay_Surface"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/CutEarth/T_gravel_Surface"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/T_Bank"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/T_Cobbles"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/T_Tread"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiMembraneDoor/T_veins"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/Textures/T_floor_relief"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/TimberBridge/T_aged_treads_normal"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicVent/Textures/T_VentCrustSurface"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Wetland/Shared/T_bank_wrack_relief"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Wetland/Shared/T_creeping_woven_slopes"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Wetland/Shared/T_sawato_flood_slopes"),
	};
	for (const TCHAR* Exempt : RawDisplacementExempt)
	{
		if (PackageName.Equals(Exempt, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}
}

bool AcRenditionTextureCompression::IsExemptPackage(const FString& PackageName)
{
	return IsExemptPath(PackageName);
}

FString AcRenditionTextureCompression::Check(UTexture2D& Texture)
{
	if (Texture.LODGroup == TEXTUREGROUP_UI)
	{
		return FString();
	}
	if (UPackage* Package = Texture.GetPackage())
	{
		if (IsExemptPath(Package->GetName()))
		{
			return FString();
		}
		if (const FString* Reason = Package->GetMetaData().FindValue(&Texture, MetadataTag);
			Reason && !Reason->IsEmpty())
		{
			return FString();
		}
	}
	if (Texture.CompressionSettings == TC_EditorIcon)
	{
		return FString::Printf(
			TEXT("%s uses TC_EditorIcon (uncompressed B8G8R8A8, no mips), which UE sets by default on "
				"non-power-of-two imports. Set compression_settings (e.g. TC_BC7 or TC_DEFAULT) and "
				"power_of_two_mode, or tag the texture %s with the reason it must stay raw (#9946)."),
			*Texture.GetPathName(), *MetadataTag.ToString());
	}
	if (IsBlockCompressedSetting(Texture.CompressionSettings))
	{
		const FTexturePlatformData* PlatformData = Texture.GetPlatformData();
		if (PlatformData && PlatformData->PixelFormat == PF_B8G8R8A8)
		{
			return FString::Printf(
				TEXT("%s asked for a block-compressed format (%d) but built as uncompressed B8G8R8A8 "
					"(typically non-multiple-of-four dimensions with PowerOfTwoMode=None). Set "
					"power_of_two_mode (STRETCH_TO_POWER_OF_TWO or a multiple-of-four resize), or tag "
					"the texture %s with the reason it must stay raw (#9946)."),
				*Texture.GetPathName(), static_cast<int32>(Texture.CompressionSettings),
				*MetadataTag.ToString());
		}
	}
	return FString();
}
