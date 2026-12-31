#include "AcChat.h"
#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"

#include "AcChatDomain.h"
#include "AcChatRetailSurface.h"
#include "AcChatTabs.h"
#include "AcRetailUiDomain.h"
#include "AcSettingsDomain.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcUiChat.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Framework/Application/SlateApplication.h"
#include "Engine/GameViewportClient.h"
#include "Engine/GameInstance.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "MattekarSettingsSubsystem.h"
#include "MattekarCursorSubsystem.h"
#include "UObject/UObjectIterator.h"
#include "Components/Border.h"

#define LOCTEXT_NAMESPACE "MattekarChat"

static FAutoConsoleCommandWithWorldAndArgs GCursorCertChatTextFixtureCmd(
	TEXT("ac.CursorCert.DumpChatTextFixture"),
	TEXT("Log a nonce-tagged visible production chat-entry center."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World)
		{
			const FString Nonce = Args.Num() > 0 ? Args[0] : TEXT("0");
			if (GEngine != nullptr)
			{
				for (const FWorldContext& Context : GEngine->GetWorldContexts())
				{
					if (Context.WorldType == EWorldType::PIE && Context.World() != nullptr)
					{
						World = Context.World();
						break;
					}
				}
			}
			for (TObjectIterator<UAcChatWidget> It; It; ++It)
			{
				UAcChatWidget* Widget = *It;
				FVector2D Position;
				bool bHovered = false;
				bool bLeaseActive = false;
				if (Widget != nullptr && !Widget->IsTemplate() &&
					Widget->GetWorld() == World &&
					Widget->GetCursorCertTextFixture(Position, bHovered, bLeaseActive))
				{
					UE_LOG(LogAcUi, Display,
						TEXT("AC_CURSOR_CERT_CHAT_TEXT_FIXTURE nonce=%s ok=1 x=%.0f y=%.0f hovered=%d lease=%d"),
						*Nonce, Position.X, Position.Y, bHovered ? 1 : 0,
						bLeaseActive ? 1 : 0);
					return;
				}
			}
			UE_LOG(LogAcUi, Warning,
				TEXT("AC_CURSOR_CERT_CHAT_TEXT_FIXTURE nonce=%s ok=0"), *Nonce);
		}));

/** The filters select any chat kind (the entry shows only on such a tab). */
static bool AcChatShowsAnyChatKind(TConstArrayView<FString> Filters)
{
	return AcChatTabs::SelectsAnyChat(Filters);
}

void UAcChatWidget::ConfigureChatWindow(UAcChatDomain* InOwner, FName InPanelId, EAcChatWindowRole InRole,
	const FString& InTabId)
{
	OwnerDomain = InOwner;
	HudPanelId = InPanelId;
	Role = InRole;
	TabId = InTabId;
}

FString UAcChatWidget::GetShownTabId() const
{
	const FString Shown = OwnerDomain != nullptr ? OwnerDomain->GetShownTabId(GetWindowKey()) : FString();
	// A drag's window (not yet a window of the domain's) shows its tab.
	return Shown.IsEmpty() && Role == EAcChatWindowRole::Detached ? TabId : Shown;
}

TArray<FString> UAcChatWidget::GetShownFilters() const
{
	const FAcLayoutChatTab* Tab = OwnerDomain != nullptr ? OwnerDomain->FindTab(GetShownTabId()) : nullptr;
	return Tab != nullptr ? Tab->Filters : TArray<FString>();
}

bool UAcChatWidget::IsPointOnTabStrip(const FVector2D& ScreenPosition) const
{
	return ChatTabs != nullptr && ChatTabs->IsVisible() && ChatTabs->IsPointOnStrip(ScreenPosition);
}

bool UAcChatWidget::IsWorldRoomAt(const FVector2D& ScreenPosition) const
{
	// While the HUD layout is unlocked the whole frame is the panel's drag.
	if (!bClassicTabRoom || ChatBody == nullptr || !ChatBody->GetCachedWidget().IsValid() || IsHudLayoutUnlocked())
	{
		return false;
	}
	if (ScreenPosition.Y >= ChatBody->GetCachedGeometry().GetAbsolutePosition().Y)
	{
		return false;
	}
	if (ChatTabs != nullptr && ChatTabs->IsVisible() && ChatTabs->FindTabAt(ScreenPosition) != INDEX_NONE)
	{
		return false;
	}
	const auto IsOn = [&ScreenPosition](const UButton* Button)
	{
		return Button != nullptr && Button->IsVisible() && Button->GetCachedWidget().IsValid() &&
			Button->GetCachedGeometry().IsUnderLocation(ScreenPosition);
	};
	return !IsOn(DetachedCloseButton) && !IsOn(AddButton);
}

bool UAcChatWidget::GetFrameScreenRect(FVector2D& OutOrigin, FVector2D& OutSize) const
{
	const UWidget* Frame = WidgetTree != nullptr ? WidgetTree->FindWidget(TEXT("ChatFrame")) : nullptr;
	if (Frame == nullptr || !Frame->GetCachedWidget().IsValid())
	{
		return false;
	}
	const FGeometry& Geometry = Frame->GetCachedGeometry();
	OutOrigin = FVector2D(Geometry.GetAbsolutePosition());
	OutSize = FVector2D(Geometry.GetAbsoluteSize());
	return OutSize.X > 0.0 && OutSize.Y > 0.0;
}

bool UAcChatWidget::BeginTellRecipient(const FString& Recipient, bool bFromRetailLog)
{
	const FString Trimmed = Recipient.TrimStartAndEnd();
	if (Role != EAcChatWindowRole::Primary || ChatEntry == nullptr || Trimmed.IsEmpty())
	{
		return false;
	}
	UpdateChrome();
	const TCHAR* Verb = bFromRetailLog ? TEXT("@tell") : TEXT("/tell");
	LastFittingEntry = FText::FromString(FString::Printf(TEXT("%s %s, "), Verb, *Trimmed));
	TellPrefill = LastFittingEntry.ToString();
	ChatEntry->SetText(LastFittingEntry);
	if (bFromRetailLog)
	{
		RevealForCompose();
		ChatEntry->SetKeyboardFocus();
		NoteComposeFocus();
		if (UAcUiTextField* Field = Cast<UAcUiTextField>(ChatEntry))
		{
			Field->MoveCaretToEnd();
		}
	}
	else
	{
		FocusEntryUnchecked();
	}
	return true;
}

void UAcChatWidget::DropUntouchedTell()
{
	if (ChatEntry && !TellPrefill.IsEmpty() && ChatEntry->GetText().ToString() == TellPrefill)
	{
		LastFittingEntry = FText::GetEmpty();
		ChatEntry->SetText(LastFittingEntry);
	}
	TellPrefill.Reset();
}

bool UAcChatWidget::FocusEntry()
{
	if (ChatEntry == nullptr || !ChatEntry->IsVisible() || !(IsEffectivelyShown() || IsRetailWindowHosted()))
	{
		return false;
	}
	if (ChatEntry->HasKeyboardFocus())
	{
		return true;
	}
	if (IsOtherTextEntryFocused())
	{
		return false;
	}
	// Keyboard focus alone: the key's input mode change (FocusEntryUnchecked) releases the mouse
	// lock, a ::ClipCursor(nullptr) on the next tick that would free another application's clip.
	// Focus off the game viewport is all the pointer ops need: its cursor query shows the cursor.
	RevealForCompose();
	ChatEntry->SetKeyboardFocus();
	NoteComposeFocus();
	return true;
}

bool UAcChatWidget::IsChatEntryFocused() const
{
	const bool bRetailHosted = IsRetailWindowHosted();
	if (ChatEntry && ChatEntry->IsVisible() && ChatEntry->HasKeyboardFocus() &&
		(bRetailHosted || IsEffectivelyShown()))
	{
		return true;
	}
	if (bRetailHosted)
	{
		for (const UAcChatRetailSurface* Surface : RetailFloatingSurfaces)
		{
			if (Surface && Surface->AdoptedEntry && Surface->AdoptedEntry->HasKeyboardFocus())
			{
				return true;
			}
		}
	}
	return false;
}

bool UAcChatWidget::CanOpenEntryForStartKey() const
{
	return Role == EAcChatWindowRole::Primary && ChatEntry != nullptr && ChatEntry->IsVisible() &&
		(IsEffectivelyShown() || IsRetailWindowHosted()) && !ChatEntry->HasKeyboardFocus() && !IsOtherTextEntryFocused();
}

bool UAcChatWidget::OpenEntryForStartKey(TCHAR Character)
{
	if (!CanOpenEntryForStartKey())
	{
		return false;
	}
	// The draft stays (the user's call, C9-3): the key's character is typed after it.
	if (Character != 0)
	{
		ChatEntry->SetText(FText::FromString(ChatEntry->GetText().ToString() + Character));
	}
	FocusEntryUnchecked();
	if (UAcUiTextField* Field = Cast<UAcUiTextField>(ChatEntry))
	{
		Field->MoveCaretToEnd();
	}
	return true;
}

void UAcChatWidget::FocusEntryUnchecked()
{
	RevealForCompose();
	if (APlayerController* Controller = GetOwningPlayer())
	{
		FInputModeGameAndUI InputMode;
		InputMode.SetWidgetToFocus(ChatEntry->TakeWidget());
		InputMode.SetHideCursorDuringCapture(false);
		Controller->SetInputMode(InputMode);
	}
	ChatEntry->SetKeyboardFocus();
	NoteComposeFocus();
}

bool UAcChatWidget::GetCursorCertTextFixture(
	FVector2D& OutScreenPosition, bool& bOutHovered, bool& bOutLeaseActive) const
{
	bOutHovered = ChatEntry != nullptr && ChatEntry->IsHovered();
	bOutLeaseActive = bCursorVisibilityLeaseActive;
	if (Role != EAcChatWindowRole::Primary || ChatEntry == nullptr)
	{
		return false;
	}
	const TSharedPtr<SWidget> Widget = ChatEntry->GetCachedWidget();
	if (!Widget.IsValid() || !Widget->GetVisibility().IsHitTestVisible())
	{
		return false;
	}
	const FGeometry Geometry = ChatEntry->GetCachedGeometry();
	const FVector2D Size = Geometry.GetLocalSize();
	if (Size.X < 4.0f || Size.Y < 4.0f)
	{
		return false;
	}
	OutScreenPosition = Geometry.LocalToAbsolute(Size * 0.5f);
	return true;
}

void UAcChatWidget::ApplyEntryPlaceholder()
{
	if (UAcUiTextField* Field = Cast<UAcUiTextField>(ChatEntry))
	{
		Field->SetPlaceholder(AcShellGamepad::ForDevice(LOCTEXT("EntryPlaceholder", "Enter to Chat"),
			LOCTEXT("EntryPlaceholderPad", "Chat")));
	}
}

void UAcChatWidget::NativeConstruct()
{
	Super::NativeConstruct();
	ApplyEntryPlaceholder();
	AcShellGamepad::FollowDevice(*this, [this]()
	{
		ApplyEntryPlaceholder();
		RefreshText(bLogFollowsEnd);
	});
	if (HudPanelId.IsNone())
	{
		HudPanelId = TEXT("Chat");
	}
	if (USizeBox* Frame = Cast<USizeBox>(WidgetTree->FindWidget(TEXT("ChatFrame"))))
	{
		SetHudResizableRoot(Frame, FVector2D(320.0f, 180.0f));
	}
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	// Chat is sent through the model; what the view shows is the domain's log and tabs (ADR 0046 P3).
	BoundModel = GetUiModel();
	if (BoundModel && TalkFocusButton)
	{
		BoundModel->OnSelectionChanged.AddUniqueDynamic(this, &UAcChatWidget::HandleTalkSelectionChanged);
	}
	if (OwnerDomain != nullptr)
	{
		OwnerDomain->OnChatLine().RemoveAll(this);
		OwnerDomain->OnChatLine().AddUObject(this, &UAcChatWidget::HandleChatLogLine);
		OwnerDomain->OnTabsChanged().RemoveAll(this);
		OwnerDomain->OnTabsChanged().AddUObject(this, &UAcChatWidget::SyncFromDomain);
		OwnerDomain->OnChatColorsChanged().RemoveAll(this);
		OwnerDomain->OnChatColorsChanged().AddUObject(this, &UAcChatWidget::HandleChatColorsChanged);
	}
	if (ChatEntry != nullptr)
	{
		ChatEntry->OnTextCommitted.AddUniqueDynamic(this, &UAcChatWidget::HandleTextCommitted);
		ChatEntry->OnTextChanged.AddUniqueDynamic(this, &UAcChatWidget::HandleEntryTextChanged);
	}
	if (ChatScroll != nullptr)
	{
		ChatScroll->OnUserScrolled.AddUniqueDynamic(this, &UAcChatWidget::HandleLogScrolled);
		ApplyScrollBarTheme();
		// #2475 S3: the log keeps its bar's room, so its lines keep their width when it starts to scroll.
		KeepScrollBarRoom(*ChatScroll);
	}
	if (ChatTabs != nullptr)
	{
		ChatTabs->OnTabSelected.AddUniqueDynamic(this, &UAcChatWidget::HandleTabSelected);
		ChatTabs->OnTabContextRequested().RemoveAll(this);
		ChatTabs->OnTabDragStarted().RemoveAll(this);
		ChatTabs->OnTabDragMoved().RemoveAll(this);
		ChatTabs->OnTabDragReleased().RemoveAll(this);
		ChatTabs->OnTabDragCancelled().RemoveAll(this);
		if (OwnerDomain != nullptr)
		{
			ChatTabs->OnTabContextRequested().AddUObject(this, &UAcChatWidget::HandleTabContextRequested);
			ChatTabs->OnTabDragStarted().AddUObject(this, &UAcChatWidget::HandleTabDragStarted);
			ChatTabs->OnTabDragMoved().AddUObject(this, &UAcChatWidget::HandleTabDragMoved);
			ChatTabs->OnTabDragReleased().AddUObject(this, &UAcChatWidget::HandleTabDragReleased);
			ChatTabs->OnTabDragCancelled().AddUObject(this, &UAcChatWidget::HandleTabDragCancelled);
		}
		// Every chat window's tabs drag: out into windows of their own, onto any strip, or (a main tab) the window.
		ChatTabs->SetTabsDraggable(OwnerDomain != nullptr);
	}
	if (DetachedCloseButton != nullptr)
	{
		DetachedCloseButton->OnClicked.AddUniqueDynamic(this, &UAcChatWidget::HandleDetachedCloseClicked);
		// Faded until the pointer comes over the window (review C9-1).
		ReturnOpacity = ReturnFadedOpacity;
		DetachedCloseButton->SetRenderOpacity(ReturnOpacity);
	}
	// The log's colours follow a contrast toggle or a theme reload.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
	{
		PaintLogLines();
		ApplyPanelInset();
		if (ApplyScrollBarTheme() && ChatScroll != nullptr)
		{
			KeepScrollBarRoom(*ChatScroll);
			RequestLayoutSettle();
		}
	});
	ApplyPanelInset();
	LastShownTabId.Reset();
	SyncFromDomain();
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UMattekarSettingsSubsystem* Settings =
			GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
		{
			Settings->RegisterEscapeDismissable(this);
		}
	}
}

void UAcChatWidget::NativeDestruct()
{
	CloseMenus();
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	UpdateCursorVisibilityLease(false);
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UMattekarSettingsSubsystem* Settings =
			GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
		{
			Settings->UnregisterEscapeDismissable(this);
		}
	}
	if (OwnerDomain != nullptr)
	{
		OwnerDomain->OnChatLine().RemoveAll(this);
		OwnerDomain->OnTabsChanged().RemoveAll(this);
		OwnerDomain->OnChatColorsChanged().RemoveAll(this);
	}
	if (BoundModel && TalkFocusButton)
	{
		BoundModel->OnSelectionChanged.RemoveDynamic(this, &UAcChatWidget::HandleTalkSelectionChanged);
	}
	BoundModel = nullptr;
	if (ChatEntry != nullptr)
	{
		ChatEntry->OnTextCommitted.RemoveDynamic(this, &UAcChatWidget::HandleTextCommitted);
		ChatEntry->OnTextChanged.RemoveDynamic(this, &UAcChatWidget::HandleEntryTextChanged);
	}
	if (ChatScroll != nullptr)
	{
		ChatScroll->OnUserScrolled.RemoveDynamic(this, &UAcChatWidget::HandleLogScrolled);
	}
	if (ChatTabs != nullptr)
	{
		ChatTabs->OnTabSelected.RemoveDynamic(this, &UAcChatWidget::HandleTabSelected);
		ChatTabs->OnTabContextRequested().RemoveAll(this);
		ChatTabs->OnTabDragStarted().RemoveAll(this);
		ChatTabs->OnTabDragMoved().RemoveAll(this);
		ChatTabs->OnTabDragReleased().RemoveAll(this);
		ChatTabs->OnTabDragCancelled().RemoveAll(this);
	}
	if (DetachedCloseButton != nullptr)
	{
		DetachedCloseButton->OnClicked.RemoveDynamic(this, &UAcChatWidget::HandleDetachedCloseClicked);
	}
	Super::NativeDestruct();
}

bool UAcChatWidget::DismissForEscape()
{
	if (ChatEntry == nullptr ||
		(!ChatEntry->HasKeyboardFocus() &&
		 !ChatEntry->HasUserFocusedDescendants(GetOwningPlayer())))
	{
		return false;
	}
	if (APlayerController* Controller = GetOwningPlayer())
	{
		FInputModeGameAndUI InputMode;
		InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		InputMode.SetHideCursorDuringCapture(false);
		Controller->SetInputMode(InputMode);
	}
	FSlateApplication::Get().SetAllUserFocusToGameViewport();
	return true;
}

void UAcChatWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	// Text focus owns keyboard routing, not the pointer shape. Keep the text cursor
	// scoped to the entry's hover bounds so it cannot stick over the rest of the HUD.
	UpdateCursorVisibilityLease(ChatEntry != nullptr && ChatEntry->IsHovered());
	if (bFocusRenameField && RenameField != nullptr && RenameMenu != nullptr && RenameMenu->IsOpen() &&
		RenameField->GetCachedWidget().IsValid())
	{
		// The menu builds its content when it presents: the field takes the keyboard once it exists.
		bFocusRenameField = false;
		RenameField->SetKeyboardFocus();
	}
	TickLogSelectionScroll(InDeltaTime);
	FollowLogEnd();
	if (LogColumnWidth >= 1.0f && !IsLayoutSettleEnabled())
	{
		// The settle diagnostic was switched off: the lines' known width goes (GiveLogLinesColumnWidth).
		GiveLogLinesColumnWidth();
	}
	if (Role == EAcChatWindowRole::Detached && FSlateApplication::IsInitialized())
	{
		UpdateReturnFade(FSlateApplication::Get().GetCursorPos(), InDeltaTime);
	}
	TickWindowFollow();
	TickChatKeyActions();
	TickComposeReveal();
	if (bAwaitEnterRelease)
	{
		bAwaitEnterRelease = false;
		return;
	}
	APlayerController* Controller = GetOwningPlayer();
	if (Controller != nullptr && OwnerDomain != nullptr &&
		ChatEntry != nullptr && ChatEntry->IsVisible() &&
		!ChatEntry->HasKeyboardFocus() && !IsOtherTextEntryFocused() &&
		OwnerDomain->ConsumeInputAction(TEXT("ui.chat_focus")))
	{
		FocusEntryUnchecked();
	}
}

void UAcChatWidget::HandleChatLogLine(const FAcChatLogLine& Line)
{
	AppendRetailLine(Line);
	if (Line.ShowsIn(GetShownTabId(), GetShownFilters()))
	{
		RefreshText(bLogFollowsEnd);
	}
	// The domain counted the line on the tabs that show it and are not on view.
	UpdateChrome();
}

void UAcChatWidget::SyncFromDomain()
{
	if (OwnerDomain == nullptr)
	{
		StripTabIds.Reset();
	}
	else
	{
		StripTabIds = OwnerDomain->GetWindowTabIds(GetWindowKey());
		if (StripTabIds.IsEmpty() && Role == EAcChatWindowRole::Detached)
		{
			// A drag's window: the dragged tab alone.
			StripTabIds = {TabId};
		}
	}
	// A menu whose tab is gone (removed, or a profile push) closes.
	if (!MenuTabId.IsEmpty() && (OwnerDomain == nullptr || OwnerDomain->FindTab(MenuTabId) == nullptr))
	{
		CloseMenus();
	}
	UpdateChrome();
	const FString Shown = GetShownTabId();
	const bool bTabChanged = Shown != LastShownTabId;
	LastShownTabId = Shown;
	if (bTabChanged)
	{
		// The retail logs have their own lines. Only the Remastered selection follows these tabs.
		ClearRemasteredLogSelection();
	}
	RefreshText(bTabChanged || bLogFollowsEnd);
}

void UAcChatWidget::HandleTabSelected(int32 TabIndex)
{
	if (OwnerDomain != nullptr && StripTabIds.IsValidIndex(TabIndex))
	{
		OwnerDomain->SelectTab(StripTabIds[TabIndex]);
	}
}

void UAcChatWidget::HandleTabDragStarted(int32 TabIndex, const FVector2D& ScreenPosition)
{
	if (OwnerDomain != nullptr && StripTabIds.IsValidIndex(TabIndex))
	{
		OwnerDomain->BeginTabDrag(*this, StripTabIds[TabIndex], ScreenPosition);
	}
}

void UAcChatWidget::HandleTabDragMoved(int32 TabIndex, const FVector2D& ScreenPosition)
{
	(void)TabIndex;
	if (OwnerDomain != nullptr)
	{
		OwnerDomain->UpdateTabDrag(ScreenPosition);
	}
}

void UAcChatWidget::HandleTabDragReleased(int32 TabIndex, const FVector2D& ScreenPosition, int32 InsertIndex)
{
	// The domain reads where it landed itself: any chat window's strip is a target, whichever strip it left.
	(void)TabIndex;
	(void)InsertIndex;
	if (OwnerDomain != nullptr)
	{
		OwnerDomain->EndTabDrag(ScreenPosition);
	}
}

void UAcChatWidget::HandleTabDragCancelled(int32 TabIndex)
{
	(void)TabIndex;
	if (OwnerDomain != nullptr)
	{
		OwnerDomain->CancelTabDrag();
	}
}

bool UAcChatWidget::GetTabScreenOrigin(const FString& InTabId, FVector2D& OutOrigin) const
{
	const int32 Index = StripTabIds.IndexOfByKey(InTabId);
	const UWidget* Tab = ChatTabs != nullptr ? ChatTabs->GetTabButton(Index) : nullptr;
	if (Tab == nullptr || !Tab->GetCachedWidget().IsValid())
	{
		return false;
	}
	const FGeometry& Geometry = Tab->GetCachedGeometry();
	OutOrigin = FVector2D(Geometry.GetAbsolutePosition());
	return Geometry.GetLocalSize().X > 0.0;
}

int32 UAcChatWidget::FindTabInsertIndex(const FVector2D& ScreenPosition) const
{
	return ChatTabs != nullptr && ChatTabs->IsVisible() ? ChatTabs->FindInsertIndex(ScreenPosition) : INDEX_NONE;
}

int32 UAcChatWidget::UpdateTabInsertMarker(const FVector2D& ScreenPosition)
{
	return ChatTabs != nullptr && ChatTabs->IsVisible() ? ChatTabs->UpdateInsertMarker(ScreenPosition) : INDEX_NONE;
}

void UAcChatWidget::ClearTabInsertMarker()
{
	if (ChatTabs != nullptr)
	{
		ChatTabs->ClearInsertMarker();
	}
}

void UAcChatWidget::BeginTabDragFeedback(const FString& InTabId)
{
	if (ChatTabs != nullptr)
	{
		ChatTabs->BeginTabDragFeedback(StripTabIds.IndexOfByKey(InTabId));
	}
}

void UAcChatWidget::EndTabDragFeedback()
{
	if (ChatTabs != nullptr)
	{
		ChatTabs->EndTabDragFeedback();
	}
}

bool UAcChatWidget::GetFollowGrabOrigin(FVector2D& OutOrigin) const
{
	return StripTabIds.Num() > 0 && GetTabScreenOrigin(StripTabIds[0], OutOrigin);
}

void UAcChatWidget::HandleTabContextRequested(int32 TabIndex, const FVector2D& ScreenPosition)
{
	if (StripTabIds.IsValidIndex(TabIndex))
	{
		OpenTabMenu(StripTabIds[TabIndex], ScreenPosition);
	}
}

#if !UE_BUILD_SHIPPING
/** Review captures: show the return control as if the pointer were over its window (tooling cannot place the OS cursor). */
static TAutoConsoleVariable<int32> CVarChatReturnShownAsHovered(
	TEXT("ac.Chat.ReturnShownAsHovered"), 0,
	TEXT("1: a detached chat window's return control shows as while the pointer is over the window (captures)."),
	ECVF_Default);
#endif

void UAcChatWidget::UpdateReturnFade(const FVector2D& Pointer, float DeltaSeconds)
{
	if (DetachedCloseButton == nullptr)
	{
		return;
	}
	FVector2D Origin = FVector2D::ZeroVector;
	FVector2D Size = FVector2D::ZeroVector;
	const bool bNear = GetFrameScreenRect(Origin, Size) && Pointer.X >= Origin.X && Pointer.Y >= Origin.Y &&
		Pointer.X < Origin.X + Size.X && Pointer.Y < Origin.Y + Size.Y;
	bool bShownNear = bNear;
#if !UE_BUILD_SHIPPING
	bShownNear |= CVarChatReturnShownAsHovered.GetValueOnGameThread() != 0;
#endif
	const float Target = bShownNear ? 1.0f : ReturnFadedOpacity;
	ReturnOpacity = FMath::FInterpConstantTo(ReturnOpacity, Target, FMath::Max(DeltaSeconds, 0.0f),
		(1.0f - ReturnFadedOpacity) / ReturnFadeSeconds);
	DetachedCloseButton->SetRenderOpacity(ReturnOpacity);
}

void UAcChatWidget::HandleDetachedCloseClicked()
{
	if (OwnerDomain != nullptr && Role == EAcChatWindowRole::Detached)
	{
		// The whole window: each of its tabs returns to Chat (a tab's menu returns one).
		OwnerDomain->ReturnWindow(TabId);
	}
}

void UAcChatWidget::HandleEntryTextChanged(const FText& Text)
{
	// The draft stays editable when changing focus or losing a tell target.
	if (UAcUiModel::ChatCommandFits(Text.ToString()))
	{
		LastFittingEntry = Text;
		return;
	}
	if (ChatEntry != nullptr)
	{
		// Refuse the whole edit: typing stops at the cap and a paste that would pass it pastes nothing.
		ChatEntry->SetText(LastFittingEntry);
	}
}

FReply UAcChatWidget::NativeOnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();
	if ((Key == EKeys::Up || Key == EKeys::Down) && OwnerDomain != nullptr && ChatEntry != nullptr &&
		ChatEntry->HasKeyboardFocus())
	{
		// The entry's keys, never the game's: Up recalls the previous line sent, Down the next, then the draft.
		RecallLine(Key == EKeys::Up);
		return FReply::Handled();
	}
	return Super::NativeOnPreviewKeyDown(InGeometry, InKeyEvent);
}

bool UAcChatWidget::RecallLine(bool bOlder)
{
	FString Recalled;
	if (!OwnerDomain || !ChatEntry || !OwnerDomain->RecallChatHistory(bOlder, ChatEntry->GetText().ToString(), Recalled))
	{
		return false;
	}
	ChatEntry->SetText(FText::FromString(Recalled));
	if (UAcUiTextField* Field = Cast<UAcUiTextField>(ChatEntry))
	{
		Field->MoveCaretToEnd();
	}
	return true;
}

void UAcChatWidget::ScrollLog(float Views)
{
	if (!ChatScroll)
	{
		return;
	}
	const float View = static_cast<float>(ChatScroll->GetCachedGeometry().GetLocalSize().Y);
	const float Offset = FMath::Clamp(ChatScroll->GetScrollOffset() + Views * View, 0.0f, ChatScroll->GetScrollOffsetOfEnd());
	ChatScroll->SetScrollOffset(Offset);
	HandleLogScrolled(Offset);
}

void UAcChatWidget::HandleTextCommitted(const FText& Text, ETextCommit::Type CommitMethod)
{
	// Sent, cleared or left: the next Up starts from the newest line again.
	if (OwnerDomain != nullptr)
	{
		OwnerDomain->EndChatHistoryRecall();
	}
	if (CommitMethod != ETextCommit::OnEnter)
	{
		return;
	}
	if (ChatEntry)
	{
		SubmitChatEntry(*ChatEntry, Text);
	}
}

bool UAcChatWidget::SubmitChatEntry(UEditableTextBox& Entry, const FText& Text)
{
	// Enter hands the keyboard back to gameplay, sent or not, unless Stay in Chat Mode keeps it: the entry's own
	// commit clears keyboard focus, so an empty or refused line would otherwise leave
	// nothing focused until the player clicked the world. Only a sent line clears the draft.
	// Retail's own layout commands (@saveui, @loadui, @lockui, ...) stay with the retail UI Original View hosts
	// (UAcRetailUiDomain::HandleLayoutCommand); the layout files never reach the server or the retail client.
	const FString Draft = Text.ToString();
	const bool bMainEntry = &Entry == ChatEntry.Get();
	// Floating entries use local speech for plain drafts independently of the main talk focus (re/wire/ui-chat.md).
	uint32 RecipientId = 0;
	const FString Command = bMainEntry ? MakeChatSubmission(Draft, RecipientId) : Draft;
	const bool bSubmitted = HandleLocalChatCommand(Entry, Draft)
		|| (RetailHostedOn && RetailHostedOn->HandleLayoutCommand(Draft))
		|| HandleModChatCommand(Draft)
		|| (BoundModel && BoundModel->SendChatWithRecipient(Command, RecipientId));
	if (bSubmitted)
	{
		if (bMainEntry && OwnerDomain)
		{
			// What the player typed, before SendChat's own prefixing (review C9-5).
			OwnerDomain->RecordSentChat(Draft);
		}
		if (bMainEntry)
		{
			LastFittingEntry = FText::GetEmpty();
			TellPrefill.Reset();
		}
		Entry.SetText(FText::GetEmpty());
	}
	// Stay in Chat Mode keeps the entry focused after Enter, sent or not (ChatInterface::HandleEnterKey): the
	// commit then leaves the keyboard where it is (the edit box clears focus after this handler returns).
	const bool bStayInChat = IsStayInChatModeOn();
	Entry.SetClearKeyboardFocusOnCommit(!bStayInChat);
	if (!bStayInChat)
	{
		RestoreChatEntryFocusToGameplay();
	}
	return bSubmitted;
}

bool UAcChatWidget::HandleModChatCommand(const FString& Draft) const
{
	UAcUiChat* ModChat = BoundModel ? BoundModel->GetChat() : nullptr;
	if (!ModChat && OwnerDomain)
	{
		ModChat = OwnerDomain->GetModChatForTesting();
	}
	return ModChat != nullptr && ModChat->TryDispatchTypedCommand(Draft);
}

bool UAcChatWidget::IsStayInChatModeOn() const
{
	// A Character page option, so only Original View, whose retail UI shows the page, reads it: the retail UI host is
	// set for the whole of Original View, also while the retail chat window is hidden and the native entry stands in.
	static constexpr uint32 StayInChatModeOptionId = 11u;
	const UWorld* World = RetailUiHost ? GetWorld() : nullptr;
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcSettingsDomain* Settings = Bridge ? Bridge->GetDomain<UAcSettingsDomain>() : nullptr;
	bool bEnabled = false;
	return Settings && Settings->ReadPlayerOption(StayInChatModeOptionId, bEnabled) && bEnabled;
}

void UAcChatWidget::RestoreChatEntryFocusToGameplay()
{
	if (APlayerController* Controller = GetOwningPlayer())
	{
		bAwaitEnterRelease = true;
		FInputModeGameAndUI InputMode;
		InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		InputMode.SetHideCursorDuringCapture(false);
		Controller->SetInputMode(InputMode);
		if (UWorld* World = Controller->GetWorld())
		{
			if (UGameViewportClient* Viewport = World->GetGameViewport())
			{
				UAcBridgeInput::RestoreGameplayMouseCapture(*Viewport);
				Viewport->SetHideCursorDuringCapture(false);
			}
		}
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
}

FString UAcChatWidget::MakeChatSubmission(const FString& Draft, uint32& OutRecipientId) const
{
	FString Command = MakeTalkCommand(Draft, OutRecipientId);
	if (!UAcUiModel::ChatCommandFits(Command))
	{
		OutRecipientId = 0;
		return {};
	}
	return Command;
}

void UAcChatWidget::UpdateCursorVisibilityLease(bool bVisible)
{
	if (bCursorVisibilityLeaseActive == bVisible) return;
	UGameInstance* GameInstance = GetGameInstance();
	UMattekarCursorSubsystem* CursorSubsystem = GameInstance != nullptr
		? GameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr;
	if (CursorSubsystem == nullptr) return;
	if (bVisible)
	{
		CursorSubsystem->SetRoleLease(TEXT("chat.entry"), AC_CURSOR_ROLE_TEXT, 600);
		CursorSubsystem->SetVisibilityLease(TEXT("chat.entry"), true, 600);
	}
	else
	{
		CursorSubsystem->ClearVisibilityLease(TEXT("chat.entry"));
		CursorSubsystem->ClearRoleLease(TEXT("chat.entry"));
	}
	bCursorVisibilityLeaseActive = bVisible;
}

void UAcChatWidget::UpdateChrome()
{
	if (ChatTabs != nullptr && OwnerDomain != nullptr)
	{
		TArray<FText> Labels;
		for (const FString& Id : StripTabIds)
		{
			const FAcLayoutChatTab* Tab = OwnerDomain->FindTab(Id);
			Labels.Add(FText::FromString(Tab != nullptr ? Tab->Name : Id));
		}
		if (!Labels.IsEmpty())
		{
			ChatTabs->SetLabels(Labels);
			ChatTabs->SetSelectedIndex(FMath::Max(0, StripTabIds.IndexOfByKey(GetShownTabId())));
			for (int32 Index = 0; Index < StripTabIds.Num(); ++Index)
			{
				// The tab on view counts nothing; another shows how many lines it has not shown yet.
				const int32 Unread = OwnerDomain->GetUnreadCount(StripTabIds[Index]);
				ChatTabs->SetTabCount(Index, Unread > 0 ? Unread : -1);
				// An unread tell also marks its tab until the tab is viewed.
				ChatTabs->SetTabAlert(Index, OwnerDomain->HasTellAlert(StripTabIds[Index]));
			}
		}
	}
	if (ChatEntry != nullptr)
	{
		// Retail owns its main entry independently of the Remastered tab's filters.
		const bool bShowsEntry = Role == EAcChatWindowRole::Primary && (RetailWindow.IsValid() || !OwnerDomain ||
			AcChatShowsAnyChatKind(GetShownFilters()));
		ChatEntry->SetVisibility(bShowsEntry ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		if (ChatEntryRow)
		{
			const bool bShowsRow = bShowsEntry && !RetailWindow;
			ChatEntryRow->SetVisibility(bShowsRow ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
			if (bShowsRow)
			{
				RefreshTalkFocusButton();
			}
			else
			{
				TalkFocusMenu->Close();
			}
		}
	}
	if (DetachedCloseButton != nullptr)
	{
		DetachedCloseButton->SetVisibility(Role == EAcChatWindowRole::Detached ? ESlateVisibility::Visible
			: ESlateVisibility::Collapsed);
		if (UAcUiButton* Return = Cast<UAcUiButton>(DetachedCloseButton))
		{
			const FAcLayoutChatTab* Tab = OwnerDomain != nullptr ? OwnerDomain->FindTab(TabId) : nullptr;
			Return->SetAccessibleLabel(StripTabIds.Num() > 1
				? FText::Format(LOCTEXT("ReturnTabs", "Return These {0} Tabs to Chat"), StripTabIds.Num())
				: FText::Format(LOCTEXT("ReturnTab", "Return {0} to Chat"), FText::FromString(Tab != nullptr ? Tab->Name : TabId)));
		}
	}
}

bool UAcChatWidget::IsOtherTextEntryFocused() const
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	return Focused.IsValid() && Focused->GetTypeAsString().Contains(TEXT("EditableText"));
}

#undef LOCTEXT_NAMESPACE
