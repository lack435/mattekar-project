#include "AcPreWorldSkillLines.h"

#include "AcCharacterDomain.h"
#include "AcPreWorldCreationCredits.h"
#include "AcPreWorldCreationStep.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"

using AcPreWorldCreationSkills::ESection;

/** A formula attribute's name (the formula's selector: 1 Strength ... 6 Self), empty for none. */
static FText PreWorldSkillAttributeName(uint32 Selector)
{
	switch (Selector)
	{
	case 1: return NSLOCTEXT("MattekarPreWorld", "SkillStrength", "Strength");
	case 2: return NSLOCTEXT("MattekarPreWorld", "SkillEndurance", "Endurance");
	case 3: return NSLOCTEXT("MattekarPreWorld", "SkillQuickness", "Quickness");
	case 4: return NSLOCTEXT("MattekarPreWorld", "SkillCoordination", "Coordination");
	case 5: return NSLOCTEXT("MattekarPreWorld", "SkillFocus", "Focus");
	case 6: return NSLOCTEXT("MattekarPreWorld", "SkillSelf", "Self");
	default: return FText::GetEmpty();
	}
}

FText AcPreWorldSkillLines::Formula(const FAcCharacterCatalogEntry& Definition)
{
	TArray<FString> Terms;
	for (const TPair<uint32, uint32>& Term : {TPair<uint32, uint32>(Definition.FormulaX, Definition.Attribute1),
		TPair<uint32, uint32>(Definition.FormulaY, Definition.Attribute2)})
	{
		const FText Name = PreWorldSkillAttributeName(Term.Value);
		if (Term.Key == 0u || Name.IsEmpty())
		{
			continue;
		}
		Terms.Add(Term.Key == 1u ? Name.ToString() : FString::Printf(TEXT("%u x %s"), Term.Key, *Name.ToString()));
	}
	if (Definition.FormulaW != 0u)
	{
		Terms.Add(FString::FromInt(static_cast<int32>(Definition.FormulaW)));
	}
	if (Terms.IsEmpty() || Definition.FormulaDivisor == 0u)
	{
		return FText::GetEmpty();
	}
	FString Sum = FString::Join(Terms, TEXT(" + "));
	if (Definition.FormulaDivisor != 1u)
	{
		Sum = (Terms.Num() > 1 ? FString::Printf(TEXT("(%s)"), *Sum) : Sum) +
			FString::Printf(TEXT(" / %u"), Definition.FormulaDivisor);
	}
	return FText::FromString(Sum);
}

TArray<FAcPreWorldSkillLine> AcPreWorldSkillLines::Gather(const UAcPreWorldDomain& Domain)
{
	TArray<FAcPreWorldSkillLine> Lines;
	const UAcPreWorldModel* Model = Domain.GetModel();
	if (!Model || !Model->HasCreationCatalog() || !Model->HasCreationState())
	{
		return Lines;
	}
	const FAcPreWorldCreationCatalogState& Catalog = Model->GetCreationCatalog();
	const AcPreWorldCreationProposal& Draft = Domain.GetPresentedCreation();
	const uint32 Count = FMath::Min<uint32>(Draft.skill_count, AC_PREWORLD_CREATION_MAX_SKILLS);
	for (const FAcPreWorldCreationOptionState& Option : Catalog.Options)
	{
		if (Option.Kind != AC_PREWORLD_CREATION_OPTION_SKILL ||
			(Option.Flags & AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT) != 0u || Option.NativeIndex >= Count ||
			Lines.ContainsByPredicate([&Option](const FAcPreWorldSkillLine& Line)
			{
				return Line.SkillId == static_cast<int32>(Option.NativeIndex);
			}))
		{
			continue;
		}
		FAcPreWorldSkillLine Line;
		Line.SkillId = static_cast<int32>(Option.NativeIndex);
		Line.Level = FMath::Min<uint32>(Draft.skill_levels[Option.NativeIndex], 3u);
		Line.Definition = Domain.FindSkillDefinition(Option.NativeIndex);
		Line.Name = !Option.Label.IsEmpty() ? Option.Label
			: Line.Definition ? Line.Definition->Name : FString::Printf(TEXT("Skill %u"), Option.NativeIndex);
		Line.Section = AcPreWorldCreationSkills::SkillSection(Line.Level,
			Line.Definition ? Line.Definition->MinimumLevel : 0u);
		if (Line.Section == ESection::Hidden)
		{
			continue;
		}
		const AcPreWorldCreationCredits::FSkillCosts Costs =
			AcPreWorldCreationCredits::SkillCosts(Catalog, Draft.heritage_key, Option.NativeIndex);
		const uint32 Floor = AcPreWorldCreationStep::SkillFloor(Catalog, Draft.heritage_key, Option.NativeIndex);
		Line.bLocked = Floor >= 2u && Line.Level == Floor;
		Line.bHeritageTrains = Line.bLocked && Catalog.Options.ContainsByPredicate(
			[&Option, &Draft](const FAcPreWorldCreationOptionState& Entry)
			{
				return Entry.Kind == AC_PREWORLD_CREATION_OPTION_SKILL && Entry.NativeIndex == Option.NativeIndex &&
					Entry.HeritageKey == Draft.heritage_key &&
					(Entry.Flags & AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT) != 0u;
			});
		Line.LowerRefund = Line.Level > Floor
			? -AcPreWorldCreationCredits::SkillStepCost(Costs, Line.Level, Line.Level - 1u) : 0;
		Line.RaiseCost = Line.Level < 3u ? AcPreWorldCreationCredits::SkillStepCost(Costs, Line.Level, Line.Level + 1u)
			: 0;
		Lines.Add(MoveTemp(Line));
	}
	Lines.Sort([](const FAcPreWorldSkillLine& Left, const FAcPreWorldSkillLine& Right)
	{
		if (Left.Section != Right.Section)
		{
			return Left.Section < Right.Section;
		}
		const int32 ByName = Left.Name.Compare(Right.Name, ESearchCase::IgnoreCase);
		return ByName != 0 ? ByName < 0 : Left.SkillId < Right.SkillId;
	});
	return Lines;
}

FText AcPreWorldSkillLines::RaiseReason(const FAcPreWorldSkillLine& Line, int32 Remaining)
{
	if (Line.Level >= 3u)
	{
		return FText::GetEmpty();
	}
	if (Line.RaiseCost >= AcPreWorldCreationCredits::UnavailableStepCost)
	{
		return Line.Level == 1u
			? NSLOCTEXT("MattekarPreWorld", "SkillCannotTrain", "This skill can't be trained.")
			: NSLOCTEXT("MattekarPreWorld", "SkillCannotSpecialize", "This skill can't be specialized.");
	}
	return Line.RaiseCost > Remaining
		? NSLOCTEXT("MattekarPreWorld", "SkillNotEnoughCredits", "Not enough credits.") : FText::GetEmpty();
}

FText AcPreWorldSkillLines::LockedReason(const FAcPreWorldSkillLine& Line)
{
	return Line.bHeritageTrains
		? NSLOCTEXT("MattekarPreWorld", "SkillHeritageTrains", "Your heritage trains this skill.")
		: NSLOCTEXT("MattekarPreWorld", "SkillFreeTraining", "Training this skill is free, so it stays trained.");
}
