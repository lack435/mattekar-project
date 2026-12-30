// Character create over its scene (#9476). UAcPreWorldScreen is declared once in the public header and implemented
// across several translation units; this one puts the creator's controls in UAcCharacterCreateStage, says what each step
// shows, and carries the keys, the wheel and the buttons that are the scene's. The draft, its rules and what is sent are
// the creator's own (ADR 0020).

#include "AcPreWorldScreen.h"

#include "AcAppearanceEditor.h"
#include "AcPadRow.h"
#include "AcAppearanceEditorRows.h"
#include "AcCharacterCreateChoices.h"
#include "AcCharacterCreateStage.h"
#include "AcCharacterSceneDomain.h"
#include "AcCharacterSceneFraming.h"
#include "AcCharacterSceneSpots.h"
#include "AcCharacterScreenStyle.h"
#include "AcPreWorldArt.h"
#include "AcPreWorldCreationStep.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcPreWorldTownMarkerButton.h"
#include "AcServerFeatures.h"
#include "AcShellGamepad.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"

#include "Blueprint/WidgetTree.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/PanelWidget.h"

#define LOCTEXT_NAMESPACE "MattekarPreWorld"

using ECreateStep = EAcCharacterCreateStep;

/** The catalog's kind of option for a list's field. */
static uint32 CreateOptionKind(EAcPreWorldCreationField Field)
{
	switch (Field)
	{
	case EAcPreWorldCreationField::Heritage: return AC_PREWORLD_CREATION_OPTION_HERITAGE;
	case EAcPreWorldCreationField::Gender: return AC_PREWORLD_CREATION_OPTION_GENDER;
	case EAcPreWorldCreationField::Template: return AC_PREWORLD_CREATION_OPTION_TEMPLATE;
	default: return AC_PREWORLD_CREATION_OPTION_START_AREA;
	}
}

static int32 CreateDraftValue(const AcPreWorldCreationProposal& Draft, EAcPreWorldCreationField Field)
{
	switch (Field)
	{
	case EAcPreWorldCreationField::Heritage: return static_cast<int32>(Draft.heritage_key);
	case EAcPreWorldCreationField::Gender: return static_cast<int32>(Draft.gender_key);
	case EAcPreWorldCreationField::Template: return Draft.template_index;
	default: return static_cast<int32>(Draft.start_area);
	}
}

/** An option's name: the art's, which spells it as the game shows it, or the client's own label. */
static FText CreateOptionName(const FAcPreWorldCreationCatalogState& Catalog, const AcPreWorldCreationProposal& Draft,
	const UAcPreWorldArtSubsystem* Art, EAcPreWorldCreationField Field, int32 Value)
{
	FString Name;
	if (Art && Field == EAcPreWorldCreationField::Heritage)
	{
		const FAcPreWorldArtOption* Option = Art->FindHeritage(Value);
		Name = Option ? Option->DisplayName : FString();
	}
	else if (Art && Field == EAcPreWorldCreationField::Template)
	{
		const FAcPreWorldArtOption* Option = Art->FindProfession(Value);
		Name = Option ? Option->DisplayName : FString();
	}
	if (Name.IsEmpty())
	{
		const uint32 Heritage = Field == EAcPreWorldCreationField::Heritage ? static_cast<uint32>(Value)
			: Field == EAcPreWorldCreationField::StartArea ? 0u : Draft.heritage_key;
		Name = AcAppearanceEditorRows::FindOptionLabel(Catalog, CreateOptionKind(Field), Value, Heritage,
			Field == EAcPreWorldCreationField::Gender ? static_cast<uint32>(Value) : 0u);
	}
	// "OlthoiLair": a name only the data uses.
	return FText::FromString(Field == EAcPreWorldCreationField::StartArea ? FName::NameToDisplayString(Name, false) : Name);
}

static bool IsClothingField(EAcPreWorldCreationField Field)
{
	// Headgear is worn at the face, so the camera stays there for it.
	switch (Field)
	{
	case EAcPreWorldCreationField::ShirtStyle:
	case EAcPreWorldCreationField::ShirtColor:
	case EAcPreWorldCreationField::ShirtShade:
	case EAcPreWorldCreationField::TrousersStyle:
	case EAcPreWorldCreationField::TrousersColor:
	case EAcPreWorldCreationField::TrousersShade:
	case EAcPreWorldCreationField::FootwearStyle:
	case EAcPreWorldCreationField::FootwearColor:
	case EAcPreWorldCreationField::FootwearShade:
		return true;
	default:
		return false;
	}
}

bool UAcPreWorldScreen::IsWornField(EAcPreWorldCreationField Field)
{
	return IsClothingField(Field) || Field == EAcPreWorldCreationField::HeadgearStyle ||
		Field == EAcPreWorldCreationField::HeadgearColor || Field == EAcPreWorldCreationField::HeadgearShade;
}

static constexpr uint32 GearKnightHeritage = 6u;
static constexpr uint32 OlthoiSoldierHeritage = 12u;

static bool AcCreateIsOlthoi(uint32 Heritage)
{
	return Heritage == OlthoiSoldierHeritage || Heritage == 13u;
}

TArray<FAcPreWorldCreationChoiceRow> UAcPreWorldScreen::ShortenCreateRows(const TArray<FAcPreWorldCreationChoiceRow>& Rows,
	uint32 Heritage)
{
	const FString Color = LOCTEXT("CreateRowColor", "Color").ToString();
	const FString Shade = LOCTEXT("CreateRowShade", "Shade").ToString();
	TArray<FAcPreWorldCreationChoiceRow> Short = Rows;
	// With no headgear there is no colour of it to choose.
	Short.RemoveAll([](const FAcPreWorldCreationChoiceRow& Row)
	{
		return (Row.Field == EAcPreWorldCreationField::HeadgearColor ||
			Row.Field == EAcPreWorldCreationField::HeadgearShade) && Row.Value == TEXT("None");
	});
	if (Heritage == OlthoiSoldierHeritage)
	{
		// Thirty skins that change nothing on this body: its choice is made and sent as before, but there is nothing to show.
		Short.RemoveAll([](const FAcPreWorldCreationChoiceRow& Row) { return Row.Field == EAcPreWorldCreationField::SkinShade; });
	}
	for (FAcPreWorldCreationChoiceRow& Row : Short)
	{
		switch (Row.Field)
		{
		case EAcPreWorldCreationField::EyeColor:
		case EAcPreWorldCreationField::HairColor:
		case EAcPreWorldCreationField::HeadgearColor:
		case EAcPreWorldCreationField::ShirtColor:
		case EAcPreWorldCreationField::TrousersColor:
		case EAcPreWorldCreationField::FootwearColor:
			Row.Label = Color;
			break;
		case EAcPreWorldCreationField::HairShade:
		case EAcPreWorldCreationField::HeadgearShade:
		case EAcPreWorldCreationField::ShirtShade:
		case EAcPreWorldCreationField::TrousersShade:
		case EAcPreWorldCreationField::FootwearShade:
			Row.Label = Shade;
			break;
		case EAcPreWorldCreationField::SkinShade: Row.Label = LOCTEXT("CreateRowSkin", "Skin").ToString(); break;
		case EAcPreWorldCreationField::HairStyle:
			// What the Olthoi have there is a crest.
			Row.Label = (AcCreateIsOlthoi(Heritage) ? LOCTEXT("CreateRowCrest", "Crest")
				: LOCTEXT("CreateRowHair", "Hair")).ToString();
			break;
		case EAcPreWorldCreationField::ShirtStyle: Row.Label = LOCTEXT("CreateRowShirt", "Shirt").ToString(); break;
		case EAcPreWorldCreationField::TrousersStyle: Row.Label = LOCTEXT("CreateRowTrousers", "Trousers").ToString(); break;
		case EAcPreWorldCreationField::FootwearStyle: Row.Label = LOCTEXT("CreateRowFootwear", "Footwear").ToString(); break;
		default: break;
		}
		Row.bStartsGroup = Row.Label != Color && Row.Label != Shade && Row.Field != EAcPreWorldCreationField::Mouth;
		if (Heritage == GearKnightHeritage)
		{
			// Metal where the others have hair, and what each colour is seen on: every other plate, the gears, the rest.
			switch (Row.Field)
			{
			case EAcPreWorldCreationField::EyeColor: Row.Label = LOCTEXT("CreateRowPlates", "Plates").ToString(); break;
			case EAcPreWorldCreationField::SkinShade: Row.Label = LOCTEXT("CreateRowGears", "Gears").ToString(); break;
			case EAcPreWorldCreationField::HairStyle: Row.Label = LOCTEXT("CreateRowHead", "Head").ToString(); break;
			case EAcPreWorldCreationField::HairColor: Row.Label = LOCTEXT("CreateRowBody", "Body").ToString(); break;
			default: break;
			}
		}
		// "Shade 4 of 13": the row already says shade.
		Row.Value.RemoveFromStart(TEXT("Shade "));
	}
	return Short;
}

void UAcPreWorldScreen::PlaceCreateControls()
{
	UWidget* FigureControls = WidgetTree->FindWidget(TEXT("PreWorldPreviewControls"));
	if (!CreateStage || !FigureControls)
	{
		return;
	}
	CreateStage->PlaceSteps(*CreationNav);
	CreateStage->PlaceName(*NameBox, *FigureControls);
	CreateStage->PlaceActions(*CancelCreateButton, *RandomizeButton, *SubmitCreateButton, *ConfirmAttributesButton);
	CreateStage->PlaceRows(*CreationPointsRow, *RosterScroll);
	CreateStage->PlaceMap(*MapBlock);

	ClothingEditor = NewObject<UAcAppearanceEditor>(this);
	ClothingEditor->Initialize(*WidgetTree, CreateStage->GetClothingBox());
	ClothingEditor->OnStepRequested().BindUObject(this, &UAcPreWorldScreen::HandleAppearanceStep);
	ClothingEditor->OnChooseRequested().BindUObject(this, &UAcPreWorldScreen::HandleAppearanceChoose);
	ClothingEditor->OnShadeRequested().BindUObject(this, &UAcPreWorldScreen::HandleAppearanceShade);
	ClothingEditor->OnFocusRequested().BindWeakLambda(this, [this](UWidget& Target) { FocusControl(&Target); });

	AppearanceEditor->SetCompact(true);
	ClothingEditor->SetCompact(true);
	CreationPointsLabel->SetAutoWrapText(true);

	CreateStage->GetSkills().OnPressed().BindUObject(this, &UAcPreWorldScreen::HandleCreateSkill);
	const TPair<UAcCharacterCreateChoices*, EAcPreWorldCreationField> Lists[] = {
		{&CreateStage->GetHeritages(), EAcPreWorldCreationField::Heritage},
		{&CreateStage->GetProfessions(), EAcPreWorldCreationField::Template},
		{&CreateStage->GetTowns(), EAcPreWorldCreationField::StartArea}};
	for (const TPair<UAcCharacterCreateChoices*, EAcPreWorldCreationField>& List : Lists)
	{
		List.Key->OnChosen().BindUObject(this, &UAcPreWorldScreen::HandleCreateChoice, List.Value);
	}
	CreateStage->GetUnspent().OnSpend().BindUObject(this, &UAcPreWorldScreen::HandleCreateSpend);
	// The summary says what is not spent; the button need not.
	ConfirmAttributesButton->SetLabel(LOCTEXT("SubmitCreate", "Create Character"));
	CreateStage->GetGenders().OnTabSelected.AddUniqueDynamic(this, &UAcPreWorldScreen::HandleCreationGender);
	CreateStage->GetBack().OnClicked.AddUniqueDynamic(this, &UAcPreWorldScreen::HandleCreationBack);
	CreateStage->GetNext().OnClicked.AddUniqueDynamic(this, &UAcPreWorldScreen::HandleCreationNext);
}

static UScrollBox* FindCreateScroll(const UWidget& Widget);

void UAcPreWorldScreen::HandleCreateChoice(int32 Value, EAcPreWorldCreationField Field)
{
	if (Domain)
	{
		Domain->ChooseCreation(Field, Value);
	}
	const UAcCharacterCreateChoices* List = Field == EAcPreWorldCreationField::Heritage ? &CreateStage->GetHeritages()
		: Field == EAcPreWorldCreationField::Template ? &CreateStage->GetProfessions()
		: Field == EAcPreWorldCreationField::StartArea ? &CreateStage->GetTowns() : nullptr;
	if (!List)
	{
		return;
	}
	// A row picked at the list's edge, half of it out of sight, comes in whole.
	for (UAcCharacterCreateChoiceButton* Row : List->GetRows())
	{
		if (UScrollBox* Scroll = Row->GetValue() == Value ? FindCreateScroll(*Row) : nullptr)
		{
			AcCharacterScreenStyle::ScrollIntoView(*Scroll, *Row);
		}
	}
}

void UAcPreWorldScreen::HandleCreationGender(int32 TabIndex)
{
	const UAcPreWorldModel* Model = Domain ? Domain->GetModel() : nullptr;
	if (!Model || !Model->HasCreationCatalog())
	{
		return;
	}
	const TArray<int32> Genders = AcPreWorldCreationStep::ChoiceValues(
		Model->GetCreationCatalog(), Domain->GetPresentedCreation(), EAcPreWorldCreationField::Gender);
	if (Genders.IsValidIndex(TabIndex))
	{
		HandleCreateChoice(Genders[TabIndex], EAcPreWorldCreationField::Gender);
	}
}

void UAcPreWorldScreen::HandleCreationBack()
{
	StepCreationPage(-1);
}

void UAcPreWorldScreen::HandleCreationNext()
{
	StepCreationPage(1);
}

void UAcPreWorldScreen::StepCreationPage(int32 Direction)
{
	SetCreationPage(CreationPage + Direction);
	// The button that was pressed keeps the keyboard, so Enter walks through the steps; at either end it has gone, and
	// the way on takes it.
	if (CreationPage == AC_PREWORLD_CREATION_PAGE_COUNT - 1)
	{
		FocusControl(FindSummaryStart());
	}
	else
	{
		FocusControl(Direction < 0 && CreationPage > 0 ? &CreateStage->GetBack() : &CreateStage->GetNext());
	}
}

UWidget* UAcPreWorldScreen::FindSummaryStart() const
{
	UWidget* const Create = ConfirmAttributesButton->IsVisible() ? ConfirmAttributesButton : SubmitCreateButton;
	return Create->GetIsEnabled() ? Create : NameBox.Get();
}

void UAcPreWorldScreen::PresentCreateChoices(EAcPreWorldCreationField Field)
{
	const UAcPreWorldModel* Model = Domain->GetModel();
	const FAcPreWorldCreationCatalogState& Catalog = Model->GetCreationCatalog();
	const AcPreWorldCreationProposal& Draft = Domain->GetPresentedCreation();
	const bool bEnabled = !Model->IsStale();
	const int32 Selected = CreateDraftValue(Draft, Field);
	if (Field == EAcPreWorldCreationField::Gender)
	{
		const TArray<int32> Values = AcPreWorldCreationStep::ChoiceValues(Catalog, Draft, Field);
		TArray<FText> Labels;
		for (const int32 Value : Values)
		{
			Labels.Add(CreateOptionName(Catalog, Draft, nullptr, Field, Value));
		}
		UAcUiTabStrip& Strip = CreateStage->GetGenders();
		if (Strip.GetTabCount() != Labels.Num() || !CreationGenderLabels.EqualTo(
			FText::Join(FText::FromString(TEXT("|")), Labels)))
		{
			CreationGenderLabels = FText::Join(FText::FromString(TEXT("|")), Labels);
			Strip.SetLabels(Labels);
		}
		Strip.SetSelectedIndex(Values.Find(Selected));
		// One gender is no choice. The Olthoi have two of the same body, and retail offers both.
		CreateStage->GetGenderRow().SetVisibility(Values.Num() > 1 ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		return;
	}
	TArray<FAcCharacterCreateChoice> Choices;
	for (const int32 Value : AcPreWorldCreationStep::ChoiceValues(Catalog, Draft, Field))
	{
		FAcCharacterCreateChoice Choice{Value, CreateOptionName(Catalog, Draft, PreWorldArt, Field, Value)};
		if (Field == EAcPreWorldCreationField::StartArea && PreWorldArt && PreWorldArt->GetMap().IsValid())
		{
			// The catalog also lists the Olthoi's lair, which is on no map and is theirs alone.
			const FAcPreWorldArtTown* Town = PreWorldArt->FindTown(Value);
			if (!Town && Value != Selected)
			{
				continue;
			}
			// Whose town it is; the town's own words are beside the figure.
			const uint32 People = Town ? AcCharacterSceneSpots::FindTown(Town->Name) : 0u;
			Choice.Detail = People ? CreateOptionName(Catalog, Draft, PreWorldArt, EAcPreWorldCreationField::Heritage,
				static_cast<int32>(People)) : FText();
		}
		Choices.Add(MoveTemp(Choice));
	}
	UAcCharacterCreateChoices& List = Field == EAcPreWorldCreationField::Heritage ? CreateStage->GetHeritages()
		: Field == EAcPreWorldCreationField::Template ? CreateStage->GetProfessions() : CreateStage->GetTowns();
	List.Show(Choices, Selected, bEnabled);
}

int32 UAcPreWorldScreen::FindPointedChoice(EAcPreWorldCreationField Field) const
{
	if (!CreateStage)
	{
		return INDEX_NONE;
	}
	const UAcCharacterCreateChoices& List = Field == EAcPreWorldCreationField::StartArea
		? CreateStage->GetTowns() : CreateStage->GetHeritages();
	return List.FindPointed(bPointerLeads);
}

FText UAcPreWorldScreen::DescribeCreateCharacter() const
{
	const FAcPreWorldCreationCatalogState& Catalog = Domain->GetModel()->GetCreationCatalog();
	const AcPreWorldCreationProposal& Draft = Domain->GetPresentedCreation();
	const auto NameOf = [&](EAcPreWorldCreationField Field)
	{
		return CreateOptionName(Catalog, Draft, PreWorldArt, Field, CreateDraftValue(Draft, Field));
	};
	const FText Heritage = NameOf(EAcPreWorldCreationField::Heritage);
	const FText Town = NameOf(EAcPreWorldCreationField::StartArea);
	// "Custom" is a way to choose, not something a character is.
	const FText Who = Draft.template_index == 0 ? Heritage : FText::Format(LOCTEXT("CreateWho", "{0} {1}"), Heritage,
		NameOf(EAcPreWorldCreationField::Template));
	return Town.IsEmpty() ? Who : FText::Format(LOCTEXT("CreateWhoAndWhere", "{0}, bound for {1}"), Who, Town);
}

void UAcPreWorldScreen::HandleCreateSpend(bool bPoints)
{
	SetCreationPage(static_cast<int32>(bPoints ? ECreateStep::Profession : ECreateStep::Skills));
	FocusCreationPage();
}

void UAcPreWorldScreen::TickCreateGear(float DeltaSeconds)
{
	if (CreateGearSeconds < 0.0f || (CreateGearSeconds -= DeltaSeconds) > 0.0f)
	{
		return;
	}
	static constexpr float LookAgainSeconds = 0.2f;
	const TArray<FAcCharacterCreateGearItem> Gear = static_cast<ECreateStep>(CreationPage) == ECreateStep::Profession
		? Domain->ListCreationGear() : TArray<FAcCharacterCreateGearItem>();
	const bool bLoading = Gear.ContainsByPredicate([](const FAcCharacterCreateGearItem& Item) { return !Item.Icon; });
	CreateGearSeconds = bLoading ? LookAgainSeconds : -1.0f;
	if (!Gear.IsEmpty())
	{
		CreateStage->ShowGear(Gear);
	}
}

void UAcPreWorldScreen::PresentCreateStage()
{
	const UAcPreWorldModel* Model = Domain->GetModel();
	FAcCharacterCreateView View;
	View.Step = static_cast<ECreateStep>(CreationPage);
	const EAcPreWorldOperationStatus Operation = Model->GetOperationStatus();
	const bool bAnswered = !AnsweredRefusal.IsEmpty() && AnsweredRefusal == Model->GetStatusMessage();
	// A refused creation has its place under the summary's name; elsewhere it would lie over the character.
	const bool bHasPlace = View.Step == ECreateStep::Summary || !Model->IsCreationRefusal();
	const bool bFailed = bHasPlace && !bAnswered && (Operation == EAcPreWorldOperationStatus::Rejected ||
		Operation == EAcPreWorldOperationStatus::Unavailable || Operation == EAcPreWorldOperationStatus::Indeterminate);
	const bool bHasDraft = Model->HasCreationCatalog() && Model->HasCreationState();
	if (Model->IsStale() || bFailed ||
		(View.Step == ECreateStep::Summary && Operation == EAcPreWorldOperationStatus::Pending))
	{
		const FText Long = FindLongEntryStatus();
		View.Status = Long.IsEmpty() ? FText::FromString(Model->GetStatusMessage()) : Long;
		View.bStatusIsError = bFailed;
	}
	else if (!bHasDraft)
	{
		View.Status = LOCTEXT("CreateLoading", "Preparing your choices...");
	}
	if (!bHasDraft)
	{
		View.bRightPanel = false;
		CreateStage->Present(View);
		return;
	}
	const AcPreWorldCreationProposal& Draft = Domain->GetPresentedCreation();
	const FAcPreWorldArtOption* Option = nullptr;
	switch (View.Step)
	{
	case ECreateStep::Heritage:
		Option = PreWorldArt ? PreWorldArt->FindHeritage(static_cast<int32>(Draft.heritage_key)) : nullptr;
		View.LeftTitle = LOCTEXT("CreateHeritage", "Heritage");
		View.RightTitle = CreateOptionName(Model->GetCreationCatalog(), Draft, PreWorldArt,
			EAcPreWorldCreationField::Heritage, static_cast<int32>(Draft.heritage_key));
		View.bRightPanel = Option && !Option->Lore.IsEmpty();
		break;
	case ECreateStep::Profession:
		Option = PreWorldArt ? PreWorldArt->FindProfession(Draft.template_index) : nullptr;
		View.LeftTitle = LOCTEXT("CreateProfession", "Profession");
		View.RightTitle = LOCTEXT("CreateAttributes", "Attributes");
		View.Gear = Domain->ListCreationGear();
		CreateGearSeconds = 0.0f;
		break;
	case ECreateStep::Skills:
		View.LeftTitle = LOCTEXT("CreateSkills", "Skills");
		GatherCreateSkillFacts(View.SkillFacts, &View.EverybodysSkills);
		break;
	case ECreateStep::Appearance:
		View.LeftTitle = AcCreateIsOlthoi(Draft.heritage_key) ? LOCTEXT("CreateCrest", "Head and Crest")
			: Draft.heritage_key == GearKnightHeritage ? LOCTEXT("CreateHeadAndPlates", "Head and Plates")
			: LOCTEXT("CreateFace", "Face and Hair");
		View.RightTitle = LOCTEXT("CreateClothing", "Clothing");
		// The Gear Knights and the Olthoi wear nothing the player chooses.
		View.bRightPanel = ClothingEditor && ClothingEditor->GetLaidOutCount() > 0;
		break;
	case ECreateStep::Town:
		View.LeftTitle = LOCTEXT("CreateTown", "Starting Town");
		if (const FAcPreWorldArtTown* Town =
			PreWorldArt ? PreWorldArt->FindTown(static_cast<int32>(Draft.start_area)) : nullptr)
		{
			View.RightTitle = FText::FromString(Town->Name);
			View.Lore = FText::FromString(AcCharacterScreenStyle::TidyWords(Town->Lore));
		}
		// A place with nothing written of it (the Olthoi's lair) has no words to frame.
		View.bRightPanel = !View.RightTitle.IsEmpty() || !View.Lore.IsEmpty();
		break;
	case ECreateStep::Summary:
		View.Who = DescribeCreateCharacter();
		View.Known = DescribeBestSkills();
		View.UnspentPoints = Domain->GetPresentedRemainingAttributeCredits();
		View.UnspentCredits = Domain->GetPresentedRemainingSkillCredits();
		View.bRightPanel = View.UnspentPoints > 0 || View.UnspentCredits > 0;
		break;
	}
	View.OnTheWay = DescribeSceneOnTheWay();
	if (Option)
	{
		View.Lore = FText::FromString(AcCharacterScreenStyle::TidyWords(View.Step == ECreateStep::Profession
			? AcServerFeatures::GetProfessionText(*this, Option->Lore) : Option->Lore));
	}
	CreateStage->Present(View);
	// After Present, which shows the step's own parts: a heritage with one gender has no choice of it to show.
	if (View.Step == ECreateStep::Heritage)
	{
		PresentCreateChoices(EAcPreWorldCreationField::Gender);
		PresentCreateChoices(EAcPreWorldCreationField::Heritage);
	}
	else if (View.Step == ECreateStep::Profession)
	{
		PresentCreateChoices(EAcPreWorldCreationField::Template);
	}
	else if (View.Step == ECreateStep::Town)
	{
		PresentCreateChoices(EAcPreWorldCreationField::StartArea);
	}
}

void UAcPreWorldScreen::FrameCreationField(EAcPreWorldCreationField Field)
{
	bCreationShowsClothing = CreateStage && IsClothingField(Field);
	const bool bHair = Field == EAcPreWorldCreationField::HairStyle || Field == EAcPreWorldCreationField::HairColor ||
		Field == EAcPreWorldCreationField::HairShade;
	if (Domain && CreateStage && (bHair || IsWornField(Field)))
	{
		// Until the player turns to what they wear, what is on the head stays off it.
		Domain->SetCreationBareHeaded(bHair);
	}
}

bool UAcPreWorldScreen::WheelFigure(const FPointerEvent& MouseEvent)
{
	if (!Domain || !MayTurnFigureFrom(MouseEvent.GetScreenSpacePosition()))
	{
		return false;
	}
	if (CreateStage->IsShown())
	{
		Domain->ZoomPreview(MouseEvent.GetWheelDelta());
	}
	else
	{
		ZoomSelected(MouseEvent.GetWheelDelta() * AcCharacterSceneFraming::ZoomNotch);
	}
	return true;
}

/** The widget that has a control's place in the tree: a stepper's arrows are its own, with no parent there. */
static const UWidget& FindPlaced(const UWidget& Widget)
{
	const UWidget* const Stepper = Widget.GetTypedOuter<UAcUiStepper>();
	return Stepper ? *Stepper : Widget;
}

/** The scroll box a control sits in, if any. */
static UScrollBox* FindCreateScroll(const UWidget& Widget)
{
	for (UPanelWidget* Parent = FindPlaced(Widget).GetParent(); Parent; Parent = Parent->GetParent())
	{
		if (UScrollBox* Scroll = Cast<UScrollBox>(Parent))
		{
			return Scroll;
		}
	}
	return nullptr;
}

/** Every widget from Widget up is shown (UWidget::IsVisible answers for the widget alone). */
static bool IsShownInTree(const UWidget& Widget)
{
	for (const UWidget* Each = &FindPlaced(Widget); Each; Each = Each->GetParent())
	{
		const ESlateVisibility Visibility = Each->GetVisibility();
		if (Visibility == ESlateVisibility::Collapsed || Visibility == ESlateVisibility::Hidden)
		{
			return false;
		}
	}
	return true;
}

bool UAcPreWorldScreen::HandleCreateSceneKey(const FKeyEvent& KeyEvent)
{
	SettlePadRow();
	const FKey Key = KeyEvent.GetKey();
	const FKey MovingKeys[] = {EKeys::Up, EKeys::Down, EKeys::Left, EKeys::Right, EKeys::Tab};
	if (MakeArrayView(MovingKeys).Contains(Key) && IsPadRowHeld())
	{
		// The pad led until this key, which only hands over: the row's own control has the keyboard from the next frame.
		return true;
	}
	const bool bTyping = NameBox->HasKeyboardFocus() || NameBox->HasUserFocusedDescendants(GetOwningPlayer());
	if (Key == EKeys::Gamepad_LeftTrigger)
	{
		HandlePreviewLeft();
		return true;
	}
	if (Key == EKeys::Gamepad_RightTrigger)
	{
		HandlePreviewRight();
		return true;
	}
	if (Key == EKeys::Tab)
	{
		return CycleCreateFocus(KeyEvent.IsShiftDown() ? -1 : 1);
	}
	if (bTyping && Key == EKeys::Enter)
	{
		// The name is typed: on to the button that takes it further.
		UWidget* const Buttons[] = {SubmitCreateButton, ConfirmAttributesButton, &CreateStage->GetNext()};
		for (UWidget* Button : Buttons)
		{
			if (Button && Button->GetIsEnabled() && IsShownInTree(*Button))
			{
				FocusCreateControl(*Button);
				break;
			}
		}
		return true;
	}
	if ((Key == EKeys::Left && !bTyping) || Key == EKeys::Gamepad_DPad_Left)
	{
		return MoveCreateFocus(FIntPoint(-1, 0));
	}
	if ((Key == EKeys::Right && !bTyping) || Key == EKeys::Gamepad_DPad_Right)
	{
		return MoveCreateFocus(FIntPoint(1, 0));
	}
	if (Key == EKeys::Up || Key == EKeys::Gamepad_DPad_Up)
	{
		return MoveCreateFocus(FIntPoint(0, -1));
	}
	if (Key == EKeys::Down || Key == EKeys::Gamepad_DPad_Down)
	{
		return MoveCreateFocus(FIntPoint(0, 1));
	}
	return false;
}

TArray<UWidget*> UAcPreWorldScreen::GatherCreateControls() const
{
	const bool bPad = AcShellGamepad::IsLeading();
	TArray<UWidget*> Controls = {NameBox, CancelCreateButton, RandomizeButton, SubmitCreateButton,
		ConfirmAttributesButton, &CreateStage->GetBack(), &CreateStage->GetNext()};
	if (!bPad)
	{
		// The pad's right stick does what these do.
		for (const TCHAR* Name : {TEXT("PreviewRotateLeft"), TEXT("PreviewRotateRight"), TEXT("PreviewZoomIn"),
			TEXT("PreviewZoomOut"), TEXT("PreviewReset")})
		{
			Controls.Add(WidgetTree->FindWidget(Name));
		}
	}
	Controls.Add(CreationNav->GetTabButton(CreationPage));
	// Hidden with their strip on the other pages, which their own tree does not say.
	const int32 GenderCount = CreateStage->GetGenderRow().IsVisible() ? CreateStage->GetGenders().GetTabCount() : 0;
	if (bPad && GenderCount > 0)
	{
		Controls.Add(&CreateStage->GetGenderRow());
	}
	for (int32 Index = 0; !bPad && Index < GenderCount; ++Index)
	{
		Controls.Add(CreateStage->GetGenders().GetTabButton(Index));
	}
	for (const UAcCharacterCreateChoices* List :
		{&CreateStage->GetHeritages(), &CreateStage->GetProfessions(), &CreateStage->GetTowns()})
	{
		Controls.Append(List->GetRows());
	}
	for (const UAcAppearanceEditor* Editor : {AppearanceEditor.Get(), ClothingEditor.Get()})
	{
		if (bPad)
		{
			// One stop a row: left and right change it.
			Controls.Append(Editor->GetShownPadRows());
			continue;
		}
		for (UAcUiStepper* Stepper : Editor->GetShownSteppers())
		{
			Controls.Add(Stepper->GetDecreaseButton());
			Controls.Add(Stepper->GetIncreaseButton());
		}
		Controls.Append(Editor->GetShownSwatches());
	}
	for (const TPair<int32, int32>& Entry : CreationSkillLaidOut)
	{
		UAcUiButton* const Lower = CreationSkillLowerButtons.FindRef(Entry.Key);
		UAcUiButton* const Raise = CreationSkillRaiseButtons.FindRef(Entry.Key);
		UAcUiListRow* const Row = CreationSkillRows.FindRef(Entry.Key);
		if (bPad)
		{
			Controls.Add(Row);
			continue;
		}
		Controls.Add(Lower);
		Controls.Add(Raise);
		// The row itself where neither button is on, or where a click left the keyboard on it.
		if (Row && Lower && Raise && ((!Lower->GetIsEnabled() && !Raise->GetIsEnabled()) || Row->HasKeyboardFocus()))
		{
			Controls.Add(Row);
		}
	}
	if (!bPad)
	{
		// The list beside the map has the same towns.
		Controls.Append(TownMarkerButtons);
	}
	Controls.Add(&CreateStage->GetUnspent().GetPointsButton());
	Controls.Add(&CreateStage->GetUnspent().GetCreditsButton());
	// A page left behind is taken off the screen, not hidden, and its controls still say where they were drawn last.
	const TSharedPtr<SWidget> Root = GetCachedWidget();
	Controls.RemoveAll([&Root](const UWidget* Widget)
	{
		return !Widget || !Widget->GetIsEnabled() || !IsShownInTree(*Widget) || !Root ||
			!AcShellGamepad::IsUnder(Widget->GetCachedWidget(), *Root);
	});
	return Controls;
}

UWidget* UAcPreWorldScreen::FindCreateEntry() const
{
	// The step's current choice, or its first control.
	const int32 Selected = CreationPage == 0 ? CreateDraftValue(Domain->GetPresentedCreation(), EAcPreWorldCreationField::Heritage)
		: CreationPage == 1 ? CreateDraftValue(Domain->GetPresentedCreation(), EAcPreWorldCreationField::Template)
		: CreateDraftValue(Domain->GetPresentedCreation(), EAcPreWorldCreationField::StartArea);
	const UAcCharacterCreateChoices* List = CreationPage == 0 ? &CreateStage->GetHeritages()
		: CreationPage == 1 ? &CreateStage->GetProfessions() : CreationPage == 4 ? &CreateStage->GetTowns() : nullptr;
	if (List)
	{
		for (UAcCharacterCreateChoiceButton* Row : List->GetRows())
		{
			if (Row->GetValue() == Selected && Row->GetIsEnabled())
			{
				return Row;
			}
		}
	}
	const TArray<UWidget*> Controls = GatherCreateControls();
	// The summary's is what is not spent yet, or the name.
	for (UAcUiButton* Spend : {&CreateStage->GetUnspent().GetPointsButton(), &CreateStage->GetUnspent().GetCreditsButton()})
	{
		if (Controls.Contains(Spend))
		{
			return Spend;
		}
	}
	UWidget* const* Row = Controls.FindByPredicate([](const UWidget* Widget) { return FindCreateScroll(*Widget) != nullptr; });
	return Row ? *Row : CreationPage == AC_PREWORLD_CREATION_PAGE_COUNT - 1 ? NameBox.Get() : nullptr;
}

bool UAcPreWorldScreen::CycleCreateFocus(int32 Direction)
{
	/** Controls this near in height, in pixels, are one line. */
	static constexpr double LineHeight = 24.0;
	TArray<UWidget*> Controls = GatherCreateControls();
	const FGeometry& View = GetCachedGeometry();
	const FVector2D Middle(View.LocalToAbsolute(View.GetLocalSize() * 0.5));
	const UWidget* const StepTab = CreationNav->GetTabButton(CreationPage);
	// The step line, the left panel, the right one, then what lies along the bottom; each as it reads.
	TMap<const UWidget*, FVector> Order;
	for (const UWidget* Control : Controls)
	{
		const FGeometry& Geometry = Control->GetCachedGeometry();
		const FVector2D Center(Geometry.LocalToAbsolute(Geometry.GetLocalSize() * 0.5));
		const bool bInPanel = FindCreateScroll(*Control) || Control == &CreateStage->GetUnspent().GetPointsButton() ||
			Control == &CreateStage->GetUnspent().GetCreditsButton() || Control->GetTypedOuter<UAcUiTabStrip>() ||
			TownMarkerButtons.ContainsByPredicate([Control](const UWidget* Marker) { return Marker == Control; });
		const double Part = Control == StepTab ? 0.0 : !bInPanel ? 3.0 : Center.X < Middle.X ? 1.0 : 2.0;
		Order.Add(Control, FVector(Part, FMath::RoundToDouble(Center.Y / LineHeight), Center.X));
	}
	Controls.StableSort([&Order](const UWidget& A, const UWidget& B)
	{
		const FVector& First = Order.FindChecked(&A);
		const FVector& Second = Order.FindChecked(&B);
		return First.X != Second.X ? First.X < Second.X : First.Y != Second.Y ? First.Y < Second.Y : First.Z < Second.Z;
	});
	const int32 Held = Controls.IndexOfByPredicate([this](const UWidget* Widget)
	{
		return Widget->HasKeyboardFocus() || (Widget == NameBox && NameBox->HasFocusedDescendants());
	});
	if (Held == INDEX_NONE || Controls.IsEmpty())
	{
		FocusCreationPage();
		return true;
	}
	FocusCreateControl(*Controls[(Held + Direction + Controls.Num()) % Controls.Num()]);
	return true;
}

UWidget* UAcPreWorldScreen::FindSkillBeside(const TArray<UWidget*>& Controls, int32 Skill, int32 Side,
	const FIntPoint& Direction) const
{
	if (Direction.X != 0)
	{
		UWidget* const Other = (Direction.X < 0 ? CreationSkillLowerButtons : CreationSkillRaiseButtons).FindRef(Skill);
		return Other && !Other->HasKeyboardFocus() && Controls.Contains(Other) ? Other : nullptr;
	}
	const int32 From = Skill == INDEX_NONE ? CreationSkillLaidOut.Num() : CreationSkillLaidOut.IndexOfByPredicate(
		[Skill](const TPair<int32, int32>& Entry) { return Entry.Key == Skill; });
	for (int32 Index = From + Direction.Y; From != INDEX_NONE && CreationSkillLaidOut.IsValidIndex(Index); Index += Direction.Y)
	{
		const int32 Next = CreationSkillLaidOut[Index].Key;
		UWidget* const Lower = CreationSkillLowerButtons.FindRef(Next);
		UWidget* const Raise = CreationSkillRaiseButtons.FindRef(Next);
		for (UWidget* Each : {Side < 0 ? Lower : Raise, Side < 0 ? Raise : Lower,
			static_cast<UWidget*>(CreationSkillRows.FindRef(Next))})
		{
			if (Each && Controls.Contains(Each))
			{
				return Each;
			}
		}
	}
	return nullptr;
}

/** Two controls of one row of a list: a choice's two arrows, or colors side by side. */
static bool IsInRow(const UWidget& First, const UWidget& Second)
{
	const UAcUiStepper* const Stepper = First.GetTypedOuter<UAcUiStepper>();
	return Stepper ? Stepper == Second.GetTypedOuter<UAcUiStepper>() : First.GetParent() == Second.GetParent();
}

bool UAcPreWorldScreen::MoveCreateFocus(const FIntPoint& Direction)
{
	if (const int32 Tab = FindFocusedCreationTab(); Tab != INDEX_NONE)
	{
		if (Direction.X != 0)
		{
			SetCreationPage(FMath::Clamp(CreationPage + Direction.X, 0, AC_PREWORLD_CREATION_PAGE_COUNT - 1));
			FocusCreationPage();
			return true;
		}
		// The step line spans the view, so what is under it is the step's own choices, not what is nearest.
		if (UWidget* Entry = Direction.Y > 0 ? FindCreateEntry() : nullptr)
		{
			FocusCreateControl(*Entry);
		}
		return true;
	}
	const TArray<UWidget*> Controls = GatherCreateControls();
	UWidget* const* Held = Controls.FindByPredicate([this](const UWidget* Widget)
	{
		return Widget->HasKeyboardFocus() || (Widget == NameBox && NameBox->HasFocusedDescendants());
	});
	if (!Held)
	{
		FocusCreationPage();
		return true;
	}
	for (UAcAppearanceEditor* Editor : {AppearanceEditor.Get(), ClothingEditor.Get()})
	{
		// Along a row of swatches each step chooses.
		if (UAcUiButton* Beside = Direction.X != 0 ? Editor->FindSwatchBeside(**Held, Direction.X) : nullptr)
		{
			Editor->PickSwatch(*Beside);
			FocusCreateControl(*Beside);
			return true;
		}
	}
	const auto FindRect = [](const UWidget& Widget)
	{
		const FGeometry& Geometry = Widget.GetCachedGeometry();
		return FBox2D(FVector2D(Geometry.LocalToAbsolute(FVector2D::ZeroVector)),
			FVector2D(Geometry.LocalToAbsolute(Geometry.GetLocalSize())));
	};
	const FBox2D From = FindRect(**Held);
	UScrollBox* const HeldScroll = FindCreateScroll(**Held);
	const bool bReading = HeldScroll && CreateReadPast.Get() == *Held;
	if (bReading && Direction.Y < 0)
	{
		CreateReadPast.Reset();
		// In the middle, so that the rows around it are drawn again and can be gone to.
		HeldScroll->ScrollWidgetIntoView(*Held, true, EDescendantScrollDestination::Center);
		return true;
	}
	// The skills go by their order: a row out of sight was drawn last somewhere else, or never.
	int32 Side = 0;
	const int32 Skill = FindFocusedCreationSkill(Side);
	if (UWidget* const Beside = Skill != INDEX_NONE ? FindSkillBeside(Controls, Skill, Side, Direction) : nullptr)
	{
		FocusCreateControl(*Beside);
		return true;
	}
	if (Skill != INDEX_NONE && Direction.X != 0)
	{
		return true;
	}
	const bool bAcross = Direction.X != 0;
	const double Sign = bAcross ? Direction.X : Direction.Y;
	const UWidget* const StepTab = CreationNav->GetTabButton(CreationPage);
	UWidget* Best = nullptr;
	double BestCost = 0.0;
	for (UWidget* Candidate : Controls)
	{
		if (!bAcross && Candidate->IsA<UAcCharacterCreateChoiceButton>() && (*Held)->IsA<UAcCharacterCreateChoiceButton>())
		{
			// In a list the next one is the next one, also when it is scrolled out of sight and says where it was drawn last.
			const int32 Steps = static_cast<int32>(Controls.IndexOfByKey(Candidate) - (Held - Controls.GetData())) * Direction.Y;
			if (Steps > 0 && (!Best || Steps < BestCost))
			{
				Best = Candidate;
				BestCost = Steps;
			}
			continue;
		}
		const FBox2D To = FindRect(*Candidate);
		const UScrollBox* const Scroll = FindCreateScroll(*Candidate);
		// A row scrolled out of sight is only reached from its own list, and the step line only from under it.
		// Once the words under a list are read on to, its rows are out of sight and no longer where they were drawn last.
		// One never drawn has no size and says it is at the top left; across, a list is only gone through along the row.
		if (Candidate == *Held || !To.bIsValid || To.GetArea() <= 0.0 || (bAcross && Candidate == StepTab) ||
			((bReading || Skill != INDEX_NONE || (bAcross && !IsInRow(*Candidate, **Held))) && Scroll && Scroll == HeldScroll) ||
			(Scroll && Scroll != HeldScroll && !FindRect(*Scroll).ExpandBy(1.0).IsInside(To.GetCenter())))
		{
			continue;
		}
		const FVector2D Between = To.GetCenter() - From.GetCenter();
		const double Along = (bAcross ? Between.X : Between.Y) * Sign;
		const double Gap = bAcross
			? FMath::Max3(0.0, To.Min.Y - From.Max.Y, From.Min.Y - To.Max.Y)
			: FMath::Max3(0.0, To.Min.X - From.Max.X, From.Min.X - To.Max.X);
		const double Reach = (bAcross ? From.GetExtent().X : From.GetExtent().Y) * 0.5;
		if (Along <= Reach || (bAcross && Gap > Along))
		{
			continue;
		}
		// Straight on first; then what is least to the side. A list is left only past its end, a row only for want of
		// anything level with it.
		// A row lies under all of its list: how far off its middle is says nothing.
		const double Aside = !bAcross && (Candidate->IsA<UAcUiListRow>() || (*Held)->IsA<UAcUiListRow>()) ? 0.01 : 0.2;
		const double Cost = Along + 3.0 * Gap + Aside * FMath::Abs(bAcross ? Between.Y : Between.X) +
			((bAcross ? Gap > 0.0 : Scroll != HeldScroll && HeldScroll) ? 1.0e5 : 0.0);
		if (!Best || Cost < BestCost)
		{
			Best = Candidate;
			BestCost = Cost;
		}
	}
	if (HeldScroll && Direction.Y > 0 && (!Best || FindCreateScroll(*Best) != HeldScroll))
	{
		// Past the last row there may be words to read, which take no focus: down goes through them first.
		static constexpr float PageShare = 0.7f;
		const float Left = HeldScroll->GetScrollOffsetOfEnd() - HeldScroll->GetScrollOffset();
		if (Left > 1.0f)
		{
			CreateReadPast = *Held;
			HeldScroll->SetScrollOffset(HeldScroll->GetScrollOffset() + FMath::Min(Left,
				static_cast<float>(HeldScroll->GetCachedGeometry().GetLocalSize().Y) * PageShare));
			return true;
		}
	}
	if (!Best)
	{
		return true;
	}
	if (Direction.Y < 0 && Best->IsA<UAcCharacterCreateChoiceButton>() && !(*Held)->IsA<UAcCharacterCreateChoiceButton>())
	{
		// A list is come to from below at its last row, wherever its rows were drawn last.
		Best = Controls[Controls.FindLastByPredicate([](const UWidget* Widget) { return Widget->IsA<UAcCharacterCreateChoiceButton>(); })];
	}
	if (Direction.Y < 0 && CreationPage == 2 && Skill == INDEX_NONE && FindCreateScroll(*Best))
	{
		// So are the skills.
		if (UWidget* const Last = FindSkillBeside(Controls, INDEX_NONE, Side, Direction))
		{
			Best = Last;
		}
	}
	for (UAcAppearanceEditor* Editor : {AppearanceEditor.Get(), ClothingEditor.Get()})
	{
		// A row of swatches is entered at the chosen one; one of two lines is gone through line by line.
		UAcUiButton* const Chosen = Editor->FindChosenSwatch(*Best);
		if (Chosen && Best->GetParent() != (*Held)->GetParent())
		{
			Best = Chosen;
			break;
		}
	}
	FocusCreateControl(*Best);
	return true;
}

void UAcPreWorldScreen::FocusCreateControl(UWidget& Widget)
{
	CreateReadPast.Reset();
	FocusControl(&Widget);
	// A move off the map gives up the marker it was on, or the next rebuild would call the keyboard back to it.
	if (!Widget.IsA<UAcPreWorldTownMarkerButton>())
	{
		FocusedStartArea = INDEX_NONE;
	}
	if (UScrollBox* Scroll = FindCreateScroll(Widget))
	{
		// The keyboard's move scrolls on purpose: a skill step's scroll hold gives way to it.
		CreationSkillHeldScrollFrames = 0;
		CreationSkillOpenFrames = 0;
		AcCharacterScreenStyle::ScrollIntoView(*Scroll, Widget);
	}
	int32 Side = 0;
	if (const int32 Skill = FindFocusedCreationSkill(Side); Skill != INDEX_NONE)
	{
		SelectCreationSkill(Skill);
	}
}

#undef LOCTEXT_NAMESPACE
