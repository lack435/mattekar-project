// The creator's skills over its scene (#9476). UAcPreWorldScreen is declared once in the public header and implemented
// across several translation units; this one says what UAcCharacterCreateSkills shows of the draft's skills and takes its
// presses. The credits, the steps and what each skill costs are retail's page's own (AcPreWorldScreenSkills.cpp).

#include "AcPreWorldScreen.h"

#include "AcCharacterCreateStage.h"
#include "AcCharacterDomain.h"
#include "AcCharacterScreenStyle.h"
#include "AcPreWorldCreationCredits.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldSkillLines.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiListRow.h"

#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"

#define LOCTEXT_NAMESPACE "MattekarPreWorld"

using ECreateSkillSection = AcPreWorldCreationSkills::ESection;

static bool AcCreateSkillIsEverybodys(const FAcPreWorldSkillLine& Line)
{
	return Line.bLocked && !Line.bHeritageTrains;
}

static bool AcCreateSkillIsChosen(const FAcPreWorldSkillLine& Line)
{
	return Line.Level > 1u && !Line.bLocked;
}

static int32 AcCreateSkillScore(const FAcPreWorldSkillLine& Line, const AcPreWorldCreationProposal& Draft)
{
	return AcPreWorldCreationSkills::SkillScore(Line.Definition, Draft, static_cast<uint32>(Line.SkillId));
}

static FText AcCreateSkillLevel(uint32 Level)
{
	return Level >= 3u ? LOCTEXT("SkillStateSpecialized", "Specialized")
		: Level == 2u ? LOCTEXT("SkillStateTrained", "Trained") : LOCTEXT("SkillStateUntrained", "Untrained");
}

void UAcPreWorldScreen::RebuildCreateSkills()
{
	UAcCharacterCreateSkills& Page = CreateStage->GetSkills();
	const bool bSettling = Domain->IsCreationIdentityPending();
	TArray<FAcPreWorldSkillLine> Lines = AcPreWorldSkillLines::Gather(*Domain);
	const auto GroupOf = [](const FAcPreWorldSkillLine& Line)
	{
		return static_cast<int32>(AcPreWorldCreationSkills::SkillGroup(static_cast<uint32>(Line.SkillId)));
	};
	const auto PlaceOf = [this](const FAcPreWorldSkillLine& Line)
	{
		return CreationSkillLaidOut.IndexOfByPredicate(
			[&Line](const TPair<int32, int32>& Entry) { return Entry.Key == Line.SkillId; });
	};
	// What the draft comes with stands first in its group when the page opens; from then on nothing moves.
	bool bLayout = Lines.Num() != CreationSkillLaidOut.Num() || (bCreateSkillOrderUnsettled && !bSettling) ||
		Lines.ContainsByPredicate([&PlaceOf](const FAcPreWorldSkillLine& Line) { return PlaceOf(Line) == INDEX_NONE; });
	// Not under a press on one of the rows (#1928): the next tick does it then. A page that opens has none yet.
	if (bLayout && !CreationSkillLaidOut.IsEmpty() &&
		CreationSkillLayoutRebuild.DeferWhileRoutingInput(*this, [this]() { RebuildCreationControls(); }))
	{
		bLayout = false;
	}
	if (bLayout)
	{
		Lines.StableSort([&GroupOf](const FAcPreWorldSkillLine& Left, const FAcPreWorldSkillLine& Right)
		{
			const int32 LeftGroup = GroupOf(Left);
			const int32 RightGroup = GroupOf(Right);
			const uint32 LeftLevel = FMath::Max(Left.Level, 1u);
			const uint32 RightLevel = FMath::Max(Right.Level, 1u);
			return LeftGroup != RightGroup ? LeftGroup < RightGroup : LeftLevel != RightLevel ? LeftLevel > RightLevel
				: Left.Name.Compare(Right.Name, ESearchCase::IgnoreCase) < 0;
		});
		CreationSkillOrder.Reset();
		for (const FAcPreWorldSkillLine& Line : Lines)
		{
			CreationSkillOrder.Emplace(Line.SkillId, GroupOf(Line));
		}
		// The page opens at the first skill the profession or the player chose, else at its top.
		if (!Lines.IsEmpty() && (CreationSkillLaidOut.IsEmpty() || bCreateSkillOrderUnsettled))
		{
			const FAcPreWorldSkillLine* const Own = Lines.FindByPredicate(AcCreateSkillIsChosen);
			SelectedCreationSkill = Own ? Own->SkillId : Lines[0].SkillId;
			CreationSkillOpenFrames = 4;
		}
		CreationSkillLaidOut = CreationSkillOrder;
		bCreateSkillOrderUnsettled = bSettling;
	}
	else
	{
		Lines.StableSort([&PlaceOf](const FAcPreWorldSkillLine& Left, const FAcPreWorldSkillLine& Right)
		{
			return PlaceOf(Left) < PlaceOf(Right);
		});
	}
	if (!Lines.IsEmpty() && !Lines.ContainsByPredicate(
		[this](const FAcPreWorldSkillLine& Line) { return Line.SkillId == SelectedCreationSkill; }))
	{
		SelectedCreationSkill = Lines[0].SkillId;
	}

	const int32 Remaining = Domain->GetPresentedRemainingSkillCredits();
	TArray<FAcCharacterCreateSkill> Skills;
	for (const FAcPreWorldSkillLine& Line : Lines)
	{
		const TPair<bool, bool> Steps = FindCreationSkillSteps(Line.SkillId);
		FAcCharacterCreateSkill& Skill = Skills.AddDefaulted_GetRef();
		Skill.SkillId = Line.SkillId;
		Skill.Group = GroupOf(Line);
		Skill.Name = FText::FromString(Line.Name);
		Skill.Level = Line.Level;
		Skill.bChosen = AcCreateSkillIsChosen(Line);
		Skill.RaiseCost = Line.RaiseCost;
		Skill.bHasLower = Line.Level > 1u && !Line.bLocked;
		Skill.bHasRaise = Line.Level < 3u && Line.RaiseCost < AcPreWorldCreationCredits::UnavailableStepCost;
		Skill.bCanLower = Steps.Key;
		Skill.bCanRaise = Steps.Value && Line.RaiseCost <= Remaining;
	}
	int32 FocusedDirection = 0;
	const int32 FocusedSkill = FindFocusedCreationSkill(FocusedDirection);
	if (bLayout)
	{
		Page.Layout(Skills);
		for (const FAcCharacterCreateSkill& Skill : Skills)
		{
			const FAcCharacterCreateSkillRow* Row = Page.FindRow(Skill.SkillId);
			CreationSkillRows.Add(Skill.SkillId, Row->Row);
			CreationSkillLowerButtons.Add(Skill.SkillId, Row->Lower);
			CreationSkillRaiseButtons.Add(Skill.SkillId, Row->Raise);
		}
	}
	if (Page.GetList().GetParent() != CreationStepsBox)
	{
		CreationStepsBox->ClearChildren();
		CreationStepsBox->AddChildToVerticalBox(&Page.GetList());
	}
	CreationStepsBox->SetVisibility(ESlateVisibility::Visible);
	Page.Show(Skills, SelectedCreationSkill);
	const auto IsHere = [&Lines](int32 SkillId)
	{
		return Lines.ContainsByPredicate([SkillId](const FAcPreWorldSkillLine& Line) { return Line.SkillId == SkillId; });
	};
	if (FocusedSkill != INDEX_NONE && !IsHere(FocusedSkill))
	{
		// It is gone from the list; the one read about now has the keyboard.
		if (UAcUiListRow* const Row = IsHere(SelectedCreationSkill) ? CreationSkillRows.FindRef(SelectedCreationSkill).Get() : nullptr)
		{
			FocusControl(Row);
		}
	}
	else if (FocusedSkill != INDEX_NONE)
	{
		// The step that was pressed may be gone: the row's other one has the keyboard then, or the row.
		UAcUiButton* const Held = (FocusedDirection < 0 ? CreationSkillLowerButtons : CreationSkillRaiseButtons)
			.FindRef(FocusedSkill);
		UAcUiButton* const Other = (FocusedDirection < 0 ? CreationSkillRaiseButtons : CreationSkillLowerButtons)
			.FindRef(FocusedSkill);
		if (FocusedDirection != 0 && Held && (!Held->GetIsEnabled() || bLayout))
		{
			FocusControl(Held->GetIsEnabled() ? static_cast<UWidget*>(Held)
				: Other && Other->GetIsEnabled() ? static_cast<UWidget*>(Other) : CreationSkillRows.FindRef(FocusedSkill).Get());
		}
		else if (FocusedDirection == 0 && bLayout)
		{
			FocusControl(CreationSkillRows.FindRef(FocusedSkill));
		}
	}
	RefreshCreateSkillWords();
}

void UAcPreWorldScreen::RefreshCreateSkillWords()
{
	RequestLayoutSettle();
	const TArray<FAcPreWorldSkillLine> Lines = AcPreWorldSkillLines::Gather(*Domain);
	const FAcPreWorldSkillLine* Line = Lines.FindByPredicate(
		[this](const FAcPreWorldSkillLine& Each) { return Each.SkillId == SelectedCreationSkill; });
	FAcCharacterCreateSkillWords Words;
	if (!Line)
	{
		CreateStage->ShowSkill(FText(), Words);
		return;
	}
	const bool bUseless = Line->Section == ECreateSkillSection::UnuseableUntrained;
	Words.State = Line->Definition && !bUseless ? FText::Format(LOCTEXT("SkillStateScore", "{0}, {1}"),
		AcCreateSkillLevel(Line->Level), AcCreateSkillScore(*Line, Domain->GetPresentedCreation()))
		: AcCreateSkillLevel(Line->Level);
	if (Line->Definition)
	{
		Words.Description = FText::FromString(AcCharacterScreenStyle::TidyWords(Line->Definition->Description));
		Words.Formula = AcPreWorldSkillLines::Formula(*Line->Definition);
	}
	TArray<FText> Reasons;
	if (bUseless)
	{
		Reasons.Add(LOCTEXT("SkillUnusableUntrained", "You can't use this skill until it is trained."));
	}
	if (const FText Raise = AcPreWorldSkillLines::RaiseReason(*Line, Domain->GetPresentedRemainingSkillCredits());
		!Raise.IsEmpty())
	{
		Reasons.Add(Raise);
	}
	if (Line->bLocked)
	{
		Reasons.Add(AcPreWorldSkillLines::LockedReason(*Line));
	}
	Words.Reason = FText::Join(FText::FromString(TEXT(" ")), Reasons);
	const FText Gear = Domain->DescribeSkillGear(Line->SkillId);
	if (!Gear.IsEmpty())
	{
		Words.Gear = FText::Format(Line->Level > 1u ? LOCTEXT("SkillGear", "You start with {0}.")
			: LOCTEXT("SkillGearIfTrained", "Trained, you start with {0}."), Gear);
		Words.GearNote = LOCTEXT("CreateGearNote", "Your server may give other gear.");
	}
	CreateStage->ShowSkill(FText::FromString(Line->Name), Words);
}

void UAcPreWorldScreen::HandleCreateSkill(int32 SkillId, int32 Direction)
{
	SelectCreationSkill(SkillId);
	if (Direction != 0)
	{
		AdjustCreationField(EAcPreWorldCreationField::Skill, SkillId, Direction);
	}
}

void UAcPreWorldScreen::GatherCreateSkillFacts(TArray<FAcCharacterCreateFact>& OutFacts, FText* OutEverybodys) const
{
	const AcPreWorldCreationProposal& Draft = Domain->GetPresentedCreation();
	TArray<FText> Everybodys;
	uint32 Level = 0u;
	for (const FAcPreWorldSkillLine& Line : AcPreWorldSkillLines::Gather(*Domain))
	{
		if (Line.Level < 2u)
		{
			continue;
		}
		const FText Name = FText::FromString(Line.Name);
		if (OutEverybodys && AcCreateSkillIsEverybodys(Line))
		{
			Everybodys.Add(Name);
			continue;
		}
		if (Line.Level != Level)
		{
			Level = Line.Level;
			OutFacts.Add({AcCreateSkillLevel(Level), FText(), true});
		}
		OutFacts.Add({Name, Line.Definition ? FText::AsNumber(AcCreateSkillScore(Line, Draft)) : FText()});
	}
	if (OutEverybodys)
	{
		*OutEverybodys = FText::Join(LOCTEXT("CreateGearBetween", ", "), Everybodys);
	}
}

FText UAcPreWorldScreen::DescribeBestSkills() const
{
	/** As many as two lines take; one more stands in the place of the words for the rest. */
	static constexpr int32 Most = 8;
	const TArray<FAcPreWorldSkillLine> Lines = AcPreWorldSkillLines::Gather(*Domain);
	TArray<FText> Names;
	// Those specialized in, else those trained in.
	for (uint32 Level = 3u; Level >= 2u && Names.IsEmpty(); --Level)
	{
		for (const FAcPreWorldSkillLine& Line : Lines)
		{
			if (Line.Level == Level && !AcCreateSkillIsEverybodys(Line))
			{
				// A name stays on one line, with its dot.
				Names.Add(FText::FromString(Line.Name.Replace(TEXT(" "), TEXT("\u00A0"))));
			}
		}
	}
	if (Names.Num() > Most)
	{
		const int32 Rest = Names.Num() - (Most - 1);
		Names.SetNum(Most - 1);
		Names.Add(FText::Format(LOCTEXT("CreateMoreSkills", "and\u00A0{0}\u00A0more"), Rest));
	}
	return FText::Join(FText::FromString(TEXT("\u00A0\u00B7 ")), Names);
}

FString UAcPreWorldScreen::DescribeCreateSkills() const
{
	TArray<FString> Parts;
	Parts.Add(FString::Printf(TEXT("credits=%d"), Domain->GetPresentedRemainingSkillCredits()));
	Parts.Add(FString::Printf(TEXT("selected=%d"), SelectedCreationSkill));
	for (const FAcPreWorldSkillLine& Line : AcPreWorldSkillLines::Gather(*Domain))
	{
		const UAcUiButton* Lower = CreationSkillLowerButtons.FindRef(Line.SkillId);
		const UAcUiButton* Raise = CreationSkillRaiseButtons.FindRef(Line.SkillId);
		Parts.Add(FString::Printf(TEXT("%d:\"%s\":%s:score=%d:lower=%s:raise=%d%s"), Line.SkillId, *Line.Name,
			*AcCreateSkillLevel(Line.Level).ToString(), AcCreateSkillScore(Line, Domain->GetPresentedCreation()),
			Lower && Lower->GetIsEnabled() ? TEXT("(on)") : TEXT("(off)"), Line.RaiseCost,
			Raise && Raise->GetIsEnabled() ? TEXT("(on)") : TEXT("(off)")));
	}
	return FString::Join(Parts, TEXT(" "));
}

#undef LOCTEXT_NAMESPACE
