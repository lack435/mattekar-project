#include "AcPreWorldNativeCreation.h"

#include "AcCore/AcCharacterCreationAppearance.h"

void FAcPreWorldNativeCreation::BuildPreview(FAcPreWorldCreationStateState& OutState) const
{
	AcCore::FBarberPreview Preview;
	AcCore::FDatSetup Setup;
	std::vector<uint8_t> Bytes;
	if (!AcCore::BuildCharacterCreationPreview(Portal, Tables, Choice, OutState.PreviewSetupId, Preview) ||
		!Portal.ReadBytes(OutState.PreviewSetupId, Bytes) ||
		!AcCore::DecodeDatSetup(Bytes.data(), Bytes.size(), Setup) || Preview.PaletteColors.empty() ||
		Preview.PaletteColors.size() > AC_PALETTE_MAX_COLORS)
	{
		return;
	}
	OutState.PreviewPartCount = static_cast<uint32>(Setup.Parts.size());
	for (const AcCore::FAnimationPartChange& Part : Preview.Parts.AnimationPartChanges)
	{
		OutState.PartSwaps.Add({0, Part.PartIndex, Part.PartId, 0, 0, 0});
	}
	TMap<uint32, uint32> Textures;
	for (const AcCore::FTextureMapChange& Change : Preview.Parts.TextureChanges)
	{
		uint32& Replacement = Textures.FindOrAdd(Change.OldTextureId, Change.NewTextureId);
		if (Replacement != Change.NewTextureId)
		{
			Replacement = 0;
		}
	}
	for (const TPair<uint32, uint32>& Texture : Textures)
	{
		if (Texture.Value)
		{
			OutState.TextureOverrides.Add({0, Texture.Key, Texture.Value});
		}
	}
	AcPalette& Palette = OutState.Palettes.AddDefaulted_GetRef();
	Palette = {};
	Palette.base_did = Preview.Parts.PaletteId;
	Palette.num_colors = static_cast<uint32>(Preview.PaletteColors.size());
	FMemory::Memcpy(Palette.colors, Preview.PaletteColors.data(), Preview.PaletteColors.size() * sizeof(uint32));
	for (uint32 Part = 0; Part < OutState.PreviewPartCount; ++Part)
	{
		OutState.PaletteShifts.Add({0, Part, 0});
	}
	OutState.bPreviewValid = true;
	OutState.Flags |= AC_PREWORLD_CREATION_STATE_PREVIEW_VALID;
}
