#include "AcCharacterCreateSkills.h"

#include "AcCharacterCreateSkillMarks.h"
#include "AcCharacterScreenStyle.h"
#include "AcPreWorldCreationSkills.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiKitTypes.h"

#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

#define LOCTEXT_NAMESPACE "MattekarPreWorld"

using EAcSkillTone = AcTextStyle::EAcPaletteRole;

static constexpr int32 SkillNameSize = 16;
static constexpr int32 SkillStateSize = 14;
static constexpr int32 SkillButtonLabelSize = 14;
/** Before the player's Text Scale: the level's word, a button, and the least a name needs beside all of it. */
static constexpr float SkillStateWidth = 100.0f;
static constexpr float SkillButtonWidth = 42.0f;
static constexpr float SkillButtonHeight = 28.0f;
static constexpr float SkillNameRoom = 168.0f;
static constexpr float SkillMarksRoom = 52.0f;
static constexpr float SkillRowGap = 5.0f;

/** The words' lines, in order. */
enum EAcCreateSkillWord : int32
{
	SkillWordState,
	SkillWordDescription,
	SkillWordFormula,
	SkillWordReason,
	SkillWordGear,
	SkillWordGearNote,
	SkillWordCount,
};

static FText CreateSkillGroupTitle(int32 Group)
{
	using AcPreWorldCreationSkills::EGroup;
	switch (static_cast<EGroup>(Group))
	{
	case EGroup::Weapons: return LOCTEXT("SkillGroupWeapons", "Weapons");
	case EGroup::Defense: return LOCTEXT("SkillGroupDefense", "Defense");
	case EGroup::Magic: return LOCTEXT("SkillGroupMagic", "Magic");
	case EGroup::Crafts: return LOCTEXT("SkillGroupCrafts", "Crafts");
	default: return LOCTEXT("SkillGroupEveryday", "Everyday");
	}
}

static void CreateSkillShown(UWidget& Widget, bool bShown)
{
	const ESlateVisibility Wanted = bShown ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
	if (Widget.GetVisibility() != Wanted)
	{
		Widget.SetVisibility(Wanted);
	}
}

void UAcCharacterCreateSkills::Build(UWidgetTree& InTree)
{
	Tree = &InTree;
	List = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("CreationSkillGroups"));
	AddGroups();
}

UWidget& UAcCharacterCreateSkills::GetList() const
{
	return *List;
}

void UAcCharacterCreateSkills::AddGroups()
{
	for (int32 Group = 0; Group < static_cast<int32>(AcPreWorldCreationSkills::EGroup::Count); ++Group)
	{
		const FString Name = FString::Printf(TEXT("CreationSkillGroup%d"), Group);
		UVerticalBox* Box = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), FName(Name));
		UTextBlock* Note = nullptr;
		Box->AddChildToVerticalBox(AcCharacterScreenStyle::MakeHeading(*Tree, FName(Name + TEXT("Heading")),
			CreateSkillGroupTitle(Group), Note))->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 4.0f));
		UTextBlock* Title = CastChecked<UTextBlock>(Note->GetParent()->GetChildAt(0));
		AcTextStyle::RegisterText(Title, AcTextStyle::EAcTextRole::WindowTitle, AcTextStyle::EAcTextSurface::Shell,
			AcCharacterScreenStyle::RowNameSize);
		UVerticalBox* Under = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), FName(Name + TEXT("Rows")));
		Box->AddChildToVerticalBox(Under);
		List->AddChildToVerticalBox(Box)->SetPadding(
			FMargin(0.0f, Group > 0 ? AcCharacterScreenStyle::GroupGap : 0.0f, 0.0f, 0.0f));
		Groups.Add(Box);
		GroupRows.Add(Under);
		GroupNotes.Add(Note);
	}
}

void UAcCharacterCreateSkills::BuildWords(UVerticalBox& Column)
{
	static const TCHAR* const Names[SkillWordCount] = {TEXT("State"), TEXT("Description"), TEXT("Formula"), TEXT("Reason"),
		TEXT("Gear"), TEXT("GearNote")};
	static constexpr EAcSkillTone Tones[SkillWordCount] = {EAcSkillTone::Accent, EAcSkillTone::Text, EAcSkillTone::TextMuted,
		EAcSkillTone::Warning, EAcSkillTone::Text, EAcSkillTone::TextMuted};
	for (int32 Line = 0; Line < SkillWordCount; ++Line)
	{
		const bool bNote = Line == SkillWordGearNote;
		UTextBlock* Text = AcTextStyle::MakeText(Tree, FName(FString(TEXT("CreationSkillWords")) + Names[Line]), FText(),
			bNote ? AcTextStyle::EAcTextRole::Caption : AcTextStyle::EAcTextRole::Body,
			bNote ? AcCharacterScreenStyle::CaptionSize : AcCharacterScreenStyle::BodySize);
		Text->SetAutoWrapText(true);
		AcTextStyle::RegisterTextColor(Text, Tones[Line]);
		Column.AddChildToVerticalBox(Text)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, AcCharacterScreenStyle::RowGap));
		WordLines.Add(Text);
	}
}

void UAcCharacterCreateSkills::ShowWords(const FAcCharacterCreateSkillWords& Words)
{
	const FText* const Lines[SkillWordCount] = {
		&Words.State, &Words.Description, &Words.Formula, &Words.Reason, &Words.Gear, &Words.GearNote};
	for (int32 Line = 0; Line < SkillWordCount; ++Line)
	{
		if (!WordLines[Line]->GetText().EqualTo(*Lines[Line]))
		{
			WordLines[Line]->SetText(*Lines[Line]);
		}
		CreateSkillShown(*WordLines[Line], !Lines[Line]->IsEmpty());
	}
}

UAcUiButton* UAcCharacterCreateSkills::AddButton(const FString& Name, int32 SkillId, int32 Direction, USizeBox*& OutBox)
{
	UAcUiButton* Button = Tree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), FName(Name));
	Button->SetShellFocusable(true);
	Button->SetRole(EAcUiButtonRole::Compact);
	// What a step costs is up to three characters wide.
	Button->SetSkinPlated(true);
	Button->SetLabelSize(SkillButtonLabelSize);
	Button->SetLabel(FText::FromString(TEXT("-")));
	FAcUiPayload Payload;
	Payload.Key = TEXT("CreationSkill");
	Payload.Id = SkillId;
	Payload.Aux = Direction;
	Button->SetPayload(Payload);
	Button->OnPayloadClicked().AddUObject(this, &UAcCharacterCreateSkills::HandleButton);
	OutBox = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(Name + TEXT("Box")));
	OutBox->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	OutBox->SetContent(Button);
	return Button;
}

FAcCharacterCreateSkillRow& UAcCharacterCreateSkills::FindOrAddRow(int32 SkillId)
{
	if (FAcCharacterCreateSkillRow* Known = Rows.Find(SkillId))
	{
		return *Known;
	}
	const FString Stem = FString::Printf(TEXT("CreationSkill%d"), SkillId);
	FAcCharacterCreateSkillRow Row;
	Row.Box = Tree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), FName(Stem + TEXT("Row")));
	// The plate, which a click selects; its words and buttons lie over it.
	Row.Row = Tree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(), FName(Stem));
	Row.Row->SetQuiet(true);
	Row.Row->SetShellFocusable(true);
	FAcUiPayload Payload;
	Payload.Key = TEXT("CreationSkill");
	Payload.Id = SkillId;
	Row.Row->SetPayload(Payload);
	Row.Row->OnPayloadClicked().AddUObject(this, &UAcCharacterCreateSkills::HandleRow);
	UOverlaySlot* Plate = Row.Box->AddChildToOverlay(Row.Row);
	Plate->SetHorizontalAlignment(HAlign_Fill);
	Plate->SetVerticalAlignment(VAlign_Fill);

	UHorizontalBox* Line = Tree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), FName(Stem + TEXT("Line")));
	Line->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	UOverlaySlot* LineSlot = Row.Box->AddChildToOverlay(Line);
	LineSlot->SetHorizontalAlignment(HAlign_Fill);
	LineSlot->SetVerticalAlignment(VAlign_Center);
	LineSlot->SetPadding(FMargin(AcCharacterScreenStyle::RowInset, 4.0f, 2.0f, 4.0f));
	const auto AddPart = [Line](UWidget& Part, float Gap) -> UHorizontalBoxSlot&
	{
		UHorizontalBoxSlot* PartSlot = Line->AddChildToHorizontalBox(&Part);
		PartSlot->SetVerticalAlignment(VAlign_Center);
		PartSlot->SetPadding(FMargin(Gap, 0.0f, 0.0f, 0.0f));
		return *PartSlot;
	};
	const auto MakeState = [this, &Stem](const TCHAR* Suffix)
	{
		UTextBlock* State = AcTextStyle::MakeText(
			Tree, FName(Stem + Suffix), FText(), AcTextStyle::EAcTextRole::Body, SkillStateSize);
		State->SetVisibility(ESlateVisibility::HitTestInvisible);
		return State;
	};
	UVerticalBox* Words = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), FName(Stem + TEXT("Words")));
	Words->SetVisibility(ESlateVisibility::HitTestInvisible);
	Row.Name = AcTextStyle::MakeText(
		Tree, FName(Stem + TEXT("Name")), FText(), AcTextStyle::EAcTextRole::Body, SkillNameSize);
	Row.Name->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
	Words->AddChildToVerticalBox(Row.Name);
	Row.StateUnder = MakeState(TEXT("StateUnder"));
	Words->AddChildToVerticalBox(Row.StateUnder);
	AddPart(*Words, 0.0f).SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	Row.Marks = Tree->ConstructWidget<UAcCharacterCreateSkillMarks>(
		UAcCharacterCreateSkillMarks::StaticClass(), FName(Stem + TEXT("Marks")));
	Row.Marks->SetVisibility(ESlateVisibility::HitTestInvisible);
	AddPart(*Row.Marks, SkillRowGap * 2.0f);
	Row.StateBeside = MakeState(TEXT("State"));
	Row.StateBox = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(Stem + TEXT("StateBox")));
	Row.StateBox->SetContent(Row.StateBeside);
	AddPart(*Row.StateBox, SkillRowGap * 2.0f);
	USizeBox* LowerBox = nullptr;
	Row.Lower = AddButton(Stem + TEXT("Lower"), SkillId, -1, LowerBox);
	Row.LowerBox = LowerBox;
	AddPart(*LowerBox, SkillRowGap * 4.0f);
	USizeBox* RaiseBox = nullptr;
	Row.Raise = AddButton(Stem + TEXT("Raise"), SkillId, 1, RaiseBox);
	Row.RaiseBox = RaiseBox;
	AddPart(*RaiseBox, SkillRowGap);
	FitRow(Row);
	return Rows.Add(SkillId, MoveTemp(Row));
}

void UAcCharacterCreateSkills::Layout(TConstArrayView<FAcCharacterCreateSkill> Skills)
{
	for (UVerticalBox* Under : GroupRows)
	{
		Under->ClearChildren();
	}
	for (const FAcCharacterCreateSkill& Skill : Skills)
	{
		GroupRows[Skill.Group]->AddChildToVerticalBox(FindOrAddRow(Skill.SkillId).Box);
	}
	for (int32 Group = 0; Group < Groups.Num(); ++Group)
	{
		Groups[Group]->SetVisibility(GroupRows[Group]->GetChildrenCount() > 0
			? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	}
}

void UAcCharacterCreateSkills::Show(TConstArrayView<FAcCharacterCreateSkill> Skills, int32 Selected)
{
	TArray<int32> Chosen;
	Chosen.Init(0, Groups.Num());
	for (const FAcCharacterCreateSkill& Skill : Skills)
	{
		FAcCharacterCreateSkillRow* Row = Rows.Find(Skill.SkillId);
		if (!Row)
		{
			continue;
		}
		Chosen[Skill.Group] += Skill.bChosen ? 1 : 0;
		Row->Name->SetText(Skill.Name);
		AcTextStyle::RegisterTextColor(Row->Name, Skill.Level > 1u ? EAcSkillTone::Text : EAcSkillTone::TextMuted);
		Row->Marks->SetLevel(Skill.Level);
		const FText State = Skill.Level >= 3u ? LOCTEXT("SkillStateSpecialized", "Specialized")
			: Skill.Level == 2u ? LOCTEXT("SkillStateTrained", "Trained") : LOCTEXT("SkillStateUntrained", "Untrained");
		for (UTextBlock* Text : {Row->StateBeside.Get(), Row->StateUnder.Get()})
		{
			Text->SetText(State);
			AcTextStyle::RegisterTextColor(Text, Skill.Level >= 3u ? EAcSkillTone::Accent
				: Skill.Level == 2u ? EAcSkillTone::Text : EAcSkillTone::TextMuted);
		}
		Row->Raise->SetLabel(FText::FromString(FString::Printf(TEXT("+%d"), Skill.RaiseCost)));
		// Each says what it does: "Train Axe", "Unspecialize Axe" (its tooltip too).
		Row->Lower->SetAccessibleLabel(FText::Format(Skill.Level >= 3u
			? NSLOCTEXT("MattekarPreWorld", "SkillUnspecialize", "Unspecialize {0}")
			: NSLOCTEXT("MattekarPreWorld", "SkillUntrain", "Untrain {0}"), Skill.Name));
		Row->Raise->SetAccessibleLabel(FText::Format(Skill.Level >= 2u
			? NSLOCTEXT("MattekarPreWorld", "SkillSpecialize", "Specialize {0}")
			: NSLOCTEXT("MattekarPreWorld", "SkillTrain", "Train {0}"), Skill.Name));
		const auto ShowButton = [](UAcUiButton& Button, bool bExists, bool bCan)
		{
			Button.SetIsEnabled(bExists && bCan);
			// A step that does not exist leaves its place empty; one that is off lets a click through to the row.
			Button.SetVisibility(!bExists ? ESlateVisibility::Hidden
				: bCan ? ESlateVisibility::Visible : ESlateVisibility::HitTestInvisible);
		};
		ShowButton(*Row->Lower, Skill.bHasLower, Skill.bCanLower);
		ShowButton(*Row->Raise, Skill.bHasRaise, Skill.bCanRaise);
	}
	for (int32 Group = 0; Group < Groups.Num(); ++Group)
	{
		GroupNotes[Group]->SetText(Chosen[Group] > 0
			? FText::Format(LOCTEXT("SkillGroupChosen", "{0} chosen"), Chosen[Group]) : FText());
	}
	Select(Selected);
}

void UAcCharacterCreateSkills::Select(int32 SkillId)
{
	for (const TPair<int32, FAcCharacterCreateSkillRow>& Entry : Rows)
	{
		Entry.Value.Row->SetSelected(Entry.Key == SkillId);
	}
}

void UAcCharacterCreateSkills::Fit(float Width)
{
	const float TextScale = AcUiPresentation::GetTextScale();
	if (FMath::IsNearlyEqual(Width, FittedWidth, 0.5f) && FMath::IsNearlyEqual(TextScale, FittedTextScale))
	{
		return;
	}
	FittedWidth = Width;
	FittedTextScale = TextScale;
	bStateUnder = Width < SkillMarksRoom + SkillRowGap * 8.0f + AcCharacterScreenStyle::RowInset +
		(SkillNameRoom + SkillStateWidth + SkillButtonWidth * 2.0f) * TextScale;
	for (TPair<int32, FAcCharacterCreateSkillRow>& Entry : Rows)
	{
		FitRow(Entry.Value);
	}
}

void UAcCharacterCreateSkills::FitRow(FAcCharacterCreateSkillRow& Row) const
{
	const float TextScale = AcUiPresentation::GetTextScale();
	Row.StateBox->SetWidthOverride(SkillStateWidth * TextScale);
	CreateSkillShown(*Row.StateBox, !bStateUnder);
	CreateSkillShown(*Row.StateUnder, bStateUnder);
	for (USizeBox* Box : {Row.LowerBox.Get(), Row.RaiseBox.Get()})
	{
		Box->SetWidthOverride(SkillButtonWidth * TextScale);
		Box->SetHeightOverride(SkillButtonHeight * TextScale);
	}
}

void UAcCharacterCreateSkills::HandleRow(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	Pressed.ExecuteIfBound(static_cast<int32>(Payload.Id), 0);
}

void UAcCharacterCreateSkills::HandleButton(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	Pressed.ExecuteIfBound(static_cast<int32>(Payload.Id), static_cast<int32>(Payload.Aux));
}

#undef LOCTEXT_NAMESPACE
