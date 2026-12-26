#include "AcChat.h"

#include "AcBridgeSubsystem.h"
#include "AcChatRetailLayout.h"
#include "AcChatRetailSurface.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcServerFeatures.h"
#include "AcSocialModel.h"
#include "AcUiModel.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiContextMenu.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/VerticalBox.h"
#include "Engine/World.h"
#include "Styling/SlateBrush.h"

#define LOCTEXT_NAMESPACE "MattekarChatTalkFocus"

namespace
{
	enum class ETalkFocus : uint8
	{
		Squelch, Monarch, Selected, Patron, All, Vassals, Fellows, Allegiance, General, Trade, Lfg, Roleplay, Society, Olthoi
	};

	struct FTalkFocusRow
	{
		ETalkFocus Focus;
		uint32 RetailText;
		uint32 RetailCaption;
		const TCHAR* Verb;
		const TCHAR* WidgetName;
		FText Label;
		FText Caption;
		FText DisabledReason;
	};
}

// Both views use retail's order, filling across two columns (re/wire/ui-chat.md).
static const FTalkFocusRow GAcTalkFocusRows[] = {
	{ETalkFocus::Squelch, 0x0FACDE34u, 0u, nullptr, TEXT("ChatTalkSquelch"),
		LOCTEXT("MenuSquelch", "Squelch (Ignore)"), FText::GetEmpty(),
		LOCTEXT("UnavailableSquelch", "Select a player you can ignore.")},
	{ETalkFocus::Monarch, 0x0B796878u, 0x0AC83FD8u, TEXT("monarch"), TEXT("ChatTalkMonarch"),
		LOCTEXT("MenuMonarch", "Tell to Monarch"), LOCTEXT("FocusMonarch", "Monarch"),
		LOCTEXT("UnavailableMonarch", "You have no monarch.")},
	{ETalkFocus::Selected, 0x0996BD9Eu, 0x06E0DA84u, TEXT("tell"), TEXT("ChatTalkSelected"),
		LOCTEXT("MenuSelected", "Tell to Selected"), LOCTEXT("FocusSelected", "Selected"),
		LOCTEXT("UnavailableSelected", "Select someone to tell.")},
	{ETalkFocus::Patron, 0x0AFB675Eu, 0x00C6742Eu, TEXT("patron"), TEXT("ChatTalkPatron"),
		LOCTEXT("MenuPatron", "Tell to Patron"), LOCTEXT("FocusPatron", "Patron"),
		LOCTEXT("UnavailablePatron", "You have no patron.")},
	{ETalkFocus::All, 0x0DE0DF1Cu, 0x0AAECB75u, nullptr, TEXT("ChatTalkAll"),
		LOCTEXT("MenuAll", "Chat to All"), LOCTEXT("FocusAll", "All"),
		FText::GetEmpty()},
	{ETalkFocus::Vassals, 0x05B77893u, 0x06662133u, TEXT("vassals"), TEXT("ChatTalkVassals"),
		LOCTEXT("MenuVassals", "Tell to Vassals"), LOCTEXT("FocusVassals", "Vassals"),
		LOCTEXT("UnavailableVassals", "You have no vassals.")},
	{ETalkFocus::Fellows, 0x05A0D633u, 0x066FA1D3u, TEXT("fellowship"), TEXT("ChatTalkFellows"),
		LOCTEXT("MenuFellows", "Tell to Fellows"), LOCTEXT("FocusFellows", "Fellows"),
		LOCTEXT("UnavailableFellows", "You are not in a fellowship.")},
	{ETalkFocus::Allegiance, 0x05D29665u, 0x00ACA975u, TEXT("a"), TEXT("ChatTalkAllegiance"),
		LOCTEXT("MenuAllegiance", "Tell to Allegiance"), LOCTEXT("FocusAllegiance", "Allegiance"),
		LOCTEXT("UnavailableAllegiance", "Allegiance chat is unavailable.")},
	{ETalkFocus::General, 0x049928ACu, 0x07687F4Cu, TEXT("general"), TEXT("ChatTalkGeneral"),
		LOCTEXT("MenuGeneral", "Tell to General Chat"), LOCTEXT("FocusGeneral", "General"),
		LOCTEXT("UnavailableGeneral", "General chat is unavailable.")},
	{ETalkFocus::Trade, 0x00A2BA45u, 0x07016B15u, TEXT("trade"), TEXT("ChatTalkTrade"),
		LOCTEXT("MenuTrade", "Tell to Trade Chat"), LOCTEXT("FocusTrade", "Trade"),
		LOCTEXT("UnavailableTrade", "Trade chat is unavailable.")},
	{ETalkFocus::Lfg, 0x0DE0E997u, 0x0CB74A47u, TEXT("lfg"), TEXT("ChatTalkLfg"),
		LOCTEXT("MenuLfg", "Tell to LFG Chat"), LOCTEXT("FocusLfg", "LFG"),
		LOCTEXT("UnavailableLfg", "LFG chat is unavailable.")},
	{ETalkFocus::Roleplay, 0x07F278A9u, 0x0CE722B9u, TEXT("roleplay"), TEXT("ChatTalkRoleplay"),
		LOCTEXT("MenuRoleplay", "Tell to Roleplay Chat"), LOCTEXT("FocusRoleplay", "Roleplay"),
		LOCTEXT("UnavailableRoleplay", "Roleplay chat is unavailable.")},
	{ETalkFocus::Society, 0x01641C19u, 0x04B54BB9u, TEXT("society"), TEXT("ChatTalkSociety"),
		LOCTEXT("MenuSociety", "Tell to Society Chat"), LOCTEXT("FocusSociety", "Society"),
		LOCTEXT("UnavailableSociety", "Society chat is unavailable.")},
	{ETalkFocus::Olthoi, 0x0ED07159u, 0x050D6629u, TEXT("olthoi"), TEXT("ChatTalkOlthoi"),
		LOCTEXT("MenuOlthoi", "Tell to Olthoi Chat"), LOCTEXT("FocusOlthoi", "Olthoi"),
		LOCTEXT("UnavailableOlthoi", "Olthoi chat is only available to Olthoi characters.")},
};
static constexpr int32 GAcTalkFocusRowCount = UE_ARRAY_COUNT(GAcTalkFocusRows);
static constexpr uint32 GAcRetailTalkTable = 0x23000001u;
static constexpr uint32 GAcRetailTalkLabel = 0x10000015u;
static constexpr uint32 GAcRetailTalkLayout = 0x21000006u;
static constexpr uint32 GAcRetailTalkPopupKey = 0x1000001Cu;
static constexpr uint32 GAcRetailTalkList = 0x1000001Du;
static constexpr uint32 GAcRetailTalkEntryKey = 0x1000001Eu;
static constexpr uint32 GAcRetailTalkDisabled = 0x0Du;
static constexpr uint32 GAcRetailTalkChecked = 0x10000001u;
static constexpr int32 GAcRetailTalkListHeight = ((GAcTalkFocusRowCount + 1) / 2) * 17 + 2;

/** Whether the menu has the entry at all: not one of a feature the server does not support. */
static bool IsTalkFocusOffered(const UWorld* World, ETalkFocus Focus)
{
	const AcCore::EServerFeature Feature = Focus == ETalkFocus::Squelch ? AcCore::EServerFeature::Squelch
		: Focus == ETalkFocus::Society || Focus == ETalkFocus::Olthoi ? AcCore::EServerFeature::SocietyChat
		: AcCore::EServerFeature::None;
	return !World || AcServerFeatures::IsSupportedIn(*World, Feature);
}

static int32 FindAllTalkFocus()
{
	return MakeArrayView(GAcTalkFocusRows).IndexOfByPredicate(
		[](const FTalkFocusRow& Row) { return Row.Focus == ETalkFocus::All; });
}

static UAcSocialModel* FindAcRetailChatSocialModel(const UWorld* World)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetSocialModel() : nullptr;
}

// Tell to Selected also takes non-player objects, including Professors of Magic (#8433).
static const FAcUiSelection* FindTalkSelection(const UAcUiModel* Model, const UAcSocialModel* Social)
{
	if (Model)
	{
		const FAcUiSelection& Selection = Model->GetSelection();
		if (Selection.bValid && Selection.bHasTarget && Selection.SelectedIid > 0 &&
			Selection.SelectedIid <= MAX_uint32 && !Selection.Name.IsEmpty() &&
			(!Social || Selection.SelectedIid != Social->GetPlayerObjectId()))
		{
			return &Selection;
		}
	}
	return nullptr;
}

static FString FindSquelchTargetName(const UAcUiModel* Model, const UAcSocialModel* Social)
{
	if (const FAcUiSelection* Selection = FindTalkSelection(Model, Social);
		Selection && Selection->SelectedIid >= 0x50000001u && Selection->SelectedIid <= 0x6FFFFFFFu)
	{
		return Selection->Name;
	}
	return {};
}

static EAcNativeChatRoom FindRetailTalkRoom(ETalkFocus Focus)
{
	switch (Focus)
	{
	case ETalkFocus::Allegiance: return EAcNativeChatRoom::Allegiance;
	case ETalkFocus::General: return EAcNativeChatRoom::General;
	case ETalkFocus::Trade: return EAcNativeChatRoom::Trade;
	case ETalkFocus::Lfg: return EAcNativeChatRoom::LookingForGroup;
	case ETalkFocus::Roleplay: return EAcNativeChatRoom::Roleplay;
	case ETalkFocus::Society: return EAcNativeChatRoom::Society;
	case ETalkFocus::Olthoi: return EAcNativeChatRoom::Olthoi;
	default: return EAcNativeChatRoom::None;
	}
}

bool UAcChatWidget::IsTalkFocusEnabled(int32 Index, const UAcSocialModel* Social) const
{
	if (Index < 0 || Index >= GAcTalkFocusRowCount)
	{
		return false;
	}
	const ETalkFocus Focus = GAcTalkFocusRows[Index].Focus;
	if (!IsTalkFocusOffered(GetWorld(), Focus))
	{
		return false;
	}
	const EAcNativeChatRoom Room = FindRetailTalkRoom(Focus);
	const UWorld* World = GetWorld();
	if (const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr)
	{
		if (const UAcLobbyDomain* Lobby = Bridge->GetDomain<UAcLobbyDomain>(); Lobby && Room != EAcNativeChatRoom::None)
		{
			if (const TOptional<bool> Eligible = Lobby->GetNativeRoomChatEligibility(Room))
			{
				return *Eligible;
			}
		}
	}
	switch (Focus)
	{
	case ETalkFocus::Squelch:
		return Social && Social->CanSquelchName(FindSquelchTargetName(BoundModel, Social));
	case ETalkFocus::Selected:
		return FindTalkSelection(BoundModel, Social) != nullptr;
	case ETalkFocus::Monarch:
		return Social && Social->GetMonarchObjectId() != 0;
	case ETalkFocus::Patron:
		return Social && Social->GetPatronObjectId() != 0;
	case ETalkFocus::Vassals:
		return Social && Social->GetTotalFollowers() > 0;
	case ETalkFocus::Fellows:
		return Social && Social->IsInFellowship();
	case ETalkFocus::Allegiance:
		return Social && Social->IsInAllegiance();
	case ETalkFocus::All:
	case ETalkFocus::General:
	case ETalkFocus::Trade:
	case ETalkFocus::Lfg:
		return true;
	case ETalkFocus::Roleplay:
	case ETalkFocus::Society:
	case ETalkFocus::Olthoi:
		// These routes require room membership, beyond the social state the menu can currently read.
		return false;
	}
	return false;
}

void UAcChatWidget::BuildTalkFocusControls(UHorizontalBox& EntryRow)
{
	TalkFocusButton = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("ChatTalkFocus"));
	TalkFocusButton->SetRole(EAcUiButtonRole::Secondary);
	TalkFocusButton->OnPayloadClicked().AddUObject(this, &UAcChatWidget::ToggleTalkFocusMenu);
	RefreshTalkFocusButton();

	TalkFocusWidth = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ChatTalkFocusWidth"));
	TalkFocusWidth->SetMaxDesiredWidth(MaximumTalkFocusWidth);
	TalkFocusWidth->SetContent(TalkFocusButton);
	EntryRow.AddChildToHorizontalBox(TalkFocusWidth)->SetPadding(FMargin(0.0f, 0.0f, 6.0f, 0.0f));

	UHorizontalBox* Content = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("ChatTalkFocusColumns"));
	UVerticalBox* Columns[] = {
		WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ChatTalkFocusLeft")),
		WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ChatTalkFocusRight")),
	};
	Content->AddChildToHorizontalBox(Columns[0])->SetPadding(FMargin(0.0f, 0.0f, 8.0f, 0.0f));
	Content->AddChildToHorizontalBox(Columns[1]);
	TalkFocusRows.Reserve(GAcTalkFocusRowCount);
	for (int32 Index = 0; Index < GAcTalkFocusRowCount; ++Index)
	{
		const FTalkFocusRow& Row = GAcTalkFocusRows[Index];
		UAcUiButton* Button = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), FName(Row.WidgetName));
		Button->SetRole(EAcUiButtonRole::Ghost);
		Button->SetLabel(Row.Label);
		FAcUiPayload Payload;
		Payload.Aux = Index;
		Button->SetPayload(Payload);
		Button->OnPayloadClicked().AddUObject(this, &UAcChatWidget::HandleTalkFocusChosen);
		Columns[Index % UE_ARRAY_COUNT(Columns)]->AddChildToVerticalBox(Button);
		TalkFocusRows.Add(Button);
	}
	TalkFocusMenu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("ChatTalkFocusMenu"));
	TalkFocusMenu->SetContent(Content);
}

void UAcChatWidget::ToggleTalkFocusMenu(UAcUiButton& Button, const FAcUiPayload&)
{
	if (TalkFocusMenu->IsOpen())
	{
		TalkFocusMenu->Close();
		return;
	}
	RefreshTalkFocusMenu();
	TalkFocusMenu->OpenBelow(Button, false);
}

void UAcChatWidget::HandleTalkFocusChosen(UAcUiButton&, const FAcUiPayload& Payload)
{
	if (ChooseTalkFocus(Payload.Aux, FindAcRetailChatSocialModel(GetWorld())))
	{
		TalkFocusMenu->Close();
	}
	else
	{
		RefreshTalkFocusMenu();
	}
}

void UAcChatWidget::HandleTalkSelectionChanged(const FAcUiSelection&)
{
	RefreshTalkFocusButton();
	if (TalkFocusMenu->IsOpen())
	{
		RefreshTalkFocusMenu();
	}
}

int32 UAcChatWidget::GetTalkFocusChoice() const
{
	return TalkFocusChoice == INDEX_NONE || IsTalkFocusOffered(GetWorld(), GAcTalkFocusRows[TalkFocusChoice].Focus)
		? TalkFocusChoice : FindAllTalkFocus();
}

void UAcChatWidget::RefreshTalkFocusButton()
{
	FText Caption = LOCTEXT("FocusAll", "All");
	if (const int32 Choice = GetTalkFocusChoice(); Choice != INDEX_NONE)
	{
		const FTalkFocusRow& Row = GAcTalkFocusRows[Choice];
		Caption = Row.Caption;
		if (Row.Focus == ETalkFocus::Selected)
		{
			const FAcUiSelection* Selection = FindTalkSelection(BoundModel, FindAcRetailChatSocialModel(GetWorld()));
			Caption = FText::Format(LOCTEXT("TellCaption", "Tell: {0}"),
				Selection ? FText::FromString(Selection->Name) : Caption);
		}
	}
	if (!TalkFocusButton->GetLabel().EqualTo(Caption))
	{
		TalkFocusButton->SetLabel(Caption);
		TalkFocusButton->SetAccessibleLabel(FText::Format(LOCTEXT("ChooseTalkFocus", "Choose chat recipient. Current: {0}"), Caption));
	}
}

void UAcChatWidget::RefreshTalkFocusMenu()
{
	const UAcSocialModel* Social = FindAcRetailChatSocialModel(GetWorld());
	for (int32 Index = 0; Index < TalkFocusRows.Num(); ++Index)
	{
		UAcUiButton* Button = TalkFocusRows[Index];
		const FTalkFocusRow& Row = GAcTalkFocusRows[Index];
		const bool bEnabled = IsTalkFocusEnabled(Index, Social);
		Button->SetVisibility(IsTalkFocusOffered(GetWorld(), Row.Focus) ? ESlateVisibility::Visible
			: ESlateVisibility::Collapsed);
		Button->SetIsEnabled(bEnabled);
		Button->SetTooltip(bEnabled ? FText::GetEmpty() : Row.DisabledReason, true);
	}
}

void UAcChatWidget::ToggleRetailTalkFocus()
{
	if (!RetailHostedOn || !RetailWindow || !OriginalViewAppearance)
	{
		return;
	}
	if (RetailTalkPopupSurface && RetailHostedOn->IsHosted(*RetailTalkPopupSurface))
	{
		CloseRetailTalkFocus();
		return;
	}
	FIntRect HostBox(0, 0, 0, 0);
	FIntRect MenuBox(0, 0, 0, 0);
	if (!RetailWindow->FindElementRect(AcChatRetail::TalkFocusMenu, MenuBox) ||
		!RetailHostedOn->FindWindowBox(AcRetailUiWindow::MainChat, HostBox))
	{
		return;
	}
	if (!RetailTalkPopup)
	{
		RetailTalkPopup = OriginalViewAppearance->CreateRetailWindow(GAcRetailTalkLayout, GAcRetailTalkPopupKey);
	}
	if (!RetailTalkPopup)
	{
		return;
	}
	if (!RetailTalkPopupSurface)
	{
		RetailTalkPopupSurface = WidgetTree->ConstructWidget<UAcRetailWindowSurface>(
			UAcRetailWindowSurface::StaticClass(), TEXT("RetailTalkFocusPopup"));
		RetailTalkPopupSurface->TakeWidget();
		const TWeakObjectPtr<UAcChatWidget> WeakChat(this);
		RetailTalkPopupSurface->OnSlotPressed = [WeakChat](uint32 ListId, int32 Index)
		{
			if (UAcChatWidget* Chat = WeakChat.Get(); Chat && ListId == GAcRetailTalkList)
			{
				Chat->ChooseRetailTalkFocus(Chat->RetailTalkEntries.IsValidIndex(Index) ? Chat->RetailTalkEntries[Index] : INDEX_NONE);
			}
		};
	}

	TArray<FAcRetailListRow> Entries;
	Entries.Reserve(GAcTalkFocusRowCount);
	RetailTalkEntries.Reset();
	const UAcSocialModel* Social = FindAcRetailChatSocialModel(GetWorld());
	for (int32 Index = 0; Index < GAcTalkFocusRowCount; ++Index)
	{
		const FTalkFocusRow& Row = GAcTalkFocusRows[Index];
		if (!IsTalkFocusOffered(GetWorld(), Row.Focus))
		{
			continue;
		}
		RetailTalkEntries.Add(Index);
		FString Label = RetailTalkPopup->ResolveTableText(GAcRetailTalkTable, Row.RetailText);
		if (Row.Focus == ETalkFocus::Squelch)
		{
			Label += FindSquelchTargetName(BoundModel, Social);
		}
		FAcRetailListRow& Entry = Entries.AddDefaulted_GetRef();
		Entry.TemplateKey = GAcRetailTalkEntryKey;
		FAcRetailListField& Field = Entry.Fields.AddDefaulted_GetRef();
		Field.ElementId = GAcRetailTalkEntryKey;
		Field.Text = MoveTemp(Label);
		Entry.State = 1u;
		if (!IsTalkFocusEnabled(Index, Social))
		{
			Entry.State = GAcRetailTalkDisabled;
		}
		else if (Index == GetTalkFocusChoice())
		{
			Entry.State = GAcRetailTalkChecked;
		}
	}
	const FVector2D ExistingSize = RetailTalkPopup->GetBrush().ImageSize;
	const FIntPoint Origin = HostBox.Min + MenuBox.Min - FIntPoint(0, FMath::RoundToInt32(ExistingSize.Y));
	const FIntPoint Size(FMath::RoundToInt32(ExistingSize.X), GAcRetailTalkListHeight);
	RetailTalkPopup->SetLayoutList(GAcRetailTalkList, GAcRetailTalkLayout, Entries, INDEX_NONE);
	RetailTalkPopup->ResizeRoot(Size);
	RetailTalkPopupSurface->Bind(RetailTalkPopup);
	RetailHostedOn->HostDialog(*RetailTalkPopupSurface, Size, Origin);
	RetailTalkPopupSurface->Present();
	RetailWindow->SetHighlighted(AcChatRetail::TalkFocusMenu, true);
}

void UAcChatWidget::CloseRetailTalkFocus()
{
	if (RetailHostedOn && RetailTalkPopupSurface && RetailHostedOn->IsHosted(*RetailTalkPopupSurface))
	{
		RetailHostedOn->ReleaseWindow(*RetailTalkPopupSurface);
		RetailTalkPopupSurface->Bind(nullptr);
		if (RetailWindow)
		{
			RetailWindow->SetHighlighted(AcChatRetail::TalkFocusMenu, false);
		}
	}
}

void UAcChatWidget::DismissRetailTalkFocusOutside(const FVector2D& ScreenPosition)
{
	if (!RetailHostedOn || !RetailTalkPopupSurface || !RetailHostedOn->IsHosted(*RetailTalkPopupSurface) ||
		RetailTalkPopupSurface->GetCachedGeometry().IsUnderLocation(ScreenPosition))
	{
		return;
	}
	FIntRect MenuBox(0, 0, 0, 0);
	if (RetailWindow && RetailSurface && RetailWindow->FindElementRect(AcChatRetail::TalkFocusMenu, MenuBox))
	{
		const FIntPoint Pixel = RetailSurface->ToWindowPixel(RetailSurface->GetCachedGeometry(), ScreenPosition);
		if (MenuBox.Contains(Pixel))
		{
			return;
		}
	}
	CloseRetailTalkFocus();
}

void UAcChatWidget::ChooseRetailTalkFocus(int32 Index)
{
	if (RetailWindow && ChooseTalkFocus(Index, FindAcRetailChatSocialModel(GetWorld())))
	{
		CloseRetailTalkFocus();
	}
}

bool UAcChatWidget::ChooseTalkFocus(int32 Index, UAcSocialModel* Social)
{
	if (!IsTalkFocusEnabled(Index, Social))
	{
		return false;
	}
	const FTalkFocusRow& Row = GAcTalkFocusRows[Index];
	if (Row.Focus == ETalkFocus::Squelch)
	{
		Social->SquelchCharacter(FindSquelchTargetName(BoundModel, Social));
	}
	else
	{
		TalkFocusChoice = Index;
		RefreshRetailTalkFocus();
		if (TalkFocusButton)
		{
			RefreshTalkFocusButton();
		}
	}
	return true;
}

void UAcChatWidget::StepTalkFocus()
{
	UAcSocialModel* const Social = FindAcRetailChatSocialModel(GetWorld());
	const int32 Choice = GetTalkFocusChoice();
	const int32 From = Choice == INDEX_NONE ? FindAllTalkFocus() : Choice;
	for (int32 Step = 1; Step <= GAcTalkFocusRowCount; ++Step)
	{
		const int32 Index = (From + Step) % GAcTalkFocusRowCount;
		if (GAcTalkFocusRows[Index].Focus != ETalkFocus::Squelch && ChooseTalkFocus(Index, Social))
		{
			return;
		}
	}
}

void UAcChatWidget::RefreshRetailTalkFocus()
{
	const int32 Choice = GetTalkFocusChoice();
	if (RetailWindow && Choice != INDEX_NONE)
	{
		RetailWindow->SetTableText(GAcRetailTalkLabel, GAcRetailTalkTable, GAcTalkFocusRows[Choice].RetailCaption);
	}
}

FString UAcChatWidget::MakeTalkCommand(const FString& Text, uint32& OutRecipientId) const
{
	OutRecipientId = 0;
	const int32 Choice = GetTalkFocusChoice();
	if (Choice == INDEX_NONE)
	{
		return Text;
	}
	const FString Trimmed = Text.TrimStartAndEnd();
	if (Trimmed.IsEmpty() || Trimmed[0] == TEXT('/') || Trimmed[0] == TEXT('@') ||
		Trimmed[0] == TEXT(':') || Trimmed[0] == TEXT(';'))
	{
		return Text;
	}
	const FTalkFocusRow& Row = GAcTalkFocusRows[Choice];
	if (Row.Focus == ETalkFocus::Selected)
	{
		const FAcUiSelection* Selection = FindTalkSelection(BoundModel, FindAcRetailChatSocialModel(GetWorld()));
		if (!Selection)
		{
			return {};
		}
		OutRecipientId = static_cast<uint32>(Selection->SelectedIid);
		return FString::Printf(TEXT("/tell %s, %s"), *Selection->Name, *Trimmed);
	}
	return Row.Verb ? FString::Printf(TEXT("/%s %s"), Row.Verb, *Trimmed) : Text;
}

#undef LOCTEXT_NAMESPACE
