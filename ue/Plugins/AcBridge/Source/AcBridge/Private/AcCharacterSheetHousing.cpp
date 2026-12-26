// Housing-management method bodies for UAcCharacterSheetWidget: the Property tab's builders,
// its action handlers, guest management, and housing button refresh.
// Split out of AcCharacterSheet.cpp; shared helpers live in AcCharacterSheetInternal.h.

#include "AcCharacterSheet.h"
#include "AcCharacterSheetInternal.h"
#include "AcBridgeSubsystem.h"
#include "AcTextStyle.h"
#include "AcUiCellLocation.h"

#include "AcHousingDomain.h"
#include "AcServerFeatures.h"
#include "AcUiNumberFormat.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTextField.h"

#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

/** Retail's house types (HouseType: 1 Cottage, 2 Villa, 3 Mansion, 4 Apartment). */
static FText PropertyTypeName(int32 Type)
{
	switch (Type)
	{
	case 1: return NSLOCTEXT("MattekarCharacter", "Cottage", "Cottage");
	case 2: return NSLOCTEXT("MattekarCharacter", "Villa", "Villa");
	case 3: return NSLOCTEXT("MattekarCharacter", "Mansion", "Mansion");
	case 4: return NSLOCTEXT("MattekarCharacter", "Apartment", "Apartment");
	default: return NSLOCTEXT("MattekarCharacter", "Property", "Property");
	}
}

/** A date and time in the player's own time zone, or empty when the game sent none. */
static FText PropertyDate(int64 UnixSeconds)
{
	if (UnixSeconds <= 0)
	{
		return FText::GetEmpty();
	}
	return FText::AsDateTime(FDateTime::FromUnixTimestamp(UnixSeconds), EDateTimeStyle::Medium,
		EDateTimeStyle::Short);
}

/** A row of Property actions, each sharing the row's width. */
static UHorizontalBox* MakePropertyActionRow(UWidgetTree& Tree, std::initializer_list<UAcUiButton*> Buttons)
{
	UHorizontalBox* Row = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	for (UAcUiButton* Button : Buttons)
	{
		if (UHorizontalBoxSlot* ButtonSlot = Row->AddChildToHorizontalBox(Button))
		{
			ButtonSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			ButtonSlot->SetPadding(FMargin(2.0f));
		}
	}
	return Row;
}

/** Hides the button when the server does not support booting; its row's others take the room. */
static void ShowBootButton(UAcUiButton& Button, bool bOffered)
{
	Button.SetVisibility(bOffered ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
}

FString AcCharacterSheetPrivate::PropertyLocation(int32 HouseType, uint32 CellId, const FVector& OriginMeters)
{
	// Retail gmHouseUI_GetHouseLocation: none for an apartment; else the outdoor cell under the
	// house's position, as map coordinates.
	if (HouseType == 4)
	{
		return FString();
	}
	const uint32 OutsideCell = AcUiCellLocation::OutsideCell(CellId, OriginMeters.X, OriginMeters.Y);
	const FString Location = AcUiCellLocation::Format(OutsideCell);
	return Location == TEXT("Indoors") ? FString() : Location;
}

UAcUiButton* UAcCharacterSheetWidget::AcquirePropertyButton(FName Name, const FText& Label, EAcUiButtonRole Role)
{
	// Named once and kept: the Property tab is rebuilt on every change.
	TObjectPtr<UAcUiButton>& Button = PropertyButtonPool.FindOrAdd(Name);
	if (Button == nullptr)
	{
		Button = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), Name);
	}
	Button->SetRole(Role);
	Button->SetLabel(Label);
	return Button;
}

void UAcCharacterSheetWidget::BuildProperty()
{
	HousingGuestName = nullptr;
	HouseRecallButton = nullptr;
	MansionRecallButton = nullptr;
	OpenHouseButton = nullptr;
	AllegianceGuestButton = nullptr;
	AllegianceStorageButton = nullptr;
	HookVisibilityButton = nullptr;
	GuestAddButton = nullptr;
	GuestRemoveButton = nullptr;
	GuestStorageButton = nullptr;
	GuestBootButton = nullptr;
	NamedBootButton = nullptr;
	BootAllButton = nullptr;
	RemoveAllGuestsButton = nullptr;
	RemoveAllStorageButton = nullptr;
	AbandonButton = nullptr;
	if (HousingModel == nullptr)
	{
		SelectedGuestIid = 0;
		return;
	}
	if (!HousingModel->HasHouse())
	{
		SelectedGuestIid = 0;
		BuildPropertyNoHouse();
		RefreshHousingButtons();
		return;
	}

	using AcCharacterSheetPrivate::AddHeading;
	using AcCharacterSheetPrivate::AddLabelValue;
	Content->AddChildToVerticalBox(AcCharacterSheetPrivate::MakeCharacterText(
		WidgetTree, NAME_None, PropertyTypeName(HousingModel->GetHouseType()), 18, AcTextStyle::Accent()));
	const FString Location = AcCharacterSheetPrivate::PropertyLocation(HousingModel->GetHouseType(),
		static_cast<uint32>(HousingModel->GetCellId()), HousingModel->GetOriginMeters());
	if (!Location.IsEmpty())
	{
		AddLabelValue(*WidgetTree, *Content, NSLOCTEXT("MattekarCharacter", "PropertyLocation", "Location"),
			FText::FromString(Location));
	}
	const FText Bought = PropertyDate(HousingModel->GetPurchaseTime());
	if (!Bought.IsEmpty())
	{
		AddLabelValue(*WidgetTree, *Content, NSLOCTEXT("MattekarCharacter", "PropertyBought", "Bought"), Bought);
	}
	auto AddRequirements = [&](const FText& Heading,
		const TArray<FAcHousingPaymentValue>& Payments)
	{
		AddHeading(*WidgetTree, *Content, Heading, 12.0f);
		for (const FAcHousingPaymentValue& Payment : Payments)
		{
			const bool bPaid = Payment.Paid >= Payment.Required;
			const FString Name = Payment.Required == 1
				? Payment.SingularName : Payment.PluralName;
			const FText Amount = FText::Format(NSLOCTEXT("MattekarCharacter", "PaymentAmount", "{0} of {1}"),
				FText::FromString(AcUiNumberFormat::Exact(Payment.Paid)),
				FText::FromString(AcUiNumberFormat::Exact(Payment.Required)));
			AddLabelValue(*WidgetTree, *Content, FText::FromString(Name), bPaid
				? FText::Format(NSLOCTEXT("MattekarCharacter", "PaymentPaid", "{0} (paid)"), Amount) : Amount,
				bPaid ? AcTextStyle::Positive() : AcTextStyle::Warning());
		}
	};
	AddRequirements(NSLOCTEXT("MattekarCharacter", "PurchasePrice", "Purchase Price"),
		HousingModel->GetPurchaseRequirements());
	AddRequirements(NSLOCTEXT("MattekarCharacter", "Maintenance", "Maintenance"),
		HousingModel->GetMaintenanceRequirements());

	BuildPropertyActions();
	BuildPropertyGuests();
	BuildPropertyDangerZone();
	RefreshHousingButtons();
}

void UAcCharacterSheetWidget::BuildPropertyNoHouse()
{
	// RebuildContent answers a pending Abandon question no: its prompt is not in this build.
	ShowState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarCharacter", "NoProperty", "You don't own a property"),
		NSLOCTEXT("MattekarCharacter", "NoPropertyDetail", "Homes for sale can be bought at their property marker."));
	MansionRecallButton = AcquirePropertyButton(TEXT("CharacterMansionRecall"),
		NSLOCTEXT("MattekarCharacter", "MansionRecall", "Recall to Allegiance Residence"));
	MansionRecallButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleMansionRecallClicked);
	if (UVerticalBoxSlot* RecallSlot = Content->AddChildToVerticalBox(MansionRecallButton))
	{
		RecallSlot->SetPadding(FMargin(0.0f, 12.0f, 0.0f, 0.0f));
	}
}

void UAcCharacterSheetWidget::BuildPropertyActions()
{
	using AcCharacterSheetPrivate::AddHeading;
	AddHeading(*WidgetTree, *Content, NSLOCTEXT("MattekarCharacter", "Travel", "Travel"));
	HouseRecallButton = AcquirePropertyButton(TEXT("CharacterHouseRecall"),
		NSLOCTEXT("MattekarCharacter", "HouseRecall", "Recall to Property"));
	MansionRecallButton = AcquirePropertyButton(TEXT("CharacterMansionRecall"),
		NSLOCTEXT("MattekarCharacter", "MansionRecall", "Recall to Allegiance Residence"));
	HouseRecallButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleHouseRecallClicked);
	MansionRecallButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleMansionRecallClicked);
	Content->AddChildToVerticalBox(MakePropertyActionRow(*WidgetTree,
		{HouseRecallButton.Get(), MansionRecallButton.Get()}));

	AddHeading(*WidgetTree, *Content, NSLOCTEXT("MattekarCharacter", "Hooks", "Hooks"));
	FText HookState = NSLOCTEXT("MattekarCharacter", "HooksUnknown", "Not known yet");
	if (HousingModel->GetHookVisibility() == AC_HOUSING_HOOK_VISIBILITY_VISIBLE)
	{
		HookState = NSLOCTEXT("MattekarCharacter", "HooksShown", "Shown");
	}
	else if (HousingModel->GetHookVisibility() == AC_HOUSING_HOOK_VISIBILITY_HIDDEN)
	{
		HookState = NSLOCTEXT("MattekarCharacter", "HooksHidden", "Hidden");
	}
	else if (HousingModel->GetHookVisibility() == AC_HOUSING_HOOK_VISIBILITY_MIXED)
	{
		HookState = NSLOCTEXT("MattekarCharacter", "HooksMixed", "Some shown");
	}
	AcCharacterSheetPrivate::AddLabelValue(*WidgetTree, *Content,
		NSLOCTEXT("MattekarCharacter", "EmptyHooks", "Empty Hooks"), HookState);
	HookVisibilityButton = AcquirePropertyButton(TEXT("CharacterHookVisibility"),
		HousingModel->GetHookVisibility() == AC_HOUSING_HOOK_VISIBILITY_VISIBLE
			? NSLOCTEXT("MattekarCharacter", "HideHooks", "Hide Empty Hooks")
			: NSLOCTEXT("MattekarCharacter", "ShowHooks", "Show Empty Hooks"));
	HookVisibilityButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleHookVisibilityClicked);
	if (UVerticalBoxSlot* HookSlot = Content->AddChildToVerticalBox(HookVisibilityButton))
	{
		HookSlot->SetPadding(FMargin(2.0f));
	}

	AddHeading(*WidgetTree, *Content, NSLOCTEXT("MattekarCharacter", "Access", "Access"));
	const bool bAccessValid = HousingModel->IsAccessValid();
	if (!bAccessValid)
	{
		Content->AddChildToVerticalBox(AcCharacterSheetPrivate::MakeCharacterText(WidgetTree, NAME_None,
			NSLOCTEXT("MattekarCharacter", "AccessNotYet", "Access settings haven't arrived yet."),
			11, AcTextStyle::Warning()));
	}
	OpenHouseButton = AcquirePropertyButton(TEXT("CharacterOpenHouse"), !bAccessValid
		? NSLOCTEXT("MattekarCharacter", "OpenHouseUnavailable", "Public Access Unavailable")
		: HousingModel->IsOpenHouse()
			? NSLOCTEXT("MattekarCharacter", "CloseHouse", "Close to Public")
			: NSLOCTEXT("MattekarCharacter", "OpenHouse", "Open to Public"));
	AllegianceGuestButton = AcquirePropertyButton(TEXT("CharacterAllegianceGuest"), !bAccessValid
		? NSLOCTEXT("MattekarCharacter", "AllegianceAccessUnavailable", "Allegiance Access Unavailable")
		: HousingModel->HasAllegianceGuestAccess()
			? NSLOCTEXT("MattekarCharacter", "RevokeAllegianceAccess", "Revoke Allegiance Access")
			: NSLOCTEXT("MattekarCharacter", "GrantAllegianceAccess", "Grant Allegiance Access"));
	AllegianceStorageButton = AcquirePropertyButton(TEXT("CharacterAllegianceStorage"), !bAccessValid
		? NSLOCTEXT("MattekarCharacter", "AllegianceStorageUnavailable", "Allegiance Storage Unavailable")
		: HousingModel->HasAllegianceStorageAccess()
			? NSLOCTEXT("MattekarCharacter", "RevokeAllegianceStorage", "Revoke Allegiance Storage")
			: NSLOCTEXT("MattekarCharacter", "GrantAllegianceStorage", "Grant Allegiance Storage"));
	OpenHouseButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleOpenHouseClicked);
	AllegianceGuestButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleAllegianceGuestClicked);
	AllegianceStorageButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleAllegianceStorageClicked);
	Content->AddChildToVerticalBox(MakePropertyActionRow(*WidgetTree,
		{OpenHouseButton.Get(), AllegianceGuestButton.Get(), AllegianceStorageButton.Get()}));
	// Why both allegiance buttons are off: the game refuses either change outside an allegiance.
	const UAcHousingDomain* Housing = FindHousingDomain();
	if (bAccessValid && Housing != nullptr && Housing->IsKnownOutsideAllegiance())
	{
		UTextBlock* Reason = AcCharacterSheetPrivate::MakeCharacterText(WidgetTree,
			TEXT("CharacterAllegianceAccessReason"),
			NSLOCTEXT("MattekarCharacter", "AllegianceAccessNoAllegiance",
				"You aren't in an allegiance, so allegiance access can't be changed."),
			11, AcTextStyle::TextMuted());
		Reason->SetAutoWrapText(true);
		if (UVerticalBoxSlot* ReasonSlot = Content->AddChildToVerticalBox(Reason))
		{
			ReasonSlot->SetPadding(FMargin(2.0f, 0.0f, 2.0f, 2.0f));
		}
	}
}

void UAcCharacterSheetWidget::BuildPropertyGuests()
{
	const TArray<FAcHousingGuestValue> Guests = HousingModel->GetGuests();
	AcCharacterSheetPrivate::AddHeading(*WidgetTree, *Content, HousingModel->IsAccessValid()
		? FText::Format(NSLOCTEXT("MattekarCharacter", "GuestsHeading", "Guests ({0})"), FText::AsNumber(Guests.Num()))
		: NSLOCTEXT("MattekarCharacter", "GuestsHeadingUnknown", "Guests"));
	if (!HousingModel->IsAccessValid())
	{
		Content->AddChildToVerticalBox(AcCharacterSheetPrivate::MakeCharacterText(WidgetTree, NAME_None,
			NSLOCTEXT("MattekarCharacter", "GuestsNotYet", "The guest list hasn't arrived yet."), 11,
			AcTextStyle::TextMuted()));
	}
	else if (Guests.IsEmpty())
	{
		Content->AddChildToVerticalBox(AcCharacterSheetPrivate::MakeCharacterText(WidgetTree, NAME_None,
			NSLOCTEXT("MattekarCharacter", "NoGuests", "No guests."), 11, AcTextStyle::TextMuted()));
	}

	// The list: one kit row per guest (Social's rosters' pattern), pooled by slot; a click selects one,
	// and the selection stays while that guest does.
	if (!Guests.ContainsByPredicate([this](const FAcHousingGuestValue& Guest)
		{ return SelectedGuestIid != 0 && Guest.Iid == SelectedGuestIid; }))
	{
		SelectedGuestIid = 0;
	}
	if (!Guests.IsEmpty())
	{
		if (GuestHeader == nullptr)
		{
			GuestHeader = UAcUiListRow::MakeHeader(*WidgetTree, TEXT("CharacterGuestHeader"),
				AcCharacterSheetPrivate::GuestColumns(),
				{NSLOCTEXT("MattekarCharacter", "GuestNameColumn", "Name"),
					NSLOCTEXT("MattekarCharacter", "GuestAccessColumn", "Access")});
		}
		Content->AddChildToVerticalBox(GuestHeader);
	}
	for (int32 Index = 0; Index < Guests.Num(); ++Index)
	{
		const FAcHousingGuestValue& Guest = Guests[Index];
		UAcUiListRow* Row = AcquireGuestRow(Index);
		const FText Name = FText::FromString(Guest.Name);
		Row->SetCells({Name, Guest.bStorage
			? NSLOCTEXT("MattekarCharacter", "GuestAndStorage", "Guest and Storage")
			: NSLOCTEXT("MattekarCharacter", "GuestOnly", "Guest")});
		Row->SetCellTone(AcCharacterSheetPrivate::GuestAccessColumn,
			Guest.bStorage ? EAcUiTone::Positive : EAcUiTone::Normal);
		Row->SetRowTooltip(Guest.bStorage
			? FText::Format(NSLOCTEXT("MattekarCharacter", "GuestStorageTooltip",
				"{0} can visit and use your storage."), Name)
			: FText::Format(NSLOCTEXT("MattekarCharacter", "GuestTooltip", "{0} can visit."), Name));
		FAcUiPayload Payload;
		Payload.Key = AcCharacterSheetPrivate::GuestKey;
		Payload.Id = Guest.Iid;
		Row->SetPayload(Payload);
		if (UVerticalBoxSlot* RowSlot = Content->AddChildToVerticalBox(Row))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 2.0f));
		}
	}

	// What acts on the selected guest: remove them, change their storage access, or boot them
	// off the property (retail's /house boot; no question, as retail asks none).
	GuestRemoveButton = AcquirePropertyButton(TEXT("CharacterGuestRemove"),
		NSLOCTEXT("MattekarCharacter", "GuestRemove", "Remove Guest"));
	GuestStorageButton = AcquirePropertyButton(TEXT("CharacterGuestStorage"),
		NSLOCTEXT("MattekarCharacter", "GuestStorageGrant", "Allow Storage"));
	GuestBootButton = AcquirePropertyButton(TEXT("CharacterGuestBoot"),
		NSLOCTEXT("MattekarCharacter", "GuestBoot", "Boot Guest"));
	GuestRemoveButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleGuestRemoveClicked);
	GuestStorageButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleGuestStorageClicked);
	GuestBootButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleGuestBootClicked);
	Content->AddChildToVerticalBox(MakePropertyActionRow(*WidgetTree,
		{GuestRemoveButton.Get(), GuestStorageButton.Get(), GuestBootButton.Get()}));

	// ADR 0046 P3 kit: the guest's name is a kit text field, named once and kept; it adds a guest, or
	// boots whoever it names (an open house's visitors are not guests, so the list can't name them).
	HousingGuestName = FindObjectFast<UAcUiTextField>(WidgetTree, TEXT("CharacterGuestName"));
	if (HousingGuestName == nullptr)
	{
		HousingGuestName = WidgetTree->ConstructWidget<UAcUiTextField>(
			UAcUiTextField::StaticClass(), TEXT("CharacterGuestName"));
		HousingGuestName->SetRole(EAcUiTextFieldRole::Entry);
		HousingGuestName->SetPlaceholder(NSLOCTEXT("MattekarCharacter", "GuestNamePlaceholder", "Player Name"));
		HousingGuestName->OnTextChanged.AddUniqueDynamic(
			this, &UAcCharacterSheetWidget::HandleHousingGuestNameChanged);
	}
	if (!HousingGuestName->GetText().ToString().Equals(HousingGuestDraft))
	{
		HousingGuestName->SetText(FText::FromString(HousingGuestDraft));
	}
	if (UVerticalBoxSlot* NameSlot = Content->AddChildToVerticalBox(HousingGuestName))
	{
		NameSlot->SetPadding(FMargin(2.0f, 8.0f, 2.0f, 3.0f));
	}

	GuestAddButton = AcquirePropertyButton(TEXT("CharacterGuestAdd"),
		NSLOCTEXT("MattekarCharacter", "GuestAdd", "Add Guest"));
	GuestAddButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleGuestAddClicked);
	NamedBootButton = AcquirePropertyButton(TEXT("CharacterBootNamed"),
		NSLOCTEXT("MattekarCharacter", "BootNamed", "Boot Player"));
	NamedBootButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleNamedBootClicked);
	// Boot everyone sits here, with the other boot, not in the Danger zone: a boot can be undone
	// (the player walks back), and that row's copy says its actions can't be.
	BootAllButton = AcquirePropertyButton(TEXT("CharacterBootAll"),
		NSLOCTEXT("MattekarCharacter", "BootAll", "Boot Everyone"));
	BootAllButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleBootAllClicked);
	Content->AddChildToVerticalBox(MakePropertyActionRow(*WidgetTree,
		{GuestAddButton.Get(), NamedBootButton.Get(), BootAllButton.Get()}));
	const bool bBooting = AcServerFeatures::IsSupportedIn(*this, AcCore::EServerFeature::HouseBooting);
	ShowBootButton(*GuestBootButton, bBooting);
	ShowBootButton(*NamedBootButton, bBooting);
	ShowBootButton(*BootAllButton, bBooting);
	ApplyGuestSelection();
}

UAcUiListRow* UAcCharacterSheetWidget::AcquireGuestRow(int32 Index)
{
	while (GuestRowPool.Num() <= Index)
	{
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("CharacterGuestRow%d"), GuestRowPool.Num())));
		Row->SetColumns(AcCharacterSheetPrivate::GuestColumns());
		Row->OnPayloadClicked().AddUObject(this, &UAcCharacterSheetWidget::HandleGuestRowClicked);
		GuestRowPool.Add(Row);
	}
	return GuestRowPool[Index];
}

void UAcCharacterSheetWidget::HandleGuestRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	SelectedGuestIid = Payload.Id;
	ApplyGuestSelection();
}

bool UAcCharacterSheetWidget::FindSelectedGuest(FAcHousingGuestValue& OutGuest) const
{
	if (HousingModel == nullptr || SelectedGuestIid == 0)
	{
		return false;
	}
	for (const FAcHousingGuestValue& Guest : HousingModel->GetGuests())
	{
		if (Guest.Iid == SelectedGuestIid)
		{
			OutGuest = Guest;
			return true;
		}
	}
	return false;
}

void UAcCharacterSheetWidget::ApplyGuestSelection()
{
	for (UAcUiListRow* Row : GuestRowPool)
	{
		Row->SetSelected(SelectedGuestIid != 0 && Row->GetParent() != nullptr &&
			Row->GetPayload().Id == SelectedGuestIid);
	}
	FAcHousingGuestValue Selected;
	const bool bSelected = FindSelectedGuest(Selected);
	if (GuestStorageButton)
	{
		GuestStorageButton->SetLabel(bSelected && Selected.bStorage
			? NSLOCTEXT("MattekarCharacter", "GuestStorageRevoke", "Remove Storage Access")
			: NSLOCTEXT("MattekarCharacter", "GuestStorageGrant", "Allow Storage"));
	}
	RefreshHousingButtons();
}

void UAcCharacterSheetWidget::BuildPropertyDangerZone()
{
	AcCharacterSheetPrivate::AddHeading(*WidgetTree, *Content,
		NSLOCTEXT("MattekarCharacter", "DangerZone", "Danger Zone"));
	UTextBlock* DangerCopy = AcCharacterSheetPrivate::MakeCharacterText(WidgetTree, NAME_None,
		NSLOCTEXT("MattekarCharacter", "DangerCopy", "These can't be undone. Abandoning leaves everything on "
			"the hooks and in storage with the property, and you lose access to it."),
		11, AcTextStyle::Warning());
	DangerCopy->SetAutoWrapText(true);
	Content->AddChildToVerticalBox(DangerCopy);
	RemoveAllGuestsButton = AcquirePropertyButton(TEXT("CharacterRemoveAllGuests"),
		NSLOCTEXT("MattekarCharacter", "RemoveAllGuests", "Remove All Guests"));
	RemoveAllStorageButton = AcquirePropertyButton(TEXT("CharacterRemoveAllStorage"),
		NSLOCTEXT("MattekarCharacter", "RemoveAllStorage", "Revoke All Storage"));
	RemoveAllGuestsButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleRemoveAllGuestsClicked);
	RemoveAllStorageButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleRemoveAllStorageClicked);
	Content->AddChildToVerticalBox(MakePropertyActionRow(*WidgetTree,
		{RemoveAllGuestsButton.Get(), RemoveAllStorageButton.Get()}));
	// ADR 0046 P3 kit: Abandon asks first, in place (CharacterAbandonPrompt/Confirm answers it). The
	// prompt is pooled: a rebuild while it asks keeps its question, its claim and its answer.
	AbandonButton = AcquirePropertyButton(TEXT("CharacterAbandon"),
		NSLOCTEXT("MattekarCharacter", "Abandon", "Abandon Property..."), EAcUiButtonRole::Destructive);
	AbandonButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleAbandonBeginClicked);
	if (AbandonPrompt == nullptr)
	{
		AbandonPrompt = WidgetTree->ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(),
			TEXT("CharacterAbandonPrompt"));
		AbandonPrompt->SetCancelLabel(NSLOCTEXT("MattekarCharacter", "KeepProperty", "Keep"));
		AbandonPrompt->OnPayloadConfirmed().AddUObject(this, &UAcCharacterSheetWidget::HandleAbandonPromptConfirmed);
		AbandonPrompt->SetContent(MakePropertyActionRow(*WidgetTree, {AbandonButton.Get()}));
	}
	if (UVerticalBoxSlot* PromptSlot = Content->AddChildToVerticalBox(AbandonPrompt))
	{
		PromptSlot->SetPadding(FMargin(0.0f, 2.0f));
	}
	if (!HousingModel->GetOperationMessage().IsEmpty())
	{
		UTextBlock* Operation = AcCharacterSheetPrivate::MakeCharacterText(WidgetTree, NAME_None,
			FText::FromString(HousingModel->GetOperationMessage()), 11,
			HousingModel->IsOperationPending()
				? AcTextStyle::Warning() : AcTextStyle::TextMuted());
		Operation->SetAutoWrapText(true);
		if (UVerticalBoxSlot* OperationSlot = Content->AddChildToVerticalBox(Operation))
		{
			OperationSlot->SetPadding(FMargin(0.0f, 10.0f, 0.0f, 0.0f));
		}
	}
}

void UAcCharacterSheetWidget::HandleHousingModelChanged()
{
	// A house that went answers a pending Abandon question no (RebuildContent: its prompt is gone).
	ApplyModel();
}

void UAcCharacterSheetWidget::HandleSocialModelChanged()
{
	// The Social model changes often (fellowship vitals); only joining or leaving an allegiance
	// changes the Property tab.
	const UAcHousingDomain* Housing = FindHousingDomain();
	const bool bOutside = Housing != nullptr && Housing->IsKnownOutsideAllegiance();
	if (bOutside == bKnownOutsideAllegiance)
	{
		return;
	}
	bKnownOutsideAllegiance = bOutside;
	ApplyModel();
}

UAcHousingDomain* UAcCharacterSheetWidget::FindHousingDomain() const
{
	if (TestHousingDomain)
	{
		return TestHousingDomain;
	}
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World != nullptr
		? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge != nullptr ? Bridge->GetHousingDomain() : nullptr;
}

void UAcCharacterSheetWidget::SubmitHousingManagement(
	uint32 Action, bool bValue, const FString& Name)
{
	if (TestHousingSubmit)
	{
		TestHousingSubmit(Action, bValue, Name);
		return;
	}
	UAcHousingDomain* Housing = FindHousingDomain();
	FString Reason;
	if (Housing != nullptr)
	{
		Housing->SubmitManagement(Action, bValue, Name, Reason);
	}
}

void UAcCharacterSheetWidget::HandleHouseRecallClicked()
{
	SubmitHousingManagement(AC_HOUSING_ACTION_RECALL_HOUSE, false);
}

void UAcCharacterSheetWidget::HandleMansionRecallClicked()
{
	SubmitHousingManagement(AC_HOUSING_ACTION_RECALL_MANSION, false);
}

void UAcCharacterSheetWidget::HandleOpenHouseClicked()
{
	SubmitHousingManagement(AC_HOUSING_ACTION_SET_OPEN,
		HousingModel != nullptr && !HousingModel->IsOpenHouse());
}

void UAcCharacterSheetWidget::HandleAllegianceGuestClicked()
{
	SubmitHousingManagement(AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST,
		HousingModel != nullptr && !HousingModel->HasAllegianceGuestAccess());
}

void UAcCharacterSheetWidget::HandleAllegianceStorageClicked()
{
	SubmitHousingManagement(AC_HOUSING_ACTION_SET_ALLEGIANCE_STORAGE,
		HousingModel != nullptr && !HousingModel->HasAllegianceStorageAccess());
}

void UAcCharacterSheetWidget::HandleHookVisibilityClicked()
{
	const bool bShow = HousingModel != nullptr &&
		HousingModel->GetHookVisibility() != AC_HOUSING_HOOK_VISIBILITY_VISIBLE;
	SubmitHousingManagement(AC_HOUSING_ACTION_SET_HOOKS_VISIBLE, bShow);
}

void UAcCharacterSheetWidget::HandleGuestAddClicked()
{
	SubmitHousingManagement(AC_HOUSING_ACTION_ADD_GUEST, false,
		HousingGuestName != nullptr ? HousingGuestName->GetText().ToString() : FString());
}

void UAcCharacterSheetWidget::HandleGuestRemoveClicked()
{
	// The game names a guest by name: the model's, for the row the player selected.
	FAcHousingGuestValue Selected;
	if (FindSelectedGuest(Selected))
	{
		SubmitHousingManagement(AC_HOUSING_ACTION_REMOVE_GUEST, false, Selected.Name);
	}
}

void UAcCharacterSheetWidget::HandleGuestStorageClicked()
{
	FAcHousingGuestValue Selected;
	if (FindSelectedGuest(Selected))
	{
		SubmitHousingManagement(AC_HOUSING_ACTION_SET_GUEST_STORAGE, !Selected.bStorage, Selected.Name);
	}
}

void UAcCharacterSheetWidget::HandleGuestBootClicked()
{
	// Booting yourself is allowed, as ACE allows it (you land at the boot spot).
	FAcHousingGuestValue Selected;
	if (FindSelectedGuest(Selected))
	{
		SubmitHousingManagement(AC_HOUSING_ACTION_BOOT_PLAYER, false, Selected.Name);
	}
}

void UAcCharacterSheetWidget::HandleNamedBootClicked()
{
	SubmitHousingManagement(AC_HOUSING_ACTION_BOOT_PLAYER, false,
		HousingGuestName != nullptr ? HousingGuestName->GetText().ToString() : FString());
}

void UAcCharacterSheetWidget::HandleBootAllClicked()
{
	SubmitHousingManagement(AC_HOUSING_ACTION_BOOT_ALL, false);
}

void UAcCharacterSheetWidget::HandleRemoveAllGuestsClicked()
{
	SubmitHousingManagement(AC_HOUSING_ACTION_REMOVE_ALL_GUESTS, false);
}

void UAcCharacterSheetWidget::HandleRemoveAllStorageClicked()
{
	SubmitHousingManagement(AC_HOUSING_ACTION_REMOVE_ALL_STORAGE, false);
}

void UAcCharacterSheetWidget::HandleAbandonBeginClicked()
{
	const UAcHousingDomain* Housing = FindHousingDomain();
	if (Housing && Housing->UsesNativeManagement())
	{
		SubmitHousingManagement(AC_HOUSING_ACTION_ABANDON, false);
		return;
	}
	if (AbandonPrompt != nullptr)
	{
		AbandonPrompt->Ask(NSLOCTEXT("MattekarCharacter", "AbandonQuestion",
				"Abandon your property? Everything on its hooks and in its storage stays with it, and you lose "
				"access to it."),
			NSLOCTEXT("MattekarCharacter", "AbandonConfirm", "Abandon"), EAcUiButtonRole::Destructive);
	}
}

void UAcCharacterSheetWidget::HandleAbandonPromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	(void)Prompt;
	(void)Payload;
	// The domain refuses it (and says why) when abandoning is no longer possible.
	SubmitHousingManagement(AC_HOUSING_ACTION_ABANDON, false);
}

void UAcCharacterSheetWidget::HandleHousingGuestNameChanged(const FText& Text)
{
	HousingGuestDraft = Text.ToString();
	RefreshHousingButtons();
}

void UAcCharacterSheetWidget::RefreshHousingButtons()
{
	const UAcHousingDomain* Housing = FindHousingDomain();
	auto Can = [Housing, this](uint32 Action, bool bValue, const FString& Name)
	{
		FString Reason;
		return Housing != nullptr &&
			Housing->CanSubmitManagement(Action, bValue, Name, Reason);
	};
	if (HouseRecallButton) HouseRecallButton->SetIsEnabled(
		Can(AC_HOUSING_ACTION_RECALL_HOUSE, false, FString()));
	if (MansionRecallButton) MansionRecallButton->SetIsEnabled(
		Can(AC_HOUSING_ACTION_RECALL_MANSION, false, FString()));
	if (OpenHouseButton) OpenHouseButton->SetIsEnabled(HousingModel != nullptr &&
		Can(AC_HOUSING_ACTION_SET_OPEN, !HousingModel->IsOpenHouse(), FString()));
	if (AllegianceGuestButton) AllegianceGuestButton->SetIsEnabled(
		HousingModel != nullptr && Can(AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST,
			!HousingModel->HasAllegianceGuestAccess(), FString()));
	if (AllegianceStorageButton) AllegianceStorageButton->SetIsEnabled(
		HousingModel != nullptr && Can(AC_HOUSING_ACTION_SET_ALLEGIANCE_STORAGE,
			!HousingModel->HasAllegianceStorageAccess(), FString()));
	if (HookVisibilityButton) HookVisibilityButton->SetIsEnabled(
		HousingModel != nullptr && Can(AC_HOUSING_ACTION_SET_HOOKS_VISIBLE,
			HousingModel->GetHookVisibility() != AC_HOUSING_HOOK_VISIBILITY_VISIBLE,
			FString()));
	if (GuestAddButton) GuestAddButton->SetIsEnabled(
		Can(AC_HOUSING_ACTION_ADD_GUEST, false, HousingGuestDraft));
	FAcHousingGuestValue Selected;
	const bool bGuestSelected = FindSelectedGuest(Selected);
	if (GuestRemoveButton) GuestRemoveButton->SetIsEnabled(bGuestSelected &&
		Can(AC_HOUSING_ACTION_REMOVE_GUEST, false, Selected.Name));
	if (GuestStorageButton) GuestStorageButton->SetIsEnabled(bGuestSelected &&
		Can(AC_HOUSING_ACTION_SET_GUEST_STORAGE, !Selected.bStorage, Selected.Name));
	if (GuestBootButton) GuestBootButton->SetIsEnabled(bGuestSelected &&
		Can(AC_HOUSING_ACTION_BOOT_PLAYER, false, Selected.Name));
	if (NamedBootButton) NamedBootButton->SetIsEnabled(
		Can(AC_HOUSING_ACTION_BOOT_PLAYER, false, HousingGuestDraft));
	if (BootAllButton) BootAllButton->SetIsEnabled(
		Can(AC_HOUSING_ACTION_BOOT_ALL, false, FString()));
	if (RemoveAllGuestsButton) RemoveAllGuestsButton->SetIsEnabled(
		Can(AC_HOUSING_ACTION_REMOVE_ALL_GUESTS, false, FString()));
	if (RemoveAllStorageButton) RemoveAllStorageButton->SetIsEnabled(
		Can(AC_HOUSING_ACTION_REMOVE_ALL_STORAGE, false, FString()));
	if (AbandonButton) AbandonButton->SetIsEnabled(
		Can(AC_HOUSING_ACTION_ABANDON, false, FString()));
}
