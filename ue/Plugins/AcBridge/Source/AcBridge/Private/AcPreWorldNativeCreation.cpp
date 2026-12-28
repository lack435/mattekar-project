#include "AcPreWorldNativeCreation.h"
#include "AcPreWorldMatchedLook.h"

#include "AcCore/AcHeritagePage.h"

#include "Containers/StringConv.h"
#include "HAL/PlatformTime.h"

#include <algorithm>
#include <cmath>
#include <filesystem>

static int32 NativeCreationIndex(int32 Index, size_t Count)
{
	// Retail holds -1 for a list the DAT leaves empty.
	return Index >= 0 && static_cast<size_t>(Index) < Count ? Index : Count ? 0 : -1;
}

bool FAcPreWorldNativeCreation::Open(const FString& Directory, bool bAllowExpansion,
	const AcCore::FClientRuleProfile& InClientRules)
{
	ClientRules = InClientRules;
	Rules = ClientRules.GetCreationRules(bAllowExpansion);
	if (!Portal.Open(std::filesystem::path(*Directory) / "client_portal.dat") ||
		!AcCore::LoadCharacterGenerationTables(Portal, Tables) || Tables.CharacterGeneration.Heritages.empty())
	{
		return false;
	}
	Rules.WithheldHeritages = AcCore::ReadWithheldHeritages(std::filesystem::path(*Directory));
	const TArray<uint32> Offered = FindOfferedHeritages(MAX_uint32);
	if (Offered.IsEmpty())
	{
		return false;
	}
	Generation = FPlatformTime::Cycles64();
	if (!Generation)
	{
		Generation = 1;
	}
	Choice.Heritage = Offered[0];
	Choice.Gender = 1;
	Choice.Template = 0;
	Choice.SkinShade = 0.5;
	Choice.HairShade = 0.5;
	if (!Refit(Choice, true, true))
	{
		return false;
	}
	StateGeneration = 1;
	BuildCatalog();
	return true;
}

TArray<uint32> FAcPreWorldNativeCreation::FindOfferedHeritages(uint32 Last) const
{
	TArray<uint32> Offered;
	for (const auto& [Id, Heritage] : Tables.CharacterGeneration.Heritages)
	{
		if (Id <= Last && !Heritage.Genders.empty() && Rules.IsHeritageOffered(Id))
		{
			Offered.Add(Id);
		}
	}
	return Offered;
}

bool FAcPreWorldNativeCreation::Refit(AcCore::FCharacterCreation& InOutChoice, bool bResetBuild,
	bool bResetStartingArea) const
{
	const AcCore::FCreationHeritage* Heritage = Tables.FindHeritage(InOutChoice.Heritage);
	if (!Heritage || Heritage->Genders.empty() || !Rules.IsHeritageOffered(InOutChoice.Heritage))
	{
		return false;
	}
	if (!Tables.FindGender(InOutChoice.Heritage, InOutChoice.Gender))
	{
		InOutChoice.Gender = Heritage->Genders.begin()->first;
	}
	const AcCore::FCreationGender& Gender = *Tables.FindGender(InOutChoice.Heritage, InOutChoice.Gender);
	if (bResetBuild)
	{
		// The fitter maps an inherited profession to the Olthoi/Acid template.
		// Preserve -1 only when the player actually selected a custom build.
		if (!AcCore::ApplyCharacterCreationTemplate(Tables, InOutChoice))
		{
			return false;
		}
	}
	InOutChoice.Eyes = NativeCreationIndex(InOutChoice.Eyes, Gender.Eyes.size());
	InOutChoice.Nose = NativeCreationIndex(InOutChoice.Nose, Gender.Noses.size());
	InOutChoice.Mouth = NativeCreationIndex(InOutChoice.Mouth, Gender.Mouths.size());
	InOutChoice.HairStyle = NativeCreationIndex(InOutChoice.HairStyle, Gender.HairStyles.size());
	InOutChoice.HairColor = NativeCreationIndex(InOutChoice.HairColor, Gender.HairPaletteSetIds.size());
	InOutChoice.EyeColor = NativeCreationIndex(InOutChoice.EyeColor, Gender.EyePaletteIds.size());
	const auto RefitClothing = [&](AcCore::FCreationClothing& Clothing,
		const std::vector<AcCore::FCreationClothingStyle>& Styles, bool bOptional)
	{
		if (bOptional && Clothing.Style == -1)
		{
			return;
		}
		Clothing.Style = NativeCreationIndex(Clothing.Style, Styles.size());
		const std::vector<uint32> Offered = Styles.empty() ? std::vector<uint32>()
			: Tables.GetClothingColors(Gender, Styles[Clothing.Style]);
		if (std::find(Offered.begin(), Offered.end(), Clothing.PaletteTemplateId) == Offered.end())
		{
			Clothing.PaletteTemplateId = Offered.empty() ? 0u : Offered.front();
		}
	};
	RefitClothing(InOutChoice.Headgear, Gender.Headgear, true);
	RefitClothing(InOutChoice.Shirt, Gender.Shirts, false);
	RefitClothing(InOutChoice.Trousers, Gender.Trousers, false);
	RefitClothing(InOutChoice.Footwear, Gender.Footwear, false);
	if (InOutChoice.StartingArea >= Tables.CharacterGeneration.StartingAreas.size() ||
		(!Rules.bAllowHeritageFourAndSanamar &&
		 Tables.CharacterGeneration.StartingAreas[InOutChoice.StartingArea].Name == "Sanamar") || bResetStartingArea)
	{
		const int32 AreaCount = static_cast<int32>(Tables.CharacterGeneration.StartingAreas.size());
		const auto IsOffered = [&](int32 Id)
		{
			return Id >= 0 && Id < AreaCount &&
				(Rules.bAllowHeritageFourAndSanamar || Tables.CharacterGeneration.StartingAreas[Id].Name != "Sanamar");
		};
		const auto Area = std::find_if(Heritage->PrimaryStartingAreas.begin(), Heritage->PrimaryStartingAreas.end(), IsOffered);
		// A heritage without a town of its own starts in the first one there is.
		int32 Chosen = Area != Heritage->PrimaryStartingAreas.end() ? *Area : 0;
		while (Chosen < AreaCount && !IsOffered(Chosen))
		{
			++Chosen;
		}
		if (Chosen >= AreaCount)
		{
			return false;
		}
		InOutChoice.StartingArea = static_cast<uint32>(Chosen);
	}
	return true;
}

bool FAcPreWorldNativeCreation::Apply(const AcPreWorldCreationProposal& Proposal, bool bChooseProfession,
	bool bMatched)
{
	if (Proposal.schema != AC_PREWORLD_CREATION_PROPOSAL_SCHEMA ||
		(static_cast<uint64>(Proposal.catalog_generation_hi) << 32 | Proposal.catalog_generation_lo) != Generation ||
		Proposal.skill_count > AC_PREWORLD_CREATION_MAX_SKILLS)
	{
		return false;
	}
	AcCore::FCharacterCreation Next = Choice;
	Next.Heritage = Proposal.heritage_key;
	Next.Gender = Proposal.gender_key;
	if (bChooseProfession)
	{
		Next.Template = Proposal.template_index;
	}
	Next.StartingArea = Proposal.start_area;
	Next.Eyes = Proposal.eyes_index;
	Next.Nose = Proposal.nose_index;
	Next.Mouth = Proposal.mouth_index;
	Next.HairColor = Proposal.hair_color_index;
	Next.EyeColor = Proposal.eye_color_index;
	Next.HairStyle = Proposal.hair_style_index;
	Next.SkinShade = Proposal.skin_shade;
	Next.HairShade = Proposal.hair_shade;
	const AcCore::FCreationGender* Gender = Tables.FindGender(Next.Heritage, Next.Gender);
	if (!Gender)
	{
		return false;
	}
	// A colour's index counts the style's own colours, as the swatches do (GetClothingColors).
	const auto SetClothing = [&](AcCore::FCreationClothing& Clothing, const std::vector<AcCore::FCreationClothingStyle>& Styles,
		int32 Style, int32 Color, float Shade)
	{
		const std::vector<uint32> Offered = Style >= 0 && static_cast<size_t>(Style) < Styles.size() ?
			Tables.GetClothingColors(*Gender, Styles[Style]) : std::vector<uint32>();
		Clothing.Style = Style;
		Clothing.Shade = Shade;
		Clothing.PaletteTemplateId = Color >= 0 && static_cast<size_t>(Color) < Offered.size() ? Offered[Color] : 0;
	};
	SetClothing(Next.Headgear, Gender->Headgear, Proposal.headgear_style_index, Proposal.headgear_color_index,
		Proposal.headgear_shade);
	SetClothing(Next.Shirt, Gender->Shirts, Proposal.shirt_style_index, Proposal.shirt_color_index,
		Proposal.shirt_shade);
	SetClothing(Next.Trousers, Gender->Trousers, Proposal.trousers_style_index, Proposal.trousers_color_index,
		Proposal.trousers_shade);
	SetClothing(Next.Footwear, Gender->Footwear, Proposal.footwear_style_index, Proposal.footwear_color_index,
		Proposal.footwear_shade);
	for (size_t Index = 0; Index < Next.Attributes.size(); ++Index)
	{
		Next.Attributes[Index] = static_cast<int32>(Proposal.attributes[Index]);
	}
	// A server's table may have skills past the proposal's last slot; those keep their level.
	Next.Skills.resize(FMath::Max<size_t>(Next.Skills.size(), Proposal.skill_count), AcCore::ECreationSkill::Undefined);
	for (uint32 Index = 0; Index < Proposal.skill_count; ++Index)
	{
		Next.Skills[Index] = static_cast<AcCore::ECreationSkill>(Proposal.skill_levels[Index]);
	}
	const bool bHeritageChanged = Next.Heritage != Choice.Heritage;
	const bool bResetBuild = bHeritageChanged || bChooseProfession;
	if (!Refit(Next, bResetBuild, bHeritageChanged))
	{
		return false;
	}
	const bool bGenderChanged = Next.Gender != Choice.Gender;
	if (bMatched && !bLookChosen && (bHeritageChanged || bGenderChanged))
	{
		if (bHeritageChanged)
		{
			AcPreWorldMatchedLook::Match(Tables, Next);
		}
		AcPreWorldMatchedLook::GiveHair(Tables, Next);
	}
	const bool bChoosesLook = !bHeritageChanged && !bGenderChanged && !AcPreWorldMatchedLook::IsSame(Next, Choice);
	Next.Name = "Preview";
	for (double Shade : {Next.SkinShade, Next.HairShade, Next.Headgear.Shade, Next.Shirt.Shade, Next.Trousers.Shade, Next.Footwear.Shade})
	{
		if (!std::isfinite(Shade))
		{
			return false;
		}
	}
	if (AcCore::ValidateCharacterCreation(Tables, Next, Rules) != AcCore::ECharacterCreationError::None)
	{
		return false;
	}
	if (!bResetBuild && (Next.Attributes != Choice.Attributes || Next.Skills != Choice.Skills))
	{
		Next.Template = AcCore::FitCharacterCreationTemplate(Tables, Next);
	}
	bLookChosen |= bChoosesLook;
	Choice = std::move(Next);
	++StateGeneration;
	return true;
}

bool FAcPreWorldNativeCreation::BuildSubmission(const AcPreWorldCreationProposal& Proposal,
	AcCore::FCharacterCreation& OutChoice, FString& OutReason) const
{
	size_t Length = 0;
	while (Length < sizeof(Proposal.requested_name) && Proposal.requested_name[Length])
	{
		++Length;
	}
	if (Length == sizeof(Proposal.requested_name))
	{
		OutReason = TEXT("Enter a valid character name of at most 32 letters and separators.");
		return false;
	}
	OutChoice = Choice;
	OutChoice.Name = AcCore::FormatCharacterCreationName(std::string_view(Proposal.requested_name, Length));
	OutChoice.Template = AcCore::FitCharacterCreationTemplate(Tables, OutChoice);
	if (AcCore::ValidateCharacterCreation(Tables, OutChoice, Rules) != AcCore::ECharacterCreationError::None)
	{
		OutReason = TEXT("The name or character choices are invalid. Review them and try again.");
		return false;
	}
	return true;
}
