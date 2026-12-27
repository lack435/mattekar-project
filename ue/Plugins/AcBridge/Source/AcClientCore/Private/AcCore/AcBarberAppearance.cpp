#include "AcCore/AcBarberAppearance.h"
#include "AcCore/AcByteReader.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcObjectPalette.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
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

	bool IsUndeadPlayerSetup(uint32_t SetupId)
	{
		for (const auto& [WithFlame, WithoutFlame] : UndeadSetups)
		{
			if (SetupId == WithFlame || SetupId == WithoutFlame)
			{
				return true;
			}
		}
		return false;
	}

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
			// A set the DAT lacks keeps its place, so the other colours keep their index.
			std::vector<uint32_t> Palettes;
			if (!ReadDatPaletteWords(Portal, SetId, Palettes))
			{
				Palettes.clear();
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

	static const FObjDesc& BarberEyesForBald(const FCreationEyeStrip& Eyes, bool bIsBald)
	{
		return bIsBald ? Eyes.BaldAppearance : Eyes.Appearance;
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
	static std::optional<uint32_t> FindChoiceIndex(const std::vector<ValueType>& Values, PredicateType Predicate)
	{
		const auto Found = std::find_if(Values.begin(), Values.end(), Predicate);
		if (Found == Values.end())
		{
			return std::nullopt;
		}
		return static_cast<uint32_t>(Found - Values.begin());
	}

	static uint8_t DefaultHeadPartIndex(const FCreationGender& Body)
	{
		for (const FCreationHairStyle& Hair : Body.HairStyles)
		{
			if (!Hair.Appearance.AnimationPartChanges.empty())
			{
				return Hair.Appearance.AnimationPartChanges.front().PartIndex;
			}
		}
		return 0x10u;
	}

	template <typename EntryType, typename LayerAccessorType>
	static uint8_t FeatureTexturePartIndex(const std::vector<EntryType>& Entries, LayerAccessorType GetLayer, uint8_t Fallback)
	{
		for (const EntryType& Entry : Entries)
		{
			const FObjDesc& Layer = GetLayer(Entry);
			if (!Layer.TextureChanges.empty())
			{
				return Layer.TextureChanges.front().PartIndex;
			}
		}
		return Fallback;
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

	FBarberLook FBarberCatalog::Resolve(const FBarberAppearance& Appearance, uint32_t* OutUnmatchedFields) const
	{
		FBarberLook Look;
		uint32_t Unmatched = BarberField::None;
		const bool bBald = Appearance.Hair.TextureId == BaldHairTexture;
		const bool bHairlessTextureHeritage = HeritageKey == 6u || HeritageKey == 12u || HeritageKey == 13u;
		if (const std::optional<uint32_t> Found = FindChoiceIndex(Body.HairStyles, [bHairlessTextureHeritage, &Appearance, bBald](const FCreationHairStyle& Hair)
		{
			const uint32_t ExpectedHairTexture = bHairlessTextureHeritage ? 0u : ReadFacePair(Hair.Appearance).TextureId;
			return HairHead(Hair) == Appearance.HeadObjectId && Hair.bIsBald == bBald &&
				ExpectedHairTexture == Appearance.Hair.TextureId;
		}))
		{
			Look.HairStyle = *Found;
		}
		else
		{
			Unmatched |= BarberField::HairStyle;
		}
		const bool bEyesBald = (Unmatched & BarberField::HairStyle) ? bBald : Body.HairStyles[Look.HairStyle].bIsBald;
		const bool bAlternate = UsesAlternateFaceTextures(Appearance.SetupId);
		if (const std::optional<uint32_t> Found = FindChoiceIndex(Body.Eyes, [&](const FCreationEyeStrip& Eyes)
		{
			return ReadFacePair(BarberEyesForBald(Eyes, bEyesBald), bAlternate).TextureId == Appearance.Eyes.TextureId;
		}))
		{
			Look.Eyes = *Found;
		}
		else
		{
			Unmatched |= BarberField::Eyes;
		}
		if (const std::optional<uint32_t> Found = FindChoiceIndex(Body.Noses, [&](const FCreationFaceStrip& Nose)
		{
			return ReadFacePair(Nose.Appearance, bAlternate).TextureId == Appearance.Nose.TextureId;
		}))
		{
			Look.Nose = *Found;
		}
		else
		{
			Unmatched |= BarberField::Nose;
		}
		if (const std::optional<uint32_t> Found = FindChoiceIndex(Body.Mouths, [&](const FCreationFaceStrip& Mouth)
		{
			return ReadFacePair(Mouth.Appearance, bAlternate).TextureId == Appearance.Mouth.TextureId;
		}))
		{
			Look.Mouth = *Found;
		}
		else
		{
			Unmatched |= BarberField::Mouth;
		}
		if (const std::optional<uint32_t> Found = FindChoiceIndex(Body.EyePaletteIds,
			[&](uint32_t Palette) { return Palette == Appearance.EyesPaletteId; }))
		{
			Look.EyeColor = *Found;
		}
		else
		{
			Unmatched |= BarberField::EyePalette;
		}
		if (!FindShade(SkinPalettes, Appearance.SkinPaletteId, Look.SkinShade))
		{
			Unmatched |= BarberField::SkinPalette;
		}
		bool bMatchedHairPalette = false;
		for (size_t Index = 0; Index < HairPalettes.size(); ++Index)
		{
			if (FindShade(HairPalettes[Index], Appearance.HairPaletteId, Look.HairShade))
			{
				Look.HairColor = static_cast<uint32_t>(Index);
				bMatchedHairPalette = true;
				break;
			}
		}
		if (!bMatchedHairPalette)
		{
			Unmatched |= BarberField::HairPalette;
		}
		Look.bBodyOption = (HeritageKey == Empyrean && Appearance.BoundOption != 0u) ||
			((HeritageKey == Umbraen || HeritageKey == Penumbraen) && Appearance.SetupId == NoCrownSetup(HeritageKey, GenderKey)) ||
			(HeritageKey == Undead && std::any_of(std::begin(UndeadSetups), std::end(UndeadSetups), [&](const auto& Pair)
			{
				return Pair.second == Appearance.SetupId;
			}));
		if (OutUnmatchedFields)
		{
			*OutUnmatchedFields = Unmatched;
		}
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

	// A list the DAT leaves empty has no choice to make: its layer is left out, as retail's -1 leaves it.
	static bool IsBarberChoice(uint32_t Index, size_t Count)
	{
		return !Count || Index < Count;
	}

	bool FBarberCatalog::Build(const FBarberLook& Look, FBarberAppearance& OutAppearance, FBarberPreview& OutPreview,
		const FBarberAppearance* Server, uint32_t PreservedFields) const
	{
		if (!IsBarberChoice(Look.HairStyle, Body.HairStyles.size()) || !IsBarberChoice(Look.Eyes, Body.Eyes.size()) ||
			!IsBarberChoice(Look.Nose, Body.Noses.size()) || !IsBarberChoice(Look.Mouth, Body.Mouths.size()) ||
			!IsBarberChoice(Look.HairColor, HairPalettes.size()) ||
			!IsBarberChoice(Look.EyeColor, Body.EyePaletteIds.size()) ||
			!std::isfinite(Look.HairShade) || Look.HairShade < 0 || Look.HairShade > 1 ||
			(Look.bBodyOption && !HasBodyOption()))
		{
			return false;
		}
		const bool bKeepHair = Server && (Body.HairStyles.empty() || (PreservedFields & BarberField::HairStyle));
		const bool bKeepEyes = Server && (Body.Eyes.empty() || (PreservedFields & BarberField::Eyes));
		const bool bKeepNose = Server && (Body.Noses.empty() || (PreservedFields & BarberField::Nose));
		const bool bKeepMouth = Server && (Body.Mouths.empty() || (PreservedFields & BarberField::Mouth));
		const bool bKeepSkin = Server && (PreservedFields & BarberField::SkinPalette) && Server->SkinPaletteId != 0u;
		const bool bKeepHairPalette = Server && (HairPalettes.empty() || (PreservedFields & BarberField::HairPalette));
		const bool bKeepEyePalette = Server && (Body.EyePaletteIds.empty() || (PreservedFields & BarberField::EyePalette));

		FBarberAppearance Appearance;
		Appearance.SkinPaletteId = bKeepSkin ? Server->SkinPaletteId : PaletteAtShade(SkinPalettes, Look.SkinShade);
		Appearance.HairPaletteId = bKeepHairPalette ? Server->HairPaletteId
			: (HairPalettes.empty() ? 0u : PaletteAtShade(HairPalettes[Look.HairColor], Look.HairShade));
		if (!bKeepHairPalette && !Appearance.HairPaletteId && Server)
		{
			Appearance.HairPaletteId = Server->HairPaletteId;
		}
		if (!Appearance.SkinPaletteId)
		{
			return false;
		}
		const FCreationHairStyle NoHair{};
		const FObjDesc NoLayer{};
		const FCreationHairStyle& Hair = Body.HairStyles.empty() ? NoHair : Body.HairStyles[Look.HairStyle];
		const bool bBald = bKeepHair ? (Server->Hair.TextureId == BaldHairTexture) : Hair.bIsBald;
		const FObjDesc& Eyes = Body.Eyes.empty() ? NoLayer : BarberEyesForBald(Body.Eyes[Look.Eyes], bBald);
		const FObjDesc& Nose = Body.Noses.empty() ? NoLayer : Body.Noses[Look.Nose].Appearance;
		const FObjDesc& Mouth = Body.Mouths.empty() ? NoLayer : Body.Mouths[Look.Mouth].Appearance;
		Appearance.BasePaletteId = (Server && Server->BasePaletteId) ? Server->BasePaletteId : Body.BasePaletteId;
		if (bKeepHair)
		{
			const bool bServerBodyOption = Resolve(*Server).bBodyOption;
			Appearance.HeadObjectId = Server->HeadObjectId;
			Appearance.Hair = Server->Hair;
			Appearance.SetupId = Look.bBodyOption == bServerBodyOption
				? Server->SetupId : SetBodyOption(Server->SetupId, Look.bBodyOption);
			if (HeritageKey == Empyrean)
			{
				Appearance.BoundOption = Look.bBodyOption == bServerBodyOption
					? Server->BoundOption : (Look.bBodyOption ? 1u : 0u);
			}
		}
		else
		{
			Appearance.HeadObjectId = HeritageKey == 6u ? 0u : HairHead(Hair);
			if (HeritageKey != 6u && HeritageKey != 12u && HeritageKey != 13u)
			{
				Appearance.Hair = ReadFacePair(Hair.Appearance);
			}
			Appearance.SetupId = Hair.AlternateSetupId ? Hair.AlternateSetupId : Body.SetupId;
			if (Look.bBodyOption)
			{
				Appearance.SetupId = SetBodyOption(Appearance.SetupId, true);
				if (HeritageKey == Empyrean)
				{
					Appearance.BoundOption = 1;
				}
			}
		}
		const bool bAlternate = UsesAlternateFaceTextures(bKeepHair ? Appearance.SetupId : Hair.AlternateSetupId);
		Appearance.Eyes = bKeepEyes ? Server->Eyes : ReadFacePair(Eyes, bAlternate);
		Appearance.Nose = bKeepNose ? Server->Nose : ReadFacePair(Nose, bAlternate);
		Appearance.Mouth = bKeepMouth ? Server->Mouth : ReadFacePair(Mouth, bAlternate);
		Appearance.EyesPaletteId = bKeepEyePalette ? Server->EyesPaletteId
			: (Body.EyePaletteIds.empty() ? 0u : Body.EyePaletteIds[Look.EyeColor]);

		const uint8_t HeadPart = DefaultHeadPartIndex(Body);
		FObjDesc ServerHairLayer{};
		if (bKeepHair)
		{
			if (Server->HeadObjectId)
			{
				ServerHairLayer.AnimationPartChanges.push_back({HeadPart, Server->HeadObjectId});
			}
			if (Server->Hair.TextureId && Server->Hair.DefaultTextureId)
			{
				const uint8_t HairPart = FeatureTexturePartIndex(Body.HairStyles,
					[](const FCreationHairStyle& Entry) -> const FObjDesc& { return Entry.Appearance; }, HeadPart);
				ServerHairLayer.TextureChanges.push_back({HairPart, Server->Hair.DefaultTextureId, Server->Hair.TextureId});
			}
		}
		FObjDesc ServerEyesLayer{};
		if (bKeepEyes && Server->Eyes.TextureId && Server->Eyes.DefaultTextureId)
		{
			const uint8_t EyesPart = FeatureTexturePartIndex(Body.Eyes,
				[bBald](const FCreationEyeStrip& Entry) -> const FObjDesc& { return BarberEyesForBald(Entry, bBald); }, HeadPart);
			ServerEyesLayer.TextureChanges.push_back({EyesPart, Server->Eyes.DefaultTextureId, Server->Eyes.TextureId});
		}
		FObjDesc ServerNoseLayer{};
		if (bKeepNose && Server->Nose.TextureId && Server->Nose.DefaultTextureId)
		{
			const uint8_t NosePart = FeatureTexturePartIndex(Body.Noses,
				[](const FCreationFaceStrip& Entry) -> const FObjDesc& { return Entry.Appearance; }, HeadPart);
			ServerNoseLayer.TextureChanges.push_back({NosePart, Server->Nose.DefaultTextureId, Server->Nose.TextureId});
		}
		FObjDesc ServerMouthLayer{};
		if (bKeepMouth && Server->Mouth.TextureId && Server->Mouth.DefaultTextureId)
		{
			const uint8_t MouthPart = FeatureTexturePartIndex(Body.Mouths,
				[](const FCreationFaceStrip& Entry) -> const FObjDesc& { return Entry.Appearance; }, HeadPart);
			ServerMouthLayer.TextureChanges.push_back({MouthPart, Server->Mouth.DefaultTextureId, Server->Mouth.TextureId});
		}

		FBarberPreview Preview;
		Preview.Parts = Body.BaseAppearance;
		Preview.Parts.PaletteId = Appearance.BasePaletteId;
		for (const FObjDesc* Layer : {
			bKeepHair ? &ServerHairLayer : &Hair.Appearance,
			bKeepEyes ? &ServerEyesLayer : &Eyes,
			bKeepNose ? &ServerNoseLayer : &Nose,
			bKeepMouth ? &ServerMouthLayer : &Mouth})
		{
			MergeAppearance(Preview.Parts, *Layer);
		}
		Preview.Parts.Subpalettes.push_back({Appearance.SkinPaletteId, 0, 192});
		if (Appearance.HairPaletteId)
		{
			Preview.Parts.Subpalettes.push_back({Appearance.HairPaletteId, 192, 64});
		}
		if (Appearance.EyesPaletteId)
		{
			Preview.Parts.Subpalettes.push_back({Appearance.EyesPaletteId, 256, 64});
		}
		OutAppearance = Appearance;
		OutPreview = std::move(Preview);
		return true;
	}

	uint32_t FBarberCatalog::SetBodyOption(uint32_t SetupId, bool bBodyOption) const
	{
		if (HeritageKey == Umbraen || HeritageKey == Penumbraen)
		{
			return bBodyOption ? NoCrownSetup(HeritageKey, GenderKey) : Body.SetupId;
		}
		if (HeritageKey == Undead)
		{
			for (const auto& [WithFlame, WithoutFlame] : UndeadSetups)
			{
				if (SetupId == (bBodyOption ? WithFlame : WithoutFlame))
				{
					return bBodyOption ? WithoutFlame : WithFlame;
				}
			}
		}
		return SetupId;
	}

	void FBarberCatalog::KeepUnoffered(const FBarberLook& Look, const FBarberAppearance& Server, FBarberAppearance& InOutAppearance,
		uint32_t PreservedFields) const
	{
		if (Server.BasePaletteId)
		{
			InOutAppearance.BasePaletteId = Server.BasePaletteId;
		}
		if (Body.Eyes.empty() || (PreservedFields & BarberField::Eyes))
		{
			InOutAppearance.Eyes = Server.Eyes;
		}
		if (Body.Noses.empty() || (PreservedFields & BarberField::Nose))
		{
			InOutAppearance.Nose = Server.Nose;
		}
		if (Body.Mouths.empty() || (PreservedFields & BarberField::Mouth))
		{
			InOutAppearance.Mouth = Server.Mouth;
		}
		if (Body.HairStyles.empty() || (PreservedFields & BarberField::HairStyle))
		{
			const bool bServerBodyOption = Resolve(Server).bBodyOption;
			InOutAppearance.Hair = Server.Hair;
			InOutAppearance.HeadObjectId = Server.HeadObjectId;
			// The body option still applies, to the server's own body.
			InOutAppearance.SetupId = Look.bBodyOption == bServerBodyOption
				? Server.SetupId : SetBodyOption(Server.SetupId, Look.bBodyOption);
			if (HeritageKey == Empyrean)
			{
				InOutAppearance.BoundOption = Look.bBodyOption == bServerBodyOption
					? Server.BoundOption : (Look.bBodyOption ? 1u : 0u);
			}
		}
		if ((PreservedFields & BarberField::SkinPalette) && Server.SkinPaletteId)
		{
			InOutAppearance.SkinPaletteId = Server.SkinPaletteId;
		}
		if (!InOutAppearance.HairPaletteId || (PreservedFields & BarberField::HairPalette))
		{
			InOutAppearance.HairPaletteId = Server.HairPaletteId;
		}
		if (!InOutAppearance.EyesPaletteId || (PreservedFields & BarberField::EyePalette))
		{
			InOutAppearance.EyesPaletteId = Server.EyesPaletteId;
		}
	}

	void FBarberCatalog::ComposePalette(const FDatContainer& Portal, FBarberPreview& InOutPreview) const
	{
		InOutPreview.PaletteColors = ComposeObjectPalette(Portal, InOutPreview.Parts.PaletteId,
			InOutPreview.Parts.Subpalettes);
	}
}
