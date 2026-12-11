// Per-tab content builders for UAcCharacterSheetWidget: the Attributes, Skills, Augmentations and Titles
// tabs. The Attributes tab's header and the stat footer are in AcCharacterSheetHeader.cpp; the Property
// tab's builder lives with the housing actions (AcCharacterSheetHousing.cpp); the shared row, section, state
// and footer helpers are in AcCharacterSheetContent.cpp. Shared helpers live in AcCharacterSheetInternal.h.

#include "AcCharacterSheet.h"
#include "AcCharacterSheetInternal.h"
#include "AcTooltipWidget.h"
#include "AcTextStyle.h"

#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static FName AcquiredAugmentationSection(const FString& Category)
{
	return FName(*FString::Printf(
		TEXT("Augmentations.Acquired.%s"),
		Category.IsEmpty() ? TEXT("Other") : *Category));
}

static bool CharacterNameLess(const FString& Left, int32 LeftId,
	const FString& Right, int32 RightId)
{
	const int32 Compared = Left.Compare(Right, ESearchCase::IgnoreCase);
	return Compared == 0 ? LeftId < RightId : Compared < 0;
}

/** Where retail's Attributes page lists an attribute: Strength, Endurance, Coordination, Quickness, Focus, Self. */
static int32 RetailAttributeOrder(int32 AttributeId)
{
	switch (AttributeId)
	{
	case 1: return 0; // Strength
	case 2: return 1; // Endurance
	case 4: return 2; // Coordination
	case 3: return 3; // Quickness
	case 5: return 4; // Focus
	case 6: return 5; // Self
	default: return 6 + AttributeId;
	}
}

void UAcCharacterSheetWidget::BuildAttributes()
{
	// One list, as retail's: the six attributes, then the vitals a little apart. They never change in number,
	// so there is nothing to collapse.
	TArray<FAcCharacterStatValue> Primaries = Model->GetPrimaries();
	Primaries.StableSort([](const FAcCharacterStatValue& Left, const FAcCharacterStatValue& Right)
	{
		return RetailAttributeOrder(Left.Id) < RetailAttributeOrder(Right.Id);
	});
	for (const FAcCharacterStatValue& Value : Primaries)
	{
		AddStatRow(Content, Value);
	}
	bool bFirstVital = true;
	for (const FAcCharacterStatValue& Value : Model->GetVitals())
	{
		AddStatRow(Content, Value, bFirstVital && Primaries.Num() > 0 ? 10.0f : 0.0f);
		bFirstVital = false;
	}
}

void UAcCharacterSheetWidget::BuildSkills()
{
	TArray<FAcCharacterSkillValue> Skills = Model->GetSkills();
	// A skill the client's skill table no longer has (the retired weapon skills, Awareness, Arms and Armor Repair, ...)
	// is not listed, as retail's own page leaves it out (AcRetailCharacterPages.cpp).
	Skills.RemoveAll([](const FAcCharacterSkillValue& Skill)
	{
		return (Skill.Flags & AC_CHARACTER_RECORD_UNAVAILABLE) != 0;
	});
	bool bExplicitOrder = Skills.Num() > 0;
	TSet<int32> Orders;
	for (const FAcCharacterSkillValue& Skill : Skills)
	{
		if (Skill.DisplayOrder <= 0 || Orders.Contains(Skill.DisplayOrder))
		{
			bExplicitOrder = false;
			break;
		}
		Orders.Add(Skill.DisplayOrder);
	}
	Skills.Sort([bExplicitOrder](
		const FAcCharacterSkillValue& Left,
		const FAcCharacterSkillValue& Right)
	{
		if (bExplicitOrder && Left.DisplayOrder != Right.DisplayOrder)
		{
			return Left.DisplayOrder < Right.DisplayOrder;
		}
		return CharacterNameLess(
			Left.Name, Left.Id, Right.Name, Right.Id);
	});

	// Retail's four headings over one list, none collapsing (#7636: "drop the collapsable headers"), every one shown
	// even when it has no skills, as retail's page shows them. #2418: every skill keeps its row and place; a search
	// hides those it leaves out, and a heading with none of its skills left.
	int32 TotalMatches = 0;
	bool bFirstHeading = true;
	auto BuildGroup = [&](const TCHAR* Key, const FText& Label, EAcCharacterAdvancementClass Class)
	{
		int32 Matches = 0;
		for (const FAcCharacterSkillValue& Skill : Skills)
		{
			Matches += Skill.AdvancementClass == Class && SkillMatchesSearch(Skill) ? 1 : 0;
		}
		TotalMatches += Matches;
		UTextBlock* Heading = PlacePageText(FName(*FString::Printf(TEXT("CharacterSkillHeading%s"), Key)), Label, 12,
			AcTextStyle::Accent(), FMargin(0.0f, bFirstHeading ? 2.0f : 12.0f, 0.0f, 3.0f));
		bFirstHeading = false;
		const ESlateVisibility HeadingVisibility = SkillSearchText.IsEmpty() || Matches > 0
			? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
		if (Heading->GetVisibility() != HeadingVisibility)
		{
			Heading->SetVisibility(HeadingVisibility);
		}
		for (const FAcCharacterSkillValue& Skill : Skills)
		{
			if (Skill.AdvancementClass == Class)
			{
				AddSkillRow(Content, Skill, SkillMatchesSearch(Skill));
			}
		}
	};
	BuildGroup(TEXT("Specialized"), NSLOCTEXT("MattekarCharacter", "SkillsSpecialized", "Specialized"),
		EAcCharacterAdvancementClass::Specialized);
	BuildGroup(TEXT("Trained"), NSLOCTEXT("MattekarCharacter", "SkillsTrained", "Trained"),
		EAcCharacterAdvancementClass::Trained);
	BuildGroup(TEXT("UsableUntrained"), NSLOCTEXT("MattekarCharacter", "SkillsUsableUntrained", "Usable untrained"),
		EAcCharacterAdvancementClass::Untrained);
	BuildGroup(TEXT("UnusableUntrained"), NSLOCTEXT("MattekarCharacter", "SkillsUnusableUntrained", "Unusable untrained"),
		EAcCharacterAdvancementClass::Unavailable);
	if (!SkillSearchText.IsEmpty() && TotalMatches == 0)
	{
		// The state says so and offers the way out.
		ShowState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarCharacter", "NoSkillsMatch", "No skills match"),
			FText::GetEmpty(), NSLOCTEXT("MattekarCharacter", "ClearSearch", "Clear search"));
	}
}

void UAcCharacterSheetWidget::BuildAugmentations()
{
	TArray<FAcCharacterAugmentationValue> Values = Model->GetAugmentations();
	Values.Sort([](
		const FAcCharacterAugmentationValue& Left,
		const FAcCharacterAugmentationValue& Right)
	{
		if (Left.bAcquired != Right.bAcquired)
		{
			return Left.bAcquired;
		}
		const int32 CategoryCompared =
			Left.Category.Compare(Right.Category, ESearchCase::IgnoreCase);
		if (CategoryCompared != 0)
		{
			return CategoryCompared < 0;
		}
		return CharacterNameLess(
			Left.Name, Left.CatalogId, Right.Name, Right.CatalogId);
	});

	TMap<FString, TArray<const FAcCharacterAugmentationValue*>> Acquired;
	TArray<const FAcCharacterAugmentationValue*> NotAcquired;
	for (const FAcCharacterAugmentationValue& Value : Values)
	{
		if (Value.bAcquired)
		{
			Acquired.FindOrAdd(
				Value.Category.IsEmpty() ? TEXT("Other") : Value.Category).Add(&Value);
		}
		else
		{
			NotAcquired.Add(&Value);
		}
	}
	TArray<FString> Categories;
	Acquired.GetKeys(Categories);
	Categories.Sort([](const FString& Left, const FString& Right)
	{
		return Left.Compare(Right, ESearchCase::IgnoreCase) < 0;
	});
	for (const FString& Category : Categories)
	{
		const FName Section = AcquiredAugmentationSection(Category);
		const TArray<const FAcCharacterAugmentationValue*>& Group =
			Acquired.FindChecked(Category);
		// The category as the catalogue names it (a runtime name: never recased).
		if (UVerticalBox* Rows = AddSection(Content, Section, FText::FromString(Category), Group.Num()))
		{
			for (const FAcCharacterAugmentationValue* Value : Group)
			{
				AddAugmentationRow(Rows, *Value);
			}
		}
	}
	if (UVerticalBox* Rows = AddSection(
		Content, AcCharacterSheetPrivate::SectionAugNotAcquired,
		NSLOCTEXT("MattekarCharacter", "SectionNotAcquired", "Not acquired"), NotAcquired.Num()))
	{
		for (const FAcCharacterAugmentationValue* Value : NotAcquired)
		{
			AddAugmentationRow(Rows, *Value);
		}
	}
}

void UAcCharacterSheetWidget::BuildTitles()
{
	if (TitleModel == nullptr)
	{
		return;
	}
	// #2418: the page's text blocks and rows are kept and placed again; the search hides the rows it leaves out.
	if (!TitleModel->HasStaticCatalog())
	{
		PlacePageText(TEXT("CharacterTitlesNamesMissing"), NSLOCTEXT("MattekarCharacter", "TitleNamesMissing",
			"Title names couldn't be loaded, so titles show by number."), 11, AcTextStyle::Warning(),
			FMargin(0.0f, 0.0f, 0.0f, 8.0f))->SetAutoWrapText(true);
	}
	TArray<FAcTitleValue> Values = TitleModel->GetTitles();
	if (Values.IsEmpty())
	{
		ShowState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarCharacter", "NoTitles", "No titles yet"),
			NSLOCTEXT("MattekarCharacter", "NoTitlesDetail", "Titles you earn appear here."));
		return;
	}
	// The headings as AcCharacterSheetPrivate::AddHeading makes them.
	PlacePageText(TEXT("CharacterTitlesCurrentHeading"),
		NSLOCTEXT("MattekarCharacter", "CurrentTitleHeading", "Current title"), 12, AcTextStyle::Accent(),
		FMargin(0.0f, 0.0f, 0.0f, 4.0f));
	const FString CurrentName = TitleModel->GetCurrentTitleName();
	PlacePageText(TEXT("CharacterTitlesCurrent"),
		CurrentName.IsEmpty() ? NSLOCTEXT("MattekarCharacter", "NoTitle", "No title") : FText::FromString(CurrentName),
		16, AcTextStyle::Info(), FMargin(0.0f, 3.0f, 0.0f, 4.0f));
	int32 MatchCount = 0;
	for (const FAcTitleValue& Value : Values)
	{
		MatchCount += TitleMatchesSearch(Value) ? 1 : 0;
	}
	PlacePageText(TEXT("CharacterTitlesEarnedHeading"),
		FText::Format(NSLOCTEXT("MattekarCharacter", "EarnedTitlesHeading", "Earned titles ({0})"),
			FText::AsNumber(MatchCount)), 12, AcTextStyle::Accent(), FMargin(0.0f, 14.0f, 0.0f, 4.0f));
	for (const FAcTitleValue& Value : Values)
	{
		AddRow(Content, EAcCharacterSheetRowKind::Title, Value.Id,
			FText::FromString(Value.Name),
			FText::GetEmpty(),
			Value.bCurrent ? NSLOCTEXT("MattekarCharacter", "TitleCurrent", "Current") : FText::GetEmpty(),
			Value.bCurrent ? EAcUiTone::Positive : EAcUiTone::Normal, false, TitleMatchesSearch(Value));
	}
	if (MatchCount == 0)
	{
		// After the hidden rows, so clearing the search takes only the state out.
		ShowState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarCharacter", "NoTitlesMatch", "No titles match"),
			FText::GetEmpty(), NSLOCTEXT("MattekarCharacter", "ClearSearch", "Clear search"));
	}
}
