#include "AcCore/AcBarberAppearance.h"
#include "AcCore/AcByteReader.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcObjectPalette.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace AcCore
{
	static constexpr uint32_t Umbraen = 5u;
	static constexpr uint32_t Empyrean = 9u;
	static constexpr uint32_t Penumbraen = 10u;
	static constexpr uint32_t Undead = 11u;
	static constexpr uint32_t BaldHairTexture = 0x050010B7u;

	static constexpr std::pair<uint32_t, uint32_t> UndeadSetups[] = {
		{0x02001A9Cu, 0x02001A9Eu}, {0x02001A9Du, 0x02001A96u},
		{0x02001AA0u, 0x02001A9Fu}, {0x02001AA1u, 0x02001AA2u},
	};

	bool FBarberCatalog::Load(const FDatContainer& Portal, uint32_t Heritage, uint32_t Gender)
	{
		*this = {};
		std::vector<uint8_t> Bytes;
		FCharacterGenerationDat Record;
		if (!Portal.ReadBytes(CharacterGenerationDatId, Bytes) ||
			!DecodeCharacterGenerationDat(Bytes.data(), Bytes.size(), Record))
		{
			return false;
		}
		const auto HeritageRow = Record.Heritages.find(Heritage);
		if (HeritageRow == Record.Heritages.end())
		{
			return false;
		}
		const auto GenderRow = HeritageRow->second.Genders.find(Gender);
		if (GenderRow == HeritageRow->second.Genders.end())
		{
			return false;
		}
		FBarberCatalog Loaded;
		Loaded.Body = std::move(GenderRow->second);
		Loaded.HeritageKey = Heritage;
		Loaded.GenderKey = Gender;
		Loaded.EnvironmentSetupId = HeritageRow->second.EnvironmentSetupId;
		if (!ReadDatPaletteWords(Portal, Loaded.Body.SkinPaletteSetId, Loaded.SkinPalettes))
		{
			return false;
		}
		for (const uint32_t SetId : Loaded.Body.HairPaletteSetIds)
		{
			std::vector<uint32_t> Palettes;
			if (!ReadDatPaletteWords(Portal, SetId, Palettes))
			{
				return false;
			}
			Loaded.HairPalettes.push_back(std::move(Palettes));
		}
		*this = std::move(Loaded);
		return true;
	}

	FBarberChoiceCounts FBarberCatalog::GetCounts() const
	{
		return {static_cast<uint32_t>(Body.HairStyles.size()), static_cast<uint32_t>(Body.Eyes.size()),
			static_cast<uint32_t>(Body.Noses.size()), static_cast<uint32_t>(Body.Mouths.size()),
			static_cast<uint32_t>(HairPalettes.size()), static_cast<uint32_t>(Body.EyePaletteIds.size())};
	}

	// Retail expands a 256-entry palette by repeating each entry eight times.
	static uint32_t ReadSwatch(const FDatContainer& Portal, uint32_t PaletteId, size_t ExpandedIndex)
	{
		std::vector<uint32_t> Palette;
		if (!ReadDatPaletteWords(Portal, PaletteId, Palette))
		{
			return 0u;
		}
		const size_t Index = Palette.size() == 256 ? ExpandedIndex / 8 : ExpandedIndex;
		return Index < Palette.size() ? Palette[Index] : 0u;
	}

	static uint32_t AverageSwatch(const FDatContainer& Portal, const std::vector<uint32_t>& Palettes, size_t ExpandedIndex)
	{
		if (Palettes.empty())
		{
			return 0u;
		}
		uint32_t Red = 0;
		uint32_t Green = 0;
		uint32_t Blue = 0;
		for (const uint32_t Id : Palettes)
		{
			const uint32_t Color = ReadSwatch(Portal, Id, ExpandedIndex);
			Red += (Color >> 16) & 0xFFu;
			Green += (Color >> 8) & 0xFFu;
			Blue += Color & 0xFFu;
		}
		const uint32_t Count = static_cast<uint32_t>(Palettes.size());
		return 0xFF000000u | ((Red / Count) << 16) | ((Green / Count) << 8) | (Blue / Count);
	}

	FBarberSwatches FBarberCatalog::ReadSwatches(const FDatContainer& Portal) const
	{
		FBarberSwatches Colors;
		for (const std::vector<uint32_t>& Palettes : HairPalettes)
		{
			Colors.Hair.push_back(AverageSwatch(Portal, Palettes, 0xD0u));
		}
		for (const uint32_t Id : Body.EyePaletteIds)
		{
			Colors.Eyes.push_back(0xFF000000u | ReadSwatch(Portal, Id, 0x103u));
		}
		Colors.Skin = AverageSwatch(Portal, SkinPalettes, 0xB0u);
		Colors.EnvironmentSetupId = EnvironmentSetupId;
		return Colors;
	}

	bool FBarberCatalog::HasBodyOption() const
	{
		return HeritageKey == Umbraen || HeritageKey == Penumbraen || HeritageKey == Undead || HeritageKey == Empyrean;
	}

	static bool UsesAlternateFaceTextures(uint32_t SetupId)
	{
		return SetupId == 0x02001A9Cu || SetupId == 0x02001A9Eu ||
			SetupId == 0x02001AA0u || SetupId == 0x02001A9Fu;
	}

	static FBarberTexturePair ReadFacePair(const FObjDesc& Layer, bool bAlternate = false)
	{
		if (Layer.TextureChanges.empty())
		{
			return {};
		}
		const FTextureMapChange& Change = Layer.TextureChanges[bAlternate && Layer.TextureChanges.size() > 1 ? 1 : 0];
		return {Change.NewTextureId, Change.OldTextureId};
	}

	static const FObjDesc& BarberEyes(const FCreationEyeStrip& Eyes, const FCreationHairStyle& Hair)
	{
		return Hair.bIsBald ? Eyes.BaldAppearance : Eyes.Appearance;
	}

	static uint32_t HairHead(const FCreationHairStyle& Hair)
	{
		return Hair.Appearance.AnimationPartChanges.empty() ? 0u : Hair.Appearance.AnimationPartChanges.front().PartId;
	}

	static uint32_t NoCrownSetup(uint32_t Heritage, uint32_t Gender)
	{
		return Heritage == Umbraen ? (Gender == 2u ? 0x02001A5Eu : 0x02001A5Fu)
			: (Gender == 2u ? 0x02001A5Cu : 0x02001A5Du);
	}

	template <typename ValueType, typename PredicateType>
	static uint32_t FindChoice(const std::vector<ValueType>& Values, PredicateType Predicate)
	{
		const auto Found = std::find_if(Values.begin(), Values.end(), Predicate);
		return Found == Values.end() ? 0u : static_cast<uint32_t>(Found - Values.begin());
	}

	static bool FindShade(const std::vector<uint32_t>& Palettes, uint32_t Palette, double& OutShade)
	{
		const auto Found = std::find(Palettes.begin(), Palettes.end(), Palette);
		if (Found == Palettes.end())
		{
			return false;
		}
		OutShade = static_cast<double>(Found - Palettes.begin() + 1) / static_cast<double>(Palettes.size());
		return true;
	}

	FBarberLook FBarberCatalog::Resolve(const FBarberAppearance& Appearance) const
	{
		FBarberLook Look;
		if (Body.HairStyles.empty())
		{
			return Look;
		}
		const bool bBald = Appearance.Hair.TextureId == BaldHairTexture;
		Look.HairStyle = FindChoice(Body.HairStyles, [&Appearance, bBald](const FCreationHairStyle& Hair)
		{
			return HairHead(Hair) == Appearance.HeadObjectId && Hair.bIsBald == bBald;
		});
		const FCreationHairStyle& Hair = Body.HairStyles[Look.HairStyle];
		const bool bAlternate = UsesAlternateFaceTextures(Appearance.SetupId);
		Look.Eyes = FindChoice(Body.Eyes, [&](const FCreationEyeStrip& Eyes)
		{
			return ReadFacePair(BarberEyes(Eyes, Hair), bAlternate).TextureId == Appearance.Eyes.TextureId;
		});
		Look.Nose = FindChoice(Body.Noses, [&](const FCreationFaceStrip& Nose)
		{
			return ReadFacePair(Nose.Appearance, bAlternate).TextureId == Appearance.Nose.TextureId;
		});
		Look.Mouth = FindChoice(Body.Mouths, [&](const FCreationFaceStrip& Mouth)
		{
			return ReadFacePair(Mouth.Appearance, bAlternate).TextureId == Appearance.Mouth.TextureId;
		});
		Look.EyeColor = FindChoice(Body.EyePaletteIds, [&](uint32_t Palette) { return Palette == Appearance.EyesPaletteId; });
		FindShade(SkinPalettes, Appearance.SkinPaletteId, Look.SkinShade);
		for (size_t Index = 0; Index < HairPalettes.size(); ++Index)
		{
			if (FindShade(HairPalettes[Index], Appearance.HairPaletteId, Look.HairShade))
			{
				Look.HairColor = static_cast<uint32_t>(Index);
				break;
			}
		}
		Look.bBodyOption = (HeritageKey == Empyrean && Appearance.BoundOption != 0u) ||
			((HeritageKey == Umbraen || HeritageKey == Penumbraen) && Appearance.SetupId == NoCrownSetup(HeritageKey, GenderKey)) ||
			(HeritageKey == Undead && std::any_of(std::begin(UndeadSetups), std::end(UndeadSetups), [&](const auto& Pair)
			{
				return Pair.second == Appearance.SetupId;
			}));
		return Look;
	}

	static uint32_t PaletteAtShade(const std::vector<uint32_t>& Palettes, double Shade)
	{
		if (Palettes.empty() || !std::isfinite(Shade) || Shade < 0 || Shade > 1)
		{
			return 0;
		}
		return Palettes[static_cast<size_t>((static_cast<double>(Palettes.size()) - 0.000001) * Shade)];
	}

	static void MergeAppearance(FObjDesc& Into, const FObjDesc& Layer)
	{
		for (const FAnimationPartChange& Part : Layer.AnimationPartChanges)
		{
			Into.AnimationPartChanges.erase(std::remove_if(Into.AnimationPartChanges.begin(), Into.AnimationPartChanges.end(),
				[&](const FAnimationPartChange& Old) { return Old.PartIndex == Part.PartIndex; }), Into.AnimationPartChanges.end());
			Into.AnimationPartChanges.push_back(Part);
		}
		for (const FTextureMapChange& Change : Layer.TextureChanges)
		{
			Into.TextureChanges.erase(std::remove_if(Into.TextureChanges.begin(), Into.TextureChanges.end(), [&](const FTextureMapChange& Old)
			{
				return Old.PartIndex == Change.PartIndex && Old.OldTextureId == Change.OldTextureId;
			}), Into.TextureChanges.end());
			Into.TextureChanges.push_back(Change);
		}
		Into.Subpalettes.insert(Into.Subpalettes.end(), Layer.Subpalettes.begin(), Layer.Subpalettes.end());
	}

	bool FBarberCatalog::Build(const FBarberLook& Look, FBarberAppearance& OutAppearance, FBarberPreview& OutPreview) const
	{
		if (Look.HairStyle >= Body.HairStyles.size() || Look.Eyes >= Body.Eyes.size() ||
			Look.Nose >= Body.Noses.size() || Look.Mouth >= Body.Mouths.size() ||
			Look.HairColor >= HairPalettes.size() || Look.EyeColor >= Body.EyePaletteIds.size() ||
			(Look.bBodyOption && !HasBodyOption()))
		{
			return false;
		}
		FBarberAppearance Appearance;
		Appearance.SkinPaletteId = PaletteAtShade(SkinPalettes, Look.SkinShade);
		Appearance.HairPaletteId = PaletteAtShade(HairPalettes[Look.HairColor], Look.HairShade);
		if (!Appearance.SkinPaletteId || !Appearance.HairPaletteId)
		{
			return false;
		}
		const FCreationHairStyle& Hair = Body.HairStyles[Look.HairStyle];
		const FObjDesc& Eyes = BarberEyes(Body.Eyes[Look.Eyes], Hair);
		const FObjDesc& Nose = Body.Noses[Look.Nose].Appearance;
		const FObjDesc& Mouth = Body.Mouths[Look.Mouth].Appearance;
		const bool bAlternate = UsesAlternateFaceTextures(Hair.AlternateSetupId);
		Appearance.BasePaletteId = Body.BasePaletteId;
		Appearance.HeadObjectId = HeritageKey == 6u ? 0u : HairHead(Hair);
		if (HeritageKey != 6u && HeritageKey != 12u && HeritageKey != 13u)
		{
			Appearance.Hair = ReadFacePair(Hair.Appearance);
		}
		Appearance.Eyes = ReadFacePair(Eyes, bAlternate);
		Appearance.Nose = ReadFacePair(Nose, bAlternate);
		Appearance.Mouth = ReadFacePair(Mouth, bAlternate);
		Appearance.EyesPaletteId = Body.EyePaletteIds[Look.EyeColor];
		Appearance.SetupId = Hair.AlternateSetupId ? Hair.AlternateSetupId : Body.SetupId;
		if (Look.bBodyOption)
		{
			if (HeritageKey == Umbraen || HeritageKey == Penumbraen)
			{
				Appearance.SetupId = NoCrownSetup(HeritageKey, GenderKey);
			}
			else if (HeritageKey == Undead)
			{
				for (const auto& [WithFlame, WithoutFlame] : UndeadSetups)
				{
					if (Appearance.SetupId == WithFlame)
					{
						Appearance.SetupId = WithoutFlame;
						break;
					}
				}
			}
			else if (HeritageKey == Empyrean)
			{
				Appearance.BoundOption = 1;
			}
		}
		FBarberPreview Preview;
		Preview.Parts = Body.BaseAppearance;
		Preview.Parts.PaletteId = Appearance.BasePaletteId;
		for (const FObjDesc* Layer : {&Hair.Appearance, &Eyes, &Nose, &Mouth})
		{
			MergeAppearance(Preview.Parts, *Layer);
		}
		Preview.Parts.Subpalettes.push_back({Appearance.SkinPaletteId, 0, 192});
		Preview.Parts.Subpalettes.push_back({Appearance.HairPaletteId, 192, 64});
		Preview.Parts.Subpalettes.push_back({Appearance.EyesPaletteId, 256, 64});
		OutAppearance = Appearance;
		OutPreview = std::move(Preview);
		return true;
	}

	void FBarberCatalog::ComposePalette(const FDatContainer& Portal, FBarberPreview& InOutPreview) const
	{
		InOutPreview.PaletteColors = ComposeObjectPalette(Portal, InOutPreview.Parts.PaletteId,
			InOutPreview.Parts.Subpalettes);
	}
}
