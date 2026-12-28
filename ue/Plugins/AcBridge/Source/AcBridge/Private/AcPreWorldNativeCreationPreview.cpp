#include "AcPreWorldNativeCreation.h"

#include "AcCore/AcCharacterCreationAppearance.h"
#include "AcNativeCharacterLook.h"

void FAcPreWorldNativeCreation::BuildPreview(const AcCore::FCharacterCreation& Of, FAcPreWorldCreationStateState& OutState) const
{
	AcCore::FBarberPreview Preview;
	AcCore::FDatSetup Setup;
	std::vector<uint8_t> Bytes;
	if (!AcCore::BuildCharacterCreationPreview(Portal, Tables, Of, OutState.PreviewSetupId, Preview) ||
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

void FAcPreWorldNativeCreation::CopyBareHeaded(FAcPreWorldCreationStateState& OutState) const
{
	AcCore::FCharacterCreation Bare = Choice;
	Bare.Headgear.Style = -1;
	OutState = {};
	OutState.CatalogGeneration = Generation;
	OutState.StateGeneration = StateGeneration;
	BuildPreview(Bare, OutState);
}

bool FAcPreWorldNativeCreation::CopyLook(FAcNativeCharacterLook& OutLook) const
{
	OutLook = FAcNativeCharacterLook();
	AcCore::FBarberPreview Preview;
	if (!AcCore::BuildCharacterCreationPreview(Portal, Tables, Choice, OutLook.Body.SetupId, Preview))
	{
		return false;
	}
	OutLook.Level = 1;
	OutLook.Heritage = static_cast<int32>(Choice.Heritage);
	OutLook.Gender = static_cast<int32>(Choice.Gender);
	OutLook.Body.Scale = GetBodyScale();
	const AcCore::FObjDesc& Dress = Preview.Parts;
	OutLook.Body.PaletteId = Dress.PaletteId;
	OutLook.Body.Subpalettes.Append(Dress.Subpalettes.data(), static_cast<int32>(Dress.Subpalettes.size()));
	for (const AcCore::FTextureMapChange& Change : Dress.TextureChanges)
	{
		// Where two garments dress one part (the hips), the one put on last shows, as in the world.
		AcCore::FTextureMapChange* const Under = OutLook.Body.TextureChanges.FindByPredicate(
			[&Change](const AcCore::FTextureMapChange& Each)
			{
				return Each.PartIndex == Change.PartIndex && Each.OldTextureId == Change.OldTextureId;
			});
		if (Under)
		{
			*Under = Change;
		}
		else
		{
			OutLook.Body.TextureChanges.Add(Change);
		}
	}
	OutLook.Body.PartChanges.Append(
		Dress.AnimationPartChanges.data(), static_cast<int32>(Dress.AnimationPartChanges.size()));
	return true;
}

float FAcPreWorldNativeCreation::GetBodyScale() const
{
	const AcCore::FCreationGender* Gender = Tables.FindGender(Choice.Heritage, Choice.Gender);
	return Gender && Gender->Scale > 0u ? static_cast<float>(Gender->Scale) / 100.0f : 1.0f;
}
