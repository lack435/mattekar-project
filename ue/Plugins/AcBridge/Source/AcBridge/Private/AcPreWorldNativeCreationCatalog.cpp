#include "AcPreWorldNativeCreation.h"
#include "AcPreWorldMatchedLook.h"

#include "AcBookCodePage.h"
#include "AcCore/AcStartingGear.h"
#include "Containers/StringConv.h"
#include "Math/UnrealMathUtility.h"

#include <algorithm>

static FString CreationLabel(std::string_view Text)
{
	const FUTF8ToTCHAR Converted(Text.data(), static_cast<int32>(Text.size()));
	return FString(Converted.Length(), Converted.Get());
}

void FAcPreWorldNativeCreation::BuildCatalog()
{
	Catalog = {};
	SkillDefinitions.Reset();
	Catalog.bValid = true;
	Catalog.bComplete = true;
	Catalog.Flags = AC_PREWORLD_CREATION_CATALOG_VALID | AC_PREWORLD_CREATION_CATALOG_COMPLETE;
	Catalog.Generation = Generation;
	Catalog.StartAreaCount = static_cast<uint32>(Tables.CharacterGeneration.StartingAreas.size());
	Catalog.SkillCount = static_cast<uint32>(Tables.Skills.size());
	const auto Add = [&](uint32 Kind, uint32 Index, uint32 Heritage, uint32 Gender,
		const FString& Label = FString()) -> FAcPreWorldCreationOptionState&
	{
		FAcPreWorldCreationOptionState& Option = Catalog.Options.AddDefaulted_GetRef();
		Option.Kind = Kind;
		Option.NativeIndex = Index;
		Option.HeritageKey = Heritage;
		Option.GenderKey = Gender;
		Option.Label = Label;
		Option.Flags = Label.IsEmpty() ? 0u : AC_PREWORLD_CREATION_OPTION_FLAG_LABEL_VALID;
		return Option;
	};
	for (uint32 Index = 0; Index < Tables.CharacterGeneration.StartingAreas.size(); ++Index)
	{
		const std::string& Name = Tables.CharacterGeneration.StartingAreas[Index].Name;
		if (Rules.bAllowHeritageFourAndSanamar || Name != "Sanamar")
		{
			Add(AC_PREWORLD_CREATION_OPTION_START_AREA, Index, 0, 0, CreationLabel(ClientRules.GetStartingAreaLabel(Name)));
		}
	}
	for (const auto& [HeritageId, Heritage] : Tables.CharacterGeneration.Heritages)
	{
		if (Heritage.Genders.empty() || !Rules.IsHeritageOffered(HeritageId))
		{
			continue;
		}
		++Catalog.HeritageCount;
		FAcPreWorldCreationOptionState& Row = Add(AC_PREWORLD_CREATION_OPTION_HERITAGE,
			HeritageId, HeritageId, 0, CreationLabel(Heritage.Name));
		Row.DataId0 = Heritage.IconId;
		Row.DataId1 = Heritage.SetupId;
		Row.Value0 = static_cast<int32>(Heritage.AttributeCredits);
		Row.Value1 = static_cast<int32>(Heritage.SkillCredits);
		Row.Flags |= AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID0_VALID | AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID1_VALID |
			AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID | AC_PREWORLD_CREATION_OPTION_FLAG_VALUE1_VALID;
		for (uint32 Index = 0; Index < Heritage.Templates.size(); ++Index)
		{
			// #8259: template 0 is retail's Custom choice. The DAT names it after the title a custom
			// build gets ("Adventurer"), but retail's Profession page offers it as Custom beside the
			// presets. A heritage with one template (the Olthoi) keeps the DAT's name.
			const bool bCustom = Index == 0 && Heritage.Templates.size() > 1;
			FAcPreWorldCreationOptionState& Template = Add(AC_PREWORLD_CREATION_OPTION_TEMPLATE, Index,
				HeritageId, 0, bCustom ? FString(TEXT("Custom")) : CreationLabel(Heritage.Templates[Index].Name));
			Template.DataId0 = Heritage.Templates[Index].IconId;
			Template.Flags |= AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID0_VALID;
		}
		for (const AcCore::FCreationHeritageSkill& Skill : Heritage.Skills)
		{
			FAcPreWorldCreationOptionState& Option = Add(AC_PREWORLD_CREATION_OPTION_SKILL, Skill.SkillId, HeritageId, 0);
			Option.Value0 = Skill.Costs.Trained;
			Option.Value1 = Skill.Costs.Specialized;
			Option.Flags |= AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT |
				AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID | AC_PREWORLD_CREATION_OPTION_FLAG_VALUE1_VALID;
		}
		for (const auto& [GenderId, Gender] : Heritage.Genders)
		{
			++Catalog.GenderCount;
			FAcPreWorldCreationOptionState& GenderRow = Add(AC_PREWORLD_CREATION_OPTION_GENDER,
				GenderId, HeritageId, GenderId, CreationLabel(Gender.Name));
			GenderRow.DataId0 = Gender.SetupId;
			GenderRow.DataId1 = Gender.IconId;
			GenderRow.Flags |= AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID0_VALID | AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID1_VALID;
			const auto AddIndexed = [&](uint32 Kind, size_t Count)
			{
				for (uint32 Index = 0; Index < Count; ++Index)
				{
					FAcPreWorldCreationOptionState& Option = Add(Kind, Index, HeritageId, GenderId);
					switch (Kind)
					{
					case AC_PREWORLD_CREATION_OPTION_HAIR_COLOR: Option.DataId0 = Gender.HairPaletteSetIds[Index]; break;
					case AC_PREWORLD_CREATION_OPTION_HAIR_STYLE: Option.DataId0 = Gender.HairStyles[Index].IconId; break;
					case AC_PREWORLD_CREATION_OPTION_EYE_COLOR: Option.DataId0 = Gender.EyePaletteIds[Index]; break;
					case AC_PREWORLD_CREATION_OPTION_EYES: Option.DataId0 = Gender.Eyes[Index].IconId; break;
					case AC_PREWORLD_CREATION_OPTION_NOSE: Option.DataId0 = Gender.Noses[Index].IconId; break;
					case AC_PREWORLD_CREATION_OPTION_MOUTH: Option.DataId0 = Gender.Mouths[Index].IconId; break;
					case AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR: Option.DataId0 = Gender.ClothingColors[Index]; break;
					default: break;
					}
					Option.Flags |= AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID0_VALID;
				}
			};
			AddIndexed(AC_PREWORLD_CREATION_OPTION_HAIR_COLOR, Gender.HairPaletteSetIds.size());
			AddIndexed(AC_PREWORLD_CREATION_OPTION_HAIR_STYLE, Gender.HairStyles.size());
			AddIndexed(AC_PREWORLD_CREATION_OPTION_EYE_COLOR, Gender.EyePaletteIds.size());
			AddIndexed(AC_PREWORLD_CREATION_OPTION_EYES, Gender.Eyes.size());
			AddIndexed(AC_PREWORLD_CREATION_OPTION_NOSE, Gender.Noses.size());
			AddIndexed(AC_PREWORLD_CREATION_OPTION_MOUTH, Gender.Mouths.size());
			AddIndexed(AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR, Gender.ClothingColors.size());
			const auto AddStyles = [&](uint32 Kind, const std::vector<AcCore::FCreationClothingStyle>& Styles)
			{
				for (uint32 Index = 0; Index < Styles.size(); ++Index)
				{
					FAcPreWorldCreationOptionState& Style = Add(Kind, Index, HeritageId, GenderId, CreationLabel(Styles[Index].Name));
					Style.DataId0 = Styles[Index].ClothingTableId;
					Style.DataId1 = Styles[Index].StartingItemId;
					// How many colours it has of its own (AcPreWorldCreationStep::ChoiceValues).
					Style.Value0 = static_cast<int32>(Tables.GetClothingColors(Gender, Styles[Index]).size());
					Style.Flags |= AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID0_VALID | AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID1_VALID |
						AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID;
				}
			};
			AddStyles(AC_PREWORLD_CREATION_OPTION_HEADGEAR_STYLE, Gender.Headgear);
			AddStyles(AC_PREWORLD_CREATION_OPTION_SHIRT_STYLE, Gender.Shirts);
			AddStyles(AC_PREWORLD_CREATION_OPTION_TROUSERS_STYLE, Gender.Trousers);
			AddStyles(AC_PREWORLD_CREATION_OPTION_FOOTWEAR_STYLE, Gender.Footwear);
		}
	}
	for (const auto& [Id, Skill] : Tables.Skills)
	{
		FAcPreWorldCreationOptionState& Option = Add(AC_PREWORLD_CREATION_OPTION_SKILL, Id, 0, 0, CreationLabel(Skill.Name));
		Option.DataId0 = Skill.IconId;
		Option.Value0 = Skill.Costs.Trained;
		Option.Value1 = Skill.Costs.Specialized;
		Option.Flags |= AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID | AC_PREWORLD_CREATION_OPTION_FLAG_VALUE1_VALID |
			AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID0_VALID;
		FAcCharacterCatalogEntry& Entry = SkillDefinitions.Add(Id);
		Entry.Name = AcBookCodePage::Decode(Skill.Name.data(), static_cast<int32>(Skill.Name.size()));
		Entry.Description = AcBookCodePage::Decode(Skill.Description.data(), static_cast<int32>(Skill.Description.size()));
		Entry.Category = Skill.Category;
		Entry.Attribute1 = Skill.Formula.FirstAttribute;
		Entry.Attribute2 = Skill.Formula.SecondAttribute;
		Entry.FormulaW = Skill.Formula.Constant;
		Entry.FormulaX = Skill.Formula.FirstFactor;
		Entry.FormulaY = Skill.Formula.SecondFactor;
		Entry.FormulaDivisor = Skill.Formula.Divisor;
		Entry.MinimumLevel = Skill.MinimumLevel;
	}
}

bool FAcPreWorldNativeCreation::OffersOlderWeaponSkills() const
{
	for (const auto& [Id, Skill] : Tables.Skills)
	{
		if (Skill.Costs.Trained >= 0 && AcCore::IsOlderWeaponSkill(Id))
		{
			return true;
		}
	}
	return false;
}

void FAcPreWorldNativeCreation::CopyPresentation(FAcPreWorldCreationCatalogState& OutCatalog,
	FAcPreWorldCreationStateState& OutState)
{
	OutCatalog = Catalog;
	CopyState(OutState);
}

void FAcPreWorldNativeCreation::CopyState(FAcPreWorldCreationStateState& OutState)
{
	if (!Figure.bPreviewValid || FigureChoice.Heritage != Choice.Heritage || FigureChoice.Gender != Choice.Gender ||
		!AcPreWorldMatchedLook::IsSame(FigureChoice, Choice))
	{
		Figure = {};
		BuildPreview(Choice, Figure);
		FigureChoice = Choice;
		++StateGeneration;
	}
	OutState = Figure;
	OutState.bValid = true;
	OutState.bComplete = true;
	OutState.Flags |= AC_PREWORLD_CREATION_STATE_VALID | AC_PREWORLD_CREATION_STATE_COMPLETE;
	OutState.CatalogGeneration = Generation;
	OutState.StateGeneration = StateGeneration;
	const AcCore::FCreationHeritage& Heritage = *Tables.FindHeritage(Choice.Heritage);
	const AcCore::FCreationGender& Gender = *Tables.FindGender(Choice.Heritage, Choice.Gender);
	OutState.TotalAttributeCredits = Heritage.AttributeCredits;
	OutState.RemainingAttributeCredits = static_cast<uint32>(AcCore::GetRemainingCreationAttributeCredits(Heritage.AttributeCredits, Choice.Attributes));
	OutState.TotalSkillCredits = Heritage.SkillCredits;
	OutState.RemainingSkillCredits = Heritage.SkillCredits - AcCore::GetSpentCreationSkillCredits(Tables, Choice);
	AcPreWorldCreationProposal& Echo = OutState.Echo;
	Echo.schema = AC_PREWORLD_CREATION_PROPOSAL_SCHEMA;
	Echo.catalog_generation_lo = static_cast<uint32>(Generation);
	Echo.catalog_generation_hi = static_cast<uint32>(Generation >> 32);
	Echo.heritage_key = Choice.Heritage;
	Echo.gender_key = Choice.Gender;
	Echo.template_index = Choice.Template;
	Echo.start_area = Choice.StartingArea;
	Echo.eyes_index = Choice.Eyes;
	Echo.nose_index = Choice.Nose;
	Echo.mouth_index = Choice.Mouth;
	Echo.hair_color_index = Choice.HairColor;
	Echo.eye_color_index = Choice.EyeColor;
	Echo.hair_style_index = Choice.HairStyle;
	Echo.skin_shade = static_cast<float>(Choice.SkinShade);
	Echo.hair_shade = static_cast<float>(Choice.HairShade);
	// Counted among the style's own colours, as Apply reads it back.
	const auto ColorIndex = [&](const AcCore::FCreationClothing& Clothing,
		const std::vector<AcCore::FCreationClothingStyle>& Styles)
	{
		const std::vector<uint32> Offered = Clothing.Style >= 0 && static_cast<size_t>(Clothing.Style) < Styles.size() ?
			Tables.GetClothingColors(Gender, Styles[Clothing.Style]) : std::vector<uint32>();
		const auto Found = std::find(Offered.begin(), Offered.end(), Clothing.PaletteTemplateId);
		return Found == Offered.end() ? 0 : static_cast<int32>(Found - Offered.begin());
	};
	Echo.headgear_style_index = Choice.Headgear.Style;
	Echo.headgear_color_index = ColorIndex(Choice.Headgear, Gender.Headgear);
	Echo.shirt_style_index = Choice.Shirt.Style;
	Echo.shirt_color_index = ColorIndex(Choice.Shirt, Gender.Shirts);
	Echo.trousers_style_index = Choice.Trousers.Style;
	Echo.trousers_color_index = ColorIndex(Choice.Trousers, Gender.Trousers);
	Echo.footwear_style_index = Choice.Footwear.Style;
	Echo.footwear_color_index = ColorIndex(Choice.Footwear, Gender.Footwear);
	Echo.headgear_shade = static_cast<float>(Choice.Headgear.Shade);
	Echo.shirt_shade = static_cast<float>(Choice.Shirt.Shade);
	Echo.trousers_shade = static_cast<float>(Choice.Trousers.Shade);
	Echo.footwear_shade = static_cast<float>(Choice.Footwear.Shade);
	for (size_t Index = 0; Index < Choice.Attributes.size(); ++Index)
	{
		Echo.attributes[Index] = static_cast<uint32>(Choice.Attributes[Index]);
	}
	Echo.skill_count = static_cast<uint32>(std::min(Choice.Skills.size(), size_t{AC_PREWORLD_CREATION_MAX_SKILLS}));
	for (uint32 Index = 0; Index < Echo.skill_count; ++Index)
	{
		Echo.skill_levels[Index] = static_cast<uint32>(Choice.Skills[Index]);
	}
}
