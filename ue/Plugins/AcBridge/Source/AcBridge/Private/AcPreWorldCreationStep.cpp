#include "AcPreWorldCreationStep.h"

/** A choice field's catalog kind, its option scope and its current value; false for a non-choice field. */
static bool PreWorldChoiceScope(const AcPreWorldCreationProposal& Proposal, EAcPreWorldCreationField Field,
	uint32& OutKind, uint32& OutHeritage, uint32& OutGender, int32& OutCurrent)
{
	OutHeritage = Proposal.heritage_key;
	OutGender = Proposal.gender_key;
	switch (Field)
	{
	case EAcPreWorldCreationField::Heritage:
		OutKind = AC_PREWORLD_CREATION_OPTION_HERITAGE;
		OutHeritage = 0u;
		OutGender = 0u;
		OutCurrent = static_cast<int32>(Proposal.heritage_key);
		return true;
	case EAcPreWorldCreationField::Gender:
		OutKind = AC_PREWORLD_CREATION_OPTION_GENDER;
		OutCurrent = static_cast<int32>(Proposal.gender_key);
		return true;
	case EAcPreWorldCreationField::Template:
		OutKind = AC_PREWORLD_CREATION_OPTION_TEMPLATE;
		OutGender = 0u;
		OutCurrent = Proposal.template_index;
		return true;
	case EAcPreWorldCreationField::StartArea:
		OutKind = AC_PREWORLD_CREATION_OPTION_START_AREA;
		OutHeritage = 0u;
		OutGender = 0u;
		OutCurrent = static_cast<int32>(Proposal.start_area);
		return true;
	case EAcPreWorldCreationField::Eyes:
		OutKind = AC_PREWORLD_CREATION_OPTION_EYES;
		OutCurrent = Proposal.eyes_index;
		return true;
	case EAcPreWorldCreationField::Nose:
		OutKind = AC_PREWORLD_CREATION_OPTION_NOSE;
		OutCurrent = Proposal.nose_index;
		return true;
	case EAcPreWorldCreationField::Mouth:
		OutKind = AC_PREWORLD_CREATION_OPTION_MOUTH;
		OutCurrent = Proposal.mouth_index;
		return true;
	case EAcPreWorldCreationField::HairColor:
		OutKind = AC_PREWORLD_CREATION_OPTION_HAIR_COLOR;
		OutCurrent = Proposal.hair_color_index;
		return true;
	case EAcPreWorldCreationField::EyeColor:
		OutKind = AC_PREWORLD_CREATION_OPTION_EYE_COLOR;
		OutCurrent = Proposal.eye_color_index;
		return true;
	case EAcPreWorldCreationField::HairStyle:
		OutKind = AC_PREWORLD_CREATION_OPTION_HAIR_STYLE;
		OutCurrent = Proposal.hair_style_index;
		return true;
	case EAcPreWorldCreationField::HeadgearStyle:
		OutKind = AC_PREWORLD_CREATION_OPTION_HEADGEAR_STYLE;
		OutCurrent = Proposal.headgear_style_index;
		return true;
	case EAcPreWorldCreationField::HeadgearColor:
		OutKind = AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR;
		OutCurrent = Proposal.headgear_color_index;
		return true;
	case EAcPreWorldCreationField::ShirtStyle:
		OutKind = AC_PREWORLD_CREATION_OPTION_SHIRT_STYLE;
		OutCurrent = Proposal.shirt_style_index;
		return true;
	case EAcPreWorldCreationField::ShirtColor:
		OutKind = AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR;
		OutCurrent = Proposal.shirt_color_index;
		return true;
	case EAcPreWorldCreationField::TrousersStyle:
		OutKind = AC_PREWORLD_CREATION_OPTION_TROUSERS_STYLE;
		OutCurrent = Proposal.trousers_style_index;
		return true;
	case EAcPreWorldCreationField::TrousersColor:
		OutKind = AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR;
		OutCurrent = Proposal.trousers_color_index;
		return true;
	case EAcPreWorldCreationField::FootwearStyle:
		OutKind = AC_PREWORLD_CREATION_OPTION_FOOTWEAR_STYLE;
		OutCurrent = Proposal.footwear_style_index;
		return true;
	case EAcPreWorldCreationField::FootwearColor:
		OutKind = AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR;
		OutCurrent = Proposal.footwear_color_index;
		return true;
	default:
		return false;
	}
}

/** Put a choice field's new value into Proposal (no headgear clears the headgear colour). */
static void SetPreWorldChoice(AcPreWorldCreationProposal& Proposal, EAcPreWorldCreationField Field, int32 Next)
{
	switch (Field)
	{
	case EAcPreWorldCreationField::Heritage:
		Proposal.heritage_key = static_cast<uint32>(Next);
		break;
	case EAcPreWorldCreationField::Gender:
		Proposal.gender_key = static_cast<uint32>(Next);
		break;
	case EAcPreWorldCreationField::Template:
		Proposal.template_index = Next;
		break;
	case EAcPreWorldCreationField::StartArea:
		Proposal.start_area = static_cast<uint32>(Next);
		break;
	case EAcPreWorldCreationField::Eyes:
		Proposal.eyes_index = Next;
		break;
	case EAcPreWorldCreationField::Nose:
		Proposal.nose_index = Next;
		break;
	case EAcPreWorldCreationField::Mouth:
		Proposal.mouth_index = Next;
		break;
	case EAcPreWorldCreationField::HairColor:
		Proposal.hair_color_index = Next;
		break;
	case EAcPreWorldCreationField::EyeColor:
		Proposal.eye_color_index = Next;
		break;
	case EAcPreWorldCreationField::HairStyle:
		Proposal.hair_style_index = Next;
		break;
	case EAcPreWorldCreationField::HeadgearStyle:
		Proposal.headgear_style_index = Next;
		if (Next == -1)
		{
			Proposal.headgear_color_index = -1;
		}
		else if (Proposal.headgear_color_index < 0)
		{
			// A headgear chosen from none takes its first colour, as retail's CharGenState_SetHeadgearStyle does
			// (#2228: left at none, the client refused the proposal and the shade had no stops to show).
			Proposal.headgear_color_index = 0;
		}
		break;
	case EAcPreWorldCreationField::HeadgearColor:
		Proposal.headgear_color_index = Next;
		break;
	case EAcPreWorldCreationField::ShirtStyle:
		Proposal.shirt_style_index = Next;
		break;
	case EAcPreWorldCreationField::ShirtColor:
		Proposal.shirt_color_index = Next;
		break;
	case EAcPreWorldCreationField::TrousersStyle:
		Proposal.trousers_style_index = Next;
		break;
	case EAcPreWorldCreationField::TrousersColor:
		Proposal.trousers_color_index = Next;
		break;
	case EAcPreWorldCreationField::FootwearStyle:
		Proposal.footwear_style_index = Next;
		break;
	case EAcPreWorldCreationField::FootwearColor:
		Proposal.footwear_color_index = Next;
		break;
	default:
		break;
	}
}

/** How many colours the style worn in a clothing colour field's slot has of its own; -1 where the catalog does not say. */
static int32 PreWorldStyleColorCount(const FAcPreWorldCreationCatalogState& Catalog,
	const AcPreWorldCreationProposal& Proposal, EAcPreWorldCreationField Field)
{
	uint32 Kind = 0u;
	int32 Style = -1;
	switch (Field)
	{
	case EAcPreWorldCreationField::HeadgearColor:
		Kind = AC_PREWORLD_CREATION_OPTION_HEADGEAR_STYLE;
		Style = Proposal.headgear_style_index;
		break;
	case EAcPreWorldCreationField::ShirtColor:
		Kind = AC_PREWORLD_CREATION_OPTION_SHIRT_STYLE;
		Style = Proposal.shirt_style_index;
		break;
	case EAcPreWorldCreationField::TrousersColor:
		Kind = AC_PREWORLD_CREATION_OPTION_TROUSERS_STYLE;
		Style = Proposal.trousers_style_index;
		break;
	case EAcPreWorldCreationField::FootwearColor:
		Kind = AC_PREWORLD_CREATION_OPTION_FOOTWEAR_STYLE;
		Style = Proposal.footwear_style_index;
		break;
	default:
		return -1;
	}
	const FAcPreWorldCreationOptionState* Worn = Catalog.Options.FindByPredicate(
		[Kind, Style, &Proposal](const FAcPreWorldCreationOptionState& Option)
		{
			return Option.Kind == Kind && static_cast<int32>(Option.NativeIndex) == Style &&
				Option.HeritageKey == Proposal.heritage_key && Option.GenderKey == Proposal.gender_key;
		});
	return Worn && (Worn->Flags & AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID) != 0u ? Worn->Value0 : -1;
}

/** A choice field's values in its scope, in catalog order (a headgear style's list starts with none, -1). */
static TArray<int32> PreWorldChoiceValues(const FAcPreWorldCreationCatalogState& Catalog,
	const AcPreWorldCreationProposal& Proposal, EAcPreWorldCreationField Field)
{
	TArray<int32> Values;
	uint32 Kind = 0u;
	uint32 Heritage = 0u;
	uint32 Gender = 0u;
	int32 Current = 0;
	if (!PreWorldChoiceScope(Proposal, Field, Kind, Heritage, Gender, Current))
	{
		return Values;
	}
	if (Field == EAcPreWorldCreationField::HeadgearStyle)
	{
		// No headgear is a choice too.
		Values.Add(-1);
	}
	for (const FAcPreWorldCreationOptionState& Option : Catalog.Options)
	{
		const bool bScopeMatches = Field == EAcPreWorldCreationField::Heritage
			? (Option.HeritageKey == Option.NativeIndex && Option.GenderKey == 0u)
			: Field == EAcPreWorldCreationField::Gender
				? (Option.HeritageKey == Proposal.heritage_key && Option.GenderKey == Option.NativeIndex)
				: (Option.HeritageKey == Heritage && Option.GenderKey == Gender);
		if (Option.Kind == Kind && bScopeMatches &&
			(Option.Flags & AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT) == 0u)
		{
			Values.Add(static_cast<int32>(Option.NativeIndex));
		}
	}
	// The gender lists every colour; a style may have fewer, and its index counts its own.
	if (const int32 Count = PreWorldStyleColorCount(Catalog, Proposal, Field); Count >= 0 && Count < Values.Num())
	{
		Values.SetNum(Count);
	}
	return Values;
}

/** One step of a choice field through its catalog options, wrapping; false when it has none. */
static bool StepPreWorldChoice(const FAcPreWorldCreationCatalogState& Catalog, AcPreWorldCreationProposal& Proposal,
	EAcPreWorldCreationField Field, int32 Direction)
{
	uint32 Kind = 0u;
	uint32 Heritage = 0u;
	uint32 Gender = 0u;
	int32 Current = 0;
	if (!PreWorldChoiceScope(Proposal, Field, Kind, Heritage, Gender, Current))
	{
		return false;
	}
	const TArray<int32> Values = PreWorldChoiceValues(Catalog, Proposal, Field);
	if (Values.IsEmpty())
	{
		return false;
	}
	int32 CurrentIndex = Values.IndexOfByKey(Current);
	if (CurrentIndex == INDEX_NONE)
	{
		CurrentIndex = 0;
	}
	const int32 NextIndex = (CurrentIndex + Direction + Values.Num()) % Values.Num();
	SetPreWorldChoice(Proposal, Field, Values[NextIndex]);
	return true;
}

/** The shade a shade field steps, or null for any other field. */
static float* PreWorldShade(AcPreWorldCreationProposal& Proposal, EAcPreWorldCreationField Field)
{
	switch (Field)
	{
	case EAcPreWorldCreationField::SkinShade:
		return &Proposal.skin_shade;
	case EAcPreWorldCreationField::HairShade:
		return &Proposal.hair_shade;
	case EAcPreWorldCreationField::HeadgearShade:
		return &Proposal.headgear_shade;
	case EAcPreWorldCreationField::ShirtShade:
		return &Proposal.shirt_shade;
	case EAcPreWorldCreationField::TrousersShade:
		return &Proposal.trousers_shade;
	case EAcPreWorldCreationField::FootwearShade:
		return &Proposal.footwear_shade;
	default:
		return nullptr;
	}
}

namespace AcPreWorldCreationStep
{
	uint32 SkillFloor(const FAcPreWorldCreationCatalogState& Catalog, uint32 HeritageKey, uint32 SkillId)
	{
		// The trained cost the client charges (AcPreWorldCreationCredits::SkillCosts' lookup): the heritage's
		// entry, else the base option.
		const FAcPreWorldCreationOptionState* Base = nullptr;
		for (const FAcPreWorldCreationOptionState& Option : Catalog.Options)
		{
			if (Option.Kind != AC_PREWORLD_CREATION_OPTION_SKILL || Option.NativeIndex != SkillId ||
				(Option.Flags & AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID) == 0u)
			{
				continue;
			}
			const bool bHeritageEntry = (Option.Flags & AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT) != 0u;
			if (bHeritageEntry && Option.HeritageKey == HeritageKey)
			{
				return Option.Value0 == 0 ? 2u : 1u;
			}
			if (!bHeritageEntry && Option.HeritageKey == 0u && Option.GenderKey == 0u && !Base)
			{
				Base = &Option;
			}
		}
		return Base && Base->Value0 == 0 ? 2u : 1u;
	}

	TArray<int32> ChoiceValues(const FAcPreWorldCreationCatalogState& Catalog,
		const AcPreWorldCreationProposal& Proposal, EAcPreWorldCreationField Field)
	{
		return PreWorldChoiceValues(Catalog, Proposal, Field);
	}

	bool IsAppearanceChoice(EAcPreWorldCreationField Field)
	{
		return Field >= EAcPreWorldCreationField::Eyes && Field <= EAcPreWorldCreationField::FootwearColor;
	}

	bool IsShade(EAcPreWorldCreationField Field)
	{
		return Field >= EAcPreWorldCreationField::SkinShade && Field <= EAcPreWorldCreationField::FootwearShade;
	}

	TOptional<AcPreWorldCreationProposal> Choose(const FAcPreWorldCreationCatalogState& Catalog,
		const AcPreWorldCreationProposal& Echo, EAcPreWorldCreationField Field, int32 Value)
	{
		if ((Field == EAcPreWorldCreationField::HeadgearColor && Echo.headgear_style_index == -1) ||
			!PreWorldChoiceValues(Catalog, Echo, Field).Contains(Value))
		{
			// Only a value the catalog offers in this field's scope; a headgear colour needs a headgear.
			return {};
		}
		AcPreWorldCreationProposal Proposal = Echo;
		SetPreWorldChoice(Proposal, Field, Value);
		if (FMemory::Memcmp(&Proposal, &Echo, sizeof(AcPreWorldCreationProposal)) == 0)
		{
			return {};
		}
		return Proposal;
	}

	TOptional<AcPreWorldCreationProposal> ChooseShade(
		const AcPreWorldCreationProposal& Echo, EAcPreWorldCreationField Field, float Shade)
	{
		AcPreWorldCreationProposal Proposal = Echo;
		float* Target = PreWorldShade(Proposal, Field);
		if (!Target || FMath::IsNaN(Shade) ||
			(Field == EAcPreWorldCreationField::HeadgearShade && Proposal.headgear_style_index == -1))
		{
			return {};
		}
		*Target = FMath::Clamp(Shade, 0.0f, 1.0f);
		if (FMemory::Memcmp(&Proposal, &Echo, sizeof(AcPreWorldCreationProposal)) == 0)
		{
			return {};
		}
		return Proposal;
	}

	TOptional<AcPreWorldCreationProposal> Step(const FAcPreWorldCreationCatalogState& Catalog,
		const AcPreWorldCreationProposal& Echo, EAcPreWorldCreationField Field, int32 Index, int32 Direction)
	{
		if (Direction == 0)
		{
			return {};
		}
		const int32 Points = Direction;
		Direction = Direction < 0 ? -1 : 1;
		AcPreWorldCreationProposal Proposal = Echo;
		if ((Field == EAcPreWorldCreationField::HeadgearColor || Field == EAcPreWorldCreationField::HeadgearShade) &&
			Proposal.headgear_style_index == -1)
		{
			// A headgear colour or shade needs a headgear.
			return {};
		}
		if (Field == EAcPreWorldCreationField::Attribute)
		{
			if (Index < 0 || Index >= 6)
			{
				return {};
			}
			Proposal.attributes[Index] = static_cast<uint32>(
				FMath::Clamp(static_cast<int32>(Proposal.attributes[Index]) + Points, 10, 100));
		}
		else if (Field == EAcPreWorldCreationField::Skill)
		{
			if (Index < 0 || Index >= static_cast<int32>(Proposal.skill_count))
			{
				return {};
			}
			// The floor holds a skill at trained; it never lifts one that is below it.
			const uint32 Minimum = FMath::Min(SkillFloor(Catalog, Proposal.heritage_key, static_cast<uint32>(Index)),
				FMath::Max<uint32>(Proposal.skill_levels[Index], 1u));
			Proposal.skill_levels[Index] = static_cast<uint32>(FMath::Clamp(
				static_cast<int32>(Proposal.skill_levels[Index]) + Direction, static_cast<int32>(Minimum), 3));
		}
		else if (float* Shade = PreWorldShade(Proposal, Field))
		{
			*Shade = FMath::Clamp(*Shade + static_cast<float>(Direction) * 0.05f, 0.0f, 1.0f);
		}
		else if (!StepPreWorldChoice(Catalog, Proposal, Field, Direction))
		{
			return {};
		}
		// Proposal started as a byte copy of Echo, so an unchanged step compares equal byte for byte.
		if (FMemory::Memcmp(&Proposal, &Echo, sizeof(AcPreWorldCreationProposal)) == 0)
		{
			return {};
		}
		return Proposal;
	}
}
