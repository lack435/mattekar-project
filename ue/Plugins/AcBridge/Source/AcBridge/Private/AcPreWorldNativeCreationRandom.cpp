#include "AcPreWorldNativeCreation.h"

#include "AcCore/AcCharacterCreation.h"
#include "AcPreWorldMatchedLook.h"
#include "Math/UnrealMathUtility.h"

#include <algorithm>

// The creator's per-page Random (re/wire/original-view-character-creation.md "Help, Random and attribute locks").

/** A uniform index below Count other than Current (any index when Current is out of range or the only one). */
static int32 RandomOtherIndex(int32 Count, int32 Current)
{
	if (Count <= 0)
	{
		return -1;
	}
	if (Count == 1 || Current < 0 || Current >= Count)
	{
		return FMath::RandHelper(Count);
	}
	const int32 Pick = FMath::RandHelper(Count - 1);
	return Pick >= Current ? Pick + 1 : Pick;
}

static int32 RandomOtherIndex(size_t Count, int32 Current)
{
	return RandomOtherIndex(static_cast<int32>(Count), Current);
}

void FAcPreWorldNativeCreation::RandomizeFace(AcCore::FCharacterCreation& InOutChoice) const
{
	const AcCore::FCreationGender* Gender = Tables.FindGender(InOutChoice.Heritage, InOutChoice.Gender);
	if (!Gender)
	{
		return;
	}
	InOutChoice.Eyes = RandomOtherIndex(Gender->Eyes.size(), InOutChoice.Eyes);
	InOutChoice.Nose = RandomOtherIndex(Gender->Noses.size(), InOutChoice.Nose);
	InOutChoice.Mouth = RandomOtherIndex(Gender->Mouths.size(), InOutChoice.Mouth);
	InOutChoice.HairColor = RandomOtherIndex(Gender->HairPaletteSetIds.size(), InOutChoice.HairColor);
	InOutChoice.EyeColor = RandomOtherIndex(Gender->EyePaletteIds.size(), InOutChoice.EyeColor);
	InOutChoice.HairStyle = RandomOtherIndex(Gender->HairStyles.size(), InOutChoice.HairStyle);
	InOutChoice.SkinShade = FMath::FRand();
	InOutChoice.HairShade = FMath::FRand();
}

void FAcPreWorldNativeCreation::RandomizeClothing(AcCore::FCharacterCreation& InOutChoice) const
{
	const AcCore::FCreationGender* Gender = Tables.FindGender(InOutChoice.Heritage, InOutChoice.Gender);
	if (!Gender)
	{
		return;
	}
	// A new style, then a colour the style's clothing table and the gender both offer, then a shade.
	const auto Roll = [&](AcCore::FCreationClothing& Clothing, const std::vector<AcCore::FCreationClothingStyle>& Styles,
		bool bOptional)
	{
		if (bOptional)
		{
			// Headgear's styles count from none (-1).
			Clothing.Style = RandomOtherIndex(Styles.size() + 1, Clothing.Style + 1) - 1;
			if (Clothing.Style == -1)
			{
				Clothing.PaletteTemplateId = 0;
				return;
			}
		}
		else
		{
			Clothing.Style = RandomOtherIndex(Styles.size(), Clothing.Style);
		}
		if (Clothing.Style < 0)
		{
			Clothing.PaletteTemplateId = 0;
			return;
		}
		const std::vector<uint32> Offered = Tables.GetClothingColors(*Gender, Styles[Clothing.Style]);
		const auto Current = std::find(Offered.begin(), Offered.end(), Clothing.PaletteTemplateId);
		const int32 Color = RandomOtherIndex(Offered.size(),
			Current == Offered.end() ? -1 : static_cast<int32>(Current - Offered.begin()));
		Clothing.PaletteTemplateId = Color < 0 ? 0u : Offered[Color];
		Clothing.Shade = FMath::FRand();
	};
	Roll(InOutChoice.Headgear, Gender->Headgear, true);
	Roll(InOutChoice.Shirt, Gender->Shirts, false);
	Roll(InOutChoice.Trousers, Gender->Trousers, false);
	Roll(InOutChoice.Footwear, Gender->Footwear, false);
}

bool FAcPreWorldNativeCreation::RandomizeProfession(AcCore::FCharacterCreation& InOutChoice) const
{
	const AcCore::FCreationHeritage* Heritage = Tables.FindHeritage(InOutChoice.Heritage);
	if (!Heritage)
	{
		return false;
	}
	const int32 Count = static_cast<int32>(Heritage->Templates.size());
	if (InOutChoice.Heritage == 12 || InOutChoice.Heritage == 13)
	{
		// The Olthoi have one profession; the template step maps it to their own.
		InOutChoice.Template = 1;
	}
	else if (Count > 1)
	{
		// Template 0 is custom: the roll is over the professions after it, never the current one.
		InOutChoice.Template = RandomOtherIndex(Count - 1, InOutChoice.Template - 1) + 1;
	}
	return AcCore::ApplyCharacterCreationTemplate(Tables, InOutChoice);
}

void FAcPreWorldNativeCreation::RandomizeSkills(AcCore::FCharacterCreation& InOutChoice) const
{
	const AcCore::FCreationHeritage* Heritage = Tables.FindHeritage(InOutChoice.Heritage);
	if (!Heritage || InOutChoice.Skills.empty())
	{
		return;
	}
	AcCore::ResetCharacterCreationSkills(Tables, InOutChoice);
	const auto Remaining = [&]
	{
		return static_cast<int64>(Heritage->SkillCredits) -
			static_cast<int64>(AcCore::GetSpentCreationSkillCredits(Tables, InOutChoice));
	};
	const auto Raise = [&](uint32 SkillId, bool bMayTrain)
	{
		const AcCore::ECreationSkill Level = InOutChoice.Skills[SkillId];
		if (Level == AcCore::ECreationSkill::Untrained && bMayTrain)
		{
			AcCore::TrySetCharacterCreationSkill(Tables, SkillId, AcCore::ECreationSkill::Trained, InOutChoice);
		}
		else if (Level == AcCore::ECreationSkill::Trained)
		{
			AcCore::TrySetCharacterCreationSkill(Tables, SkillId, AcCore::ECreationSkill::Specialized, InOutChoice);
		}
	};
	// Random picks first: an untrained skill trains on odd picks only, a trained one specializes.
	const int32 SkillSlots = static_cast<int32>(InOutChoice.Skills.size());
	for (int32 Pick = 1; Pick <= 100 && Remaining() > 0; ++Pick)
	{
		Raise(static_cast<uint32>(FMath::RandHelper(SkillSlots)), (Pick & 1) != 0);
	}
	// Then whatever credits are left go in skill order.
	for (uint32 SkillId = 0; SkillId < InOutChoice.Skills.size() && Remaining() > 0; ++SkillId)
	{
		Raise(SkillId, true);
	}
}

bool FAcPreWorldNativeCreation::RandomizePrimaryStartingArea(AcCore::FCharacterCreation& InOutChoice) const
{
	const AcCore::FCreationHeritage* Heritage = Tables.FindHeritage(InOutChoice.Heritage);
	if (!Heritage)
	{
		return false;
	}
	std::vector<uint32> Offered;
	for (int32 Id : Heritage->PrimaryStartingAreas)
	{
		if (Id >= 0 && static_cast<size_t>(Id) < Tables.CharacterGeneration.StartingAreas.size() &&
			(Rules.bAllowHeritageFourAndSanamar || Tables.CharacterGeneration.StartingAreas[Id].Name != "Sanamar"))
		{
			Offered.push_back(static_cast<uint32>(Id));
		}
	}
	if (Offered.empty())
	{
		// Retail keeps the town it had (CharGenState_RandomizeStartArea 0x5C69C0).
		return true;
	}
	InOutChoice.StartingArea = Offered[FMath::RandHelper(static_cast<int32>(Offered.size()))];
	return true;
}

bool FAcPreWorldNativeCreation::Randomize(EAcPreWorldCreationRandomScope Scope, bool bMatched)
{
	return Roll(Scope, 0, bMatched);
}

bool FAcPreWorldNativeCreation::RandomizeFirst(uint32 Heritage)
{
	const int32 HeritageCount = ClientRules.GetRandomHeritageCount(Rules.bAllowHeritageFourAndSanamar);
	const bool bDrawn = Heritage <= static_cast<uint32>(HeritageCount) && Rules.IsHeritageOffered(Heritage);
	if (!Roll(EAcPreWorldCreationRandomScope::Character, bDrawn ? Heritage : 0, true))
	{
		return false;
	}
	Choice.Headgear.Style = -1;
	AcPreWorldMatchedLook::GiveHair(Tables, Choice);
	return true;
}

uint32 FAcPreWorldNativeCreation::DrawHeritage() const
{
	const TArray<uint32> Offered = FindOfferedHeritages(
		static_cast<uint32>(ClientRules.GetRandomHeritageCount(Rules.bAllowHeritageFourAndSanamar)));
	return Offered.IsEmpty() ? 0u : Offered[FMath::RandHelper(Offered.Num())];
}

bool FAcPreWorldNativeCreation::Roll(EAcPreWorldCreationRandomScope Scope, uint32 Heritage, bool bMatched)
{
	AcCore::FCharacterCreation Next = Choice;
	bool bRolled = true;
	switch (Scope)
	{
	case EAcPreWorldCreationRandomScope::Character:
		Next.Heritage = Heritage ? Heritage : DrawHeritage();
		Next.Gender = static_cast<uint32>(FMath::RandHelper(2) + 1);
		bRolled = Refit(Next, true, true);
		if (bRolled)
		{
			RandomizeFace(Next);
			RandomizeClothing(Next);
			bRolled = RandomizeProfession(Next) && RandomizePrimaryStartingArea(Next);
		}
		break;
	case EAcPreWorldCreationRandomScope::Heritage:
		// The current profession index applies to the new heritage, and its town is one of the heritage's own.
		Next.Heritage = DrawHeritage();
		bRolled = Refit(Next, true, true) && RandomizePrimaryStartingArea(Next);
		break;
	case EAcPreWorldCreationRandomScope::Profession:
		bRolled = RandomizeProfession(Next);
		break;
	case EAcPreWorldCreationRandomScope::Skills:
		RandomizeSkills(Next);
		break;
	case EAcPreWorldCreationRandomScope::Face:
		RandomizeFace(Next);
		break;
	case EAcPreWorldCreationRandomScope::Clothing:
		RandomizeClothing(Next);
		break;
	case EAcPreWorldCreationRandomScope::Appearance:
		RandomizeFace(Next);
		RandomizeClothing(Next);
		break;
	case EAcPreWorldCreationRandomScope::Town:
		// Retail rolls the first three towns, or four with the expansion, whatever else the DAT lists.
		Next.StartingArea = static_cast<uint32>(FMath::RandHelper(FMath::Min(Rules.bAllowHeritageFourAndSanamar ? 4 : 3,
			static_cast<int32>(Tables.CharacterGeneration.StartingAreas.size()))));
		break;
	default:
		bRolled = false;
		break;
	}
	if (bMatched && bRolled && (Scope == EAcPreWorldCreationRandomScope::Character ||
		Scope == EAcPreWorldCreationRandomScope::Appearance))
	{
		AcPreWorldMatchedLook::Match(Tables, Next);
		bLookChosen = false;
	}
	Next.Name = "Preview";
	if (!bRolled || AcCore::ValidateCharacterCreation(Tables, Next, Rules) != AcCore::ECharacterCreationError::None)
	{
		return false;
	}
	Choice = std::move(Next);
	++StateGeneration;
	return true;
}
