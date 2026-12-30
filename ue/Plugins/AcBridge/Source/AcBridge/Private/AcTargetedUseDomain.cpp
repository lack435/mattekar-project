#include "AcTargetedUseDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeCrafting.h"
#include "AcNativeCraftingState.h"
#include "AcNativeSessionTypes.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCraftingDomain.h"
#include "AcCore/AcUiDialog.h"
#include "AcCursorDomain.h"
#include "AcFrameContext.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcTargetedUse.h"
#include "AcInventoryWidget.h"
#include "AcInventoryWidgetParts.h"
#include "AcLegacyViewDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailDialogSurface.h"
#include "AcRetailExaminationDomain.h"
#include "AcRetailUiDomain.h"
#include "AcUiInventoryModel.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "MattekarCursorSubsystem.h"
#include "MattekarSettingsSubsystem.h"
#include "Templates/UnrealTemplate.h"
#include "ac_bridge_protocol.h"

#define LOCTEXT_NAMESPACE "MattekarTargetedUse"

/** Above the item slots (500), the world hover (400) and the UI (600); below a drag (700). */
static constexpr int32 TargetedUseCursorPriority = 650;
static const FName TargetedUseCursorOwner(TEXT("cursor.targeted_use"));
/** How long after a pick its trailing second click (a double-click habit) is swallowed. */
static constexpr double TrailingClickSeconds = 0.5;

/** Every press while target mode is armed, before anything under the pointer sees it. */
class FAcTargetedUsePressWatcher final : public IInputProcessor
{
public:
	explicit FAcTargetedUsePressWatcher(UAcTargetedUseDomain& InDomain)
		: Domain(&InDomain)
	{
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override
	{
		(void)DeltaTime;
		(void)SlateApp;
		(void)Cursor;
	}

	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		(void)SlateApp;
		Note(MouseEvent);
		// The press goes on to whatever is under it: a slot's click or the world's picks the target.
		return false;
	}

	virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		(void)SlateApp;
		Note(MouseEvent);
		return false;
	}

	virtual const TCHAR* GetDebugName() const override { return TEXT("AcTargetedUsePressWatcher"); }

private:
	void Note(const FPointerEvent& MouseEvent)
	{
		if (UAcTargetedUseDomain* Armed = Domain.Get())
		{
			Armed->NotePress(MouseEvent.GetScreenSpacePosition(), MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton);
		}
	}

	TWeakObjectPtr<UAcTargetedUseDomain> Domain;
};

void UAcTargetedUseDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	if (UAcInventoryDomain* InventoryDomain = Owner.GetInventoryDomain())
	{
		ConnectForTesting(*InventoryDomain);
	}
	if (UGameInstance* GameInstance = Owner.GetWorld() != nullptr ? Owner.GetWorld()->GetGameInstance() : nullptr)
	{
		CursorSubsystem = GameInstance->GetSubsystem<UMattekarCursorSubsystem>();
		SettingsSubsystem = GameInstance->GetSubsystem<UMattekarSettingsSubsystem>();
	}
}

void UAcTargetedUseDomain::ConnectForTesting(UAcInventoryDomain& InInventory)
{
	Inventory = &InInventory;
	Inventory->SetTargetedUse(this);
	if (UAcUiInventoryModel* Model = Inventory->GetModel())
	{
		Model->OnOperationResult.AddUniqueDynamic(this, &UAcTargetedUseDomain::HandleInventoryOperationResult);
	}
}

void UAcTargetedUseDomain::Deinitialize()
{
	OnBridgeLost();
	if (Inventory != nullptr)
	{
		if (UAcUiInventoryModel* Model = Inventory->GetModel())
		{
			Model->OnOperationResult.RemoveDynamic(this, &UAcTargetedUseDomain::HandleInventoryOperationResult);
		}
		if (Inventory->GetTargetedUse() == this)
		{
			Inventory->SetTargetedUse(nullptr);
		}
	}
	Inventory = nullptr;
	CursorSubsystem = nullptr;
	SettingsSubsystem = nullptr;
	Subsystem = nullptr;
}

void UAcTargetedUseDomain::OnBridgeLost()
{
	if (State == EState::Armed)
	{
		Disarm();
	}
	ClearConfirmation();
	const bool bWasAskingProtected = State == EState::AskingProtected;
	State = EState::Idle;
	if (bWasAskingProtected)
	{
		WithdrawQuestion(AcInventoryWidgetParts::TargetUseForcePromptKey);
	}
	SourceIid = 0;
	TargetIid = 0;
	PendingRequestId = 0u;
	TrailingIid = 0;
	bTrailingWorld = false;
	LastConfirmationGeneration = 0u;
}

bool UAcTargetedUseDomain::Begin(int64 InSourceIid, EAcTargetMode ItemMode)
{
	UAcUiInventoryModel* Model = Inventory != nullptr ? Inventory->GetModel() : nullptr;
	FAcUiInventoryItem Source;
	// Retail ignores a Use while the player can't make an inventory request; so does target mode.
	if (State != EState::Idle || Model == nullptr || !Model->IsValid() || !Model->IsComplete() ||
		Model->IsOperationPending() || !Model->FindItem(InSourceIid, Source) || InSourceIid > MAX_uint32)
	{
		return false;
	}
	if (const UAcCraftingDomain* Crafting = Subsystem != nullptr ? Subsystem->GetCraftingDomain() : nullptr;
		Crafting != nullptr && Crafting->HoldsTargetedUse())
	{
		return false;
	}
	Mode = ItemMode;
	SourceIid = InSourceIid;
	TargetIid = 0;
	ArmedPlayerIid = Model->GetPlayerIid();
	Arm();
	return true;
}

bool UAcTargetedUseDomain::BeginPick(EAcTargetMode PickMode)
{
	const UAcUiInventoryModel* Model = Inventory != nullptr ? Inventory->GetModel() : nullptr;
	if (PickMode == EAcTargetMode::UseTarget || PickMode == EAcTargetMode::Give ||
		(State != EState::Idle && State != EState::Armed) || Model == nullptr || !Model->IsValid())
	{
		return false;
	}
	// Retail's SetTargetMode replaces the mode: an item waiting for its target is let go.
	if (State == EState::Armed)
	{
		Disarm();
	}
	Mode = PickMode;
	SourceIid = 0;
	TargetIid = 0;
	ArmedPlayerIid = Model->GetPlayerIid();
	Arm();
	return true;
}

void UAcTargetedUseDomain::Arm()
{
	State = EState::Armed;
	bPressSinceArmed = false;
	bPortraitPressSinceArmed = false;
	HoveredSlotIid = 0;
	if (FSlateApplication::IsInitialized())
	{
		PressWatcher = MakeShared<FAcTargetedUsePressWatcher>(*this);
		FSlateApplication::Get().RegisterInputPreProcessor(PressWatcher, 0);
	}
	RefreshEscapeRegistration();
	SyncCursor();
	LogTargetMode(TEXT("on"), 0);
	// Retail's own line, centre-screen: "Choose a target for the <item>." USE and EXAMINE print none.
	if (Mode == EAcTargetMode::UseTarget)
	{
		Ask(FText::Format(LOCTEXT("ChooseTarget", "Choose a target for the {0}."), ItemName(SourceIid)), false);
	}
	else if (Mode == EAcTargetMode::Give)
	{
		Ask(FText::Format(LOCTEXT("ChooseRecipient", "Choose who to give the {0} to."), ItemName(SourceIid)), false);
	}
}

void UAcTargetedUseDomain::Disarm()
{
	if (PressWatcher.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(PressWatcher);
	}
	PressWatcher.Reset();
	State = EState::Idle;
	for (const FText& Line : Asked)
	{
		if (Inventory)
		{
			Inventory->WithdrawNotice(Line);
		}
	}
	Asked.Reset();
	RefreshEscapeRegistration();
	bPressSinceArmed = false;
	bPortraitPressSinceArmed = false;
	HoveredSlotIid = 0;
	SyncCursor();
}

void UAcTargetedUseDomain::LogTargetMode(const TCHAR* Event, int64 PickedIid) const
{
	// A player's report of one use sent several times reads this: every use names the press that armed it and the one
	// that picked its target.
	const UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	UE_LOG(LogAcInventory, Log, TEXT("Target mode %s: mode=%d item=0x%08X target=0x%08X (%s)"), Event, static_cast<int32>(Mode),
		static_cast<uint32>(SourceIid), static_cast<uint32>(PickedIid), Input ? *Input->DescribeLastPress() : TEXT("no input"));
}

void UAcTargetedUseDomain::Cancel()
{
	if (State == EState::Armed)
	{
		LogTargetMode(TEXT("left"), 0);
		Disarm();
		SourceIid = 0;
	}
}

bool UAcTargetedUseDomain::DismissForEscape()
{
	if (RetailClientQuestion && RetailClientQuestion->IsShowingDialog())
	{
		AnswerClientQuestion(false);
		return true;
	}
	if (State != EState::Armed)
	{
		return false;
	}
	Cancel();
	return true;
}

bool UAcTargetedUseDomain::Acquire(int64 InTargetIid)
{
	// The item itself is no target: its own trailing click after the double-click that armed it.
	if (State != EState::Armed || InTargetIid <= 0 || InTargetIid > MAX_uint32 || InTargetIid == SourceIid ||
		(Mode == EAcTargetMode::Give && !IsGamepadTarget(static_cast<uint32>(InTargetIid))))
	{
		return false;
	}
	LogTargetMode(TEXT("picked"), InTargetIid);
	Disarm();
	TrailingIid = InTargetIid;
	bTrailingWorld = false;
	TrailingUntilSeconds = FPlatformTime::Seconds() + TrailingClickSeconds;
	if (Mode == EAcTargetMode::Give)
	{
		const int64 GivenIid = SourceIid;
		SourceIid = 0;
		// The Inventory asks how many, and about a protected, worn or valuable item, as for any other gift.
		if (UAcInventoryWidget* Widget = Inventory ? Inventory->GetInventoryWidget() : nullptr)
		{
			Inventory->SetInventoryVisible(true);
			Widget->GiveItemTo(GivenIid, InTargetIid);
		}
		return true;
	}
	if (Mode != EAcTargetMode::UseTarget)
	{
		CompletePick(Mode, InTargetIid);
		return true;
	}
	TargetIid = InTargetIid;
	// ADR 0017 s14: a Protected or Favorite item is asked about first; retail itself asks nothing more.
	UAcUiInventoryModel* Model = Inventory != nullptr ? Inventory->GetModel() : nullptr;
	FAcUiInventoryItem Source;
	FAcUiInventoryItem Target;
	const bool bHaveSource = Model != nullptr && Model->FindItem(SourceIid, Source);
	const bool bHaveTarget = Model != nullptr && Model->FindItem(TargetIid, Target);
	const bool bTargetMarked = bHaveTarget && (Target.bProtected || Target.bFavorite);
	const bool bSourceMarked = bHaveSource && (Source.bProtected || Source.bFavorite);
	UAcInventoryWidget* Widget = Inventory != nullptr ? Inventory->GetInventoryWidget() : nullptr;
	// Original View asks nothing, as retail: the marks' question is Mattekar's own, in a footer it does not show (#6481).
	if ((bTargetMarked || bSourceMarked) && Widget != nullptr && !IsRetailUiHosting())
	{
		const FAcUiInventoryItem& Marked = bTargetMarked ? Target : Source;
		const FText Mark = Marked.bProtected ? LOCTEXT("MarkProtected", "is protected") : LOCTEXT("MarkFavorite", "is a favorite");
		const FText Question = bTargetMarked
			? FText::Format(LOCTEXT("TargetMarked", "The {0} {1}. Use the {2} on it anyway?"), ItemName(TargetIid), Mark,
				ItemName(SourceIid))
			: FText::Format(LOCTEXT("SourceMarked", "The {0} {1}. Use it on the {2} anyway?"), ItemName(SourceIid), Mark,
				ItemName(TargetIid));
		State = EState::AskingProtected;
		Inventory->SetInventoryVisible(true);
		Widget->AskTargetedUse(AcInventoryWidgetParts::TargetUseForcePromptKey, SourceIid, Question,
			LOCTEXT("UseAnyway", "Use Anyway"), true);
		return true;
	}
	Dispatch();
	return true;
}

bool UAcTargetedUseDomain::AcquireSpell(uint32 SpellId)
{
	if (State != EState::Armed || Mode != EAcTargetMode::Examine || SpellId == 0u)
	{
		return false;
	}
	Disarm();
	if (UAcRetailExaminationDomain* Examination = Subsystem ? Subsystem->GetDomain<UAcRetailExaminationDomain>() : nullptr)
	{
		Examination->ExamineSpell(SpellId);
	}
	return true;
}

void UAcTargetedUseDomain::CompletePick(EAcTargetMode PickMode, int64 Iid)
{
	if (PickMode == EAcTargetMode::Examine)
	{
		SendObjectCommand(AC_USE_VERB_EXAMINE, Iid);
		return;
	}
	// ItemHolder::UseObject, as the toolbar's Use of a selection: the player's own item through the Inventory (an item
	// whose use needs a target arms USE_TARGET in turn), anything else as a use of it. The player is never used.
	const UAcUiInventoryModel* Model = Inventory != nullptr ? Inventory->GetModel() : nullptr;
	FAcUiInventoryItem Owned;
	if (Model != nullptr && Model->FindItem(Iid, Owned))
	{
		Inventory->UseItem(Iid);
	}
	else if (Iid != GetPlayerIid())
	{
		SendObjectCommand(AC_USE_VERB_USE, Iid);
	}
}

void UAcTargetedUseDomain::SendObjectCommand(uint32 Verb, int64 Iid)
{
	if (Iid <= 0 || Iid > MAX_uint32)
	{
		return;
	}
#if WITH_DEV_AUTOMATION_TESTS
	if (ObjectCommandSinkForTesting)
	{
		ObjectCommandSinkForTesting(Verb, static_cast<uint32>(Iid));
		return;
	}
#endif
	if (Subsystem != nullptr)
	{
		Subsystem->SendObjectCommand(Verb, static_cast<uint32>(Iid));
	}
}

void UAcTargetedUseDomain::AnswerProtected(bool bUseAnyway)
{
	if (State != EState::AskingProtected)
	{
		return;
	}
	if (bUseAnyway)
	{
		Dispatch();
		return;
	}
	State = EState::Idle;
	SourceIid = 0;
	TargetIid = 0;
}

void UAcTargetedUseDomain::Dispatch()
{
	UAcUiInventoryModel* Model = Inventory != nullptr ? Inventory->GetModel() : nullptr;
	if (Inventory == nullptr || Model == nullptr || !Inventory->UseSourceOnTarget(SourceIid, TargetIid))
	{
		Notify(FText::Format(LOCTEXT("UseRefused", "Can't use the {0} right now."), ItemName(SourceIid)), true);
		State = EState::Idle;
		SourceIid = 0;
		TargetIid = 0;
		return;
	}
	PendingRequestId = static_cast<uint64>(Model->GetPendingRequestId());
	State = EState::Running;
}

void UAcTargetedUseDomain::HandleInventoryOperationResult(const FAcUiInventoryOperationResult& Result)
{
	if (State != EState::Running || Result.Action != static_cast<int32>(AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET) ||
		PendingRequestId == 0u || static_cast<uint64>(Result.RequestId) != PendingRequestId)
	{
		return;
	}
	const bool bTerminal = Result.State == AC_INVENTORY_OPERATION_SUCCEEDED ||
		Result.State == AC_INVENTORY_OPERATION_FAILED || Result.State == AC_INVENTORY_OPERATION_CANCELLED ||
		Result.State == AC_INVENTORY_OPERATION_TIMED_OUT || Result.State == AC_INVENTORY_OPERATION_INDETERMINATE;
	if (bTerminal)
	{
		// A refusal says why centre-screen, unless the game already showed its own line for it there
		// (GAME_SCREEN_TEXT: "Re is already at full health!"). A declined question needs no line.
		const bool bFailed = Result.State == AC_INVENTORY_OPERATION_FAILED ||
			Result.State == AC_INVENTORY_OPERATION_TIMED_OUT || Result.State == AC_INVENTORY_OPERATION_INDETERMINATE;
		if (bFailed && (Result.Flags & AC_INVENTORY_RESULT_GAME_SCREEN_TEXT) == 0)
		{
			Notify(RefusalText(Result), true);
		}
		if (GetNativeLobby() && !bFailed)
		{
			State = EState::Idle;
			PendingRequestId = 0;
			SourceIid = 0;
			TargetIid = 0;
		}
		else
		{
			Finish();
		}
	}
}

void UAcTargetedUseDomain::Finish()
{
	ClearConfirmation();
	State = EState::Idle;
	SourceIid = 0;
	TargetIid = 0;
	PendingRequestId = 0u;
}

void UAcTargetedUseDomain::HandleConfirmation(const FAcCraftingConfirmationState& Confirmation)
{
	const bool bNativeChance = GetNativeLobby() && Confirmation.Kind == AC_CRAFTING_CONFIRMATION_KIND_SERVER_CHANCE;
	const bool bExpected = Confirmation.IsActive() && (bNativeChance ||
		(State == EState::Running && PendingRequestId != 0u && Confirmation.RequestId == PendingRequestId &&
			Confirmation.SourceIid == static_cast<uint32>(SourceIid) &&
			Confirmation.TargetIid == static_cast<uint32>(TargetIid)));
	if (!bExpected)
	{
		if (Confirmation.IsActive())
		{
			// An active prompt no request of ours asked for can only be an orphan left after PIE or plugin
			// state was recreated. Decline that exact generation so it cannot hold the serialized
			// inventory channel until the bridge's own 30 s bound.
			SendConfirmationResponse(Confirmation, false);
		}
		else
		{
			// The bridge withdrew it (answered, timed out, the use ended): so does the prompt.
			ClearConfirmation();
		}
		return;
	}
	if (ActiveConfirmationGeneration && ActiveConfirmationGeneration != Confirmation.Generation)
	{
		ClearConfirmation();
	}
	ActiveConfirmationGeneration = Confirmation.Generation;
	ActiveConfirmationFlags = Confirmation.Flags;
	ActiveConfirmationBridgeEpoch = Confirmation.BridgeEpoch;
	ActiveConfirmationPlayerEpoch = Confirmation.PlayerEpoch;
	ActiveConfirmationRequestSeq = Confirmation.RequestSeq;
	ActiveConfirmationRequestId = Confirmation.RequestId;
	ActiveConfirmationKind = Confirmation.Kind;
	ActiveConfirmationSourceIid = Confirmation.SourceIid;
	ActiveConfirmationTargetIid = Confirmation.TargetIid;
	ActiveConfirmationServerType = Confirmation.ServerType;
	ActiveConfirmationServerContext = Confirmation.ServerContext;
	ActiveConfirmationText = Confirmation.Text;
	if (Inventory == nullptr || Inventory->GetInventoryWidget() == nullptr)
	{
		// Nowhere to ask: answer no rather than leave the client waiting.
		AnswerClientQuestion(false);
		return;
	}
	// Remastered asks in the Inventory's footer; Original View asks in retail's own dialog and leaves the Inventory as
	// the player has it (#6481).
	if (!IsRetailUiHosting())
	{
		Inventory->SetInventoryVisible(true);
	}
	RefreshClientQuestion();
}

FText UAcTargetedUseDomain::GetClientQuestionText() const
{
	// The client's local warning comes without text (retail's is its own dialog): say what it warns of.
	return !ActiveConfirmationText.IsEmpty()
		? FText::FromString(ActiveConfirmationText)
		: ActiveConfirmationKind == AC_CRAFTING_CONFIRMATION_KIND_LOCAL_DESTRUCTIVE
			? FText::Format(LOCTEXT("ClientDestructiveQuestion", "Use the {0} on the {1}? The {1} may be changed or destroyed."),
				ItemName(SourceIid), ItemName(TargetIid))
			: FText::Format(LOCTEXT("ClientQuestion", "Use the {0} on the {1}?"), ItemName(SourceIid), ItemName(TargetIid));
}

void UAcTargetedUseDomain::RefreshClientQuestion()
{
	if (!ActiveConfirmationGeneration)
	{
		return;
	}
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (Host && Host->IsHosting())
	{
		WithdrawInventoryClientQuestion();
		const UAcLegacyViewDomain* Legacy = Subsystem->GetDomain<UAcLegacyViewDomain>();
		const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance = Legacy ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
		if (!RetailClientQuestion && Appearance && Subsystem->GetWorld())
		{
			RetailClientQuestion = CreateWidget<UAcRetailDialogSurface>(Subsystem->GetWorld());
			if (RetailClientQuestion)
			{
				const TWeakObjectPtr<UAcTargetedUseDomain> Weak(this);
				const uint32 Generation = ActiveConfirmationGeneration;
				RetailClientQuestion->OnClicked = [Weak, Generation](uint32 Button)
				{
					if (UAcTargetedUseDomain* Domain = Weak.Get(); Domain && Domain->ActiveConfirmationGeneration == Generation &&
						(Button == AcCore::UiDialogYes || Button == AcCore::UiDialogNo))
					{
						Domain->AnswerClientQuestion(Button == AcCore::UiDialogYes);
					}
				};
			}
		}
		if (RetailClientQuestion)
		{
			RetailClientQuestion->Sync(Host, Appearance.Get(), true, AcCore::UiConfirmationDialogRoot,
				GetClientQuestionText().ToString());
		}
	}
	else
	{
		HideRetailClientQuestion();
		UAcInventoryWidget* Widget = Inventory ? Inventory->GetInventoryWidget() : nullptr;
		if (!bInventoryClientQuestion && Widget && Widget->IsInventoryOpen() && IsPresentationLive())
		{
			Widget->AskTargetedUse(AcInventoryWidgetParts::TargetUseQuestionPromptKey, ActiveConfirmationSourceIid,
				GetClientQuestionText(), LOCTEXT("UseVerb", "Use"),
				ActiveConfirmationKind == AC_CRAFTING_CONFIRMATION_KIND_LOCAL_DESTRUCTIVE);
			bInventoryClientQuestion = true;
		}
	}
	RefreshEscapeRegistration();
}

void UAcTargetedUseDomain::WithdrawInventoryClientQuestion()
{
	if (bInventoryClientQuestion)
	{
		// Suppress the footer's cancel callback while moving the pending question.
		TGuardValue<bool> MovingQuestion(bMovingClientQuestion, true);
		bInventoryClientQuestion = false;
		WithdrawQuestion(AcInventoryWidgetParts::TargetUseQuestionPromptKey);
	}
}

void UAcTargetedUseDomain::HideRetailClientQuestion()
{
	if (RetailClientQuestion)
	{
		RetailClientQuestion->HideDialog();
		RetailClientQuestion = nullptr;
	}
}

void UAcTargetedUseDomain::RefreshEscapeRegistration()
{
	const bool bRegister = State == EState::Armed || (RetailClientQuestion && RetailClientQuestion->IsShowingDialog());
	if (!SettingsSubsystem || bEscapeRegistered == bRegister)
	{
		return;
	}
	if (bRegister)
	{
		SettingsSubsystem->RegisterEscapeDismissable(this);
	}
	else
	{
		SettingsSubsystem->UnregisterEscapeDismissable(this);
	}
	bEscapeRegistered = bRegister;
}

void UAcTargetedUseDomain::AnswerClientQuestion(bool bAccept)
{
	if (bMovingClientQuestion || ActiveConfirmationGeneration == 0u)
	{
		return;
	}
	FAcCraftingConfirmationState Confirmation;
	Confirmation.Generation = ActiveConfirmationGeneration;
	Confirmation.Flags = ActiveConfirmationFlags;
	Confirmation.BridgeEpoch = ActiveConfirmationBridgeEpoch;
	Confirmation.PlayerEpoch = ActiveConfirmationPlayerEpoch;
	Confirmation.RequestSeq = ActiveConfirmationRequestSeq;
	Confirmation.RequestId = ActiveConfirmationRequestId;
	Confirmation.Kind = ActiveConfirmationKind;
	Confirmation.SourceIid = ActiveConfirmationSourceIid;
	Confirmation.TargetIid = ActiveConfirmationTargetIid;
	Confirmation.ServerType = ActiveConfirmationServerType;
	Confirmation.ServerContext = ActiveConfirmationServerContext;
	Confirmation.Text = ActiveConfirmationText;
	if (!SendConfirmationResponse(Confirmation, bAccept))
	{
		// The answer didn't reach the client: ask again where the player can see it (a closed Inventory
		// leaves it to the bridge's own 30 s bound, which answers no).
		Notify(LOCTEXT("AnswerFailed", "The game didn't take that answer. Try again."), true);
		WithdrawInventoryClientQuestion();
		RefreshClientQuestion();
		return;
	}
	// Answered: the question is gone; the use itself stays running until its result.
	ClearConfirmation();
}

bool UAcTargetedUseDomain::SendConfirmationResponse(const FAcCraftingConfirmationState& Confirmation, bool bAccept)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (ConfirmationResponseSinkForTesting)
	{
		return ConfirmationResponseSinkForTesting(Confirmation, bAccept);
	}
#endif
	if (UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		Lobby && Lobby->IsNativeBackend())
	{
		return Lobby->AnswerNativeConfirmation({Confirmation.Generation, Confirmation.ServerType,
			Confirmation.ServerContext, bAccept}, Confirmation.BridgeEpoch) == EAcNativeGameplayResult::Queued;
	}
	FAcBridgeInputWriter* Writer = Subsystem != nullptr && Subsystem->GetInputSource() != nullptr
		? Subsystem->GetInputSource()->GetWriter() : nullptr;
	return Writer != nullptr && Writer->EnsureOpen() && Writer->SubmitCraftingConfirmationResponse(Confirmation, bAccept);
}

void UAcTargetedUseDomain::ClearConfirmation()
{
	ActiveConfirmationGeneration = 0u;
	ActiveConfirmationFlags = 0u;
	ActiveConfirmationBridgeEpoch = 0u;
	ActiveConfirmationPlayerEpoch = 0u;
	ActiveConfirmationRequestSeq = 0u;
	ActiveConfirmationRequestId = 0u;
	ActiveConfirmationKind = 0u;
	ActiveConfirmationSourceIid = 0u;
	ActiveConfirmationTargetIid = 0u;
	ActiveConfirmationServerType = 0u;
	ActiveConfirmationServerContext = 0u;
	ActiveConfirmationText.Reset();
	WithdrawInventoryClientQuestion();
	HideRetailClientQuestion();
	RefreshEscapeRegistration();
}

void UAcTargetedUseDomain::WithdrawQuestion(FName Key)
{
	if (UAcInventoryWidget* Widget = Inventory != nullptr ? Inventory->GetInventoryWidget() : nullptr)
	{
		Widget->WithdrawTargetedUseQuestion(Key);
	}
}

void UAcTargetedUseDomain::NotePress(const FVector2D& ScreenPosition, bool bLeftButton)
{
	if (State != EState::Armed)
	{
		return;
	}
	// Retail's paper doll figure targets the player (gmPaperDollUI ExecuteTargetModeForItem). The pick waits for the
	// release (ApplyPressCancel): the figure's own press handler sees target mode still armed and selects nothing.
	const UAcInventoryWidget* Widget = Inventory != nullptr ? Inventory->GetInventoryWidget() : nullptr;
	if (bLeftButton && Widget != nullptr && Widget->IsOverDollFigure(ScreenPosition) && GetPlayerIid() != 0)
	{
		bPortraitPressSinceArmed = true;
		return;
	}
	bPressSinceArmed = true;
}

void UAcTargetedUseDomain::HandleWorldClick(uint32 PickedIid)
{
	if (State != EState::Armed)
	{
		return;
	}
	// Retail's SmartBox pick (HandleTargetedUseLeftClick): the object under the pointer, the player
	// included; the selection stays as it was. A click on nothing leaves target mode.
	if (PickedIid == 0u || !Acquire(static_cast<int64>(PickedIid)))
	{
		Cancel();
		return;
	}
	bTrailingWorld = true;
}

void UAcTargetedUseDomain::ApplyPressCancel(bool bButtonHeld)
{
	if (State == EState::Armed && bPortraitPressSinceArmed && !bButtonHeld)
	{
		// A press on the doll's figure, released: it picks the player.
		bPortraitPressSinceArmed = false;
		if (GetPlayerIid() == 0 || !Acquire(GetPlayerIid()))
		{
			Cancel();
		}
		return;
	}
	// Any press leaves target mode (retail's m_bLeaveTargetMode), once its release had its chance to pick.
	if (State == EState::Armed && bPressSinceArmed && !bButtonHeld)
	{
		Cancel();
	}
}

void UAcTargetedUseDomain::NoteSlotHovered(int64 Iid, bool bHovered)
{
	if (bHovered)
	{
		HoveredSlotIid = Iid;
	}
	else if (HoveredSlotIid == Iid)
	{
		HoveredSlotIid = 0;
	}
	SyncCursor();
}

bool UAcTargetedUseDomain::ShouldSwallowDoubleClick(int64 Iid) const
{
	return !bTrailingWorld && TrailingIid != 0 && TrailingIid == Iid && FPlatformTime::Seconds() < TrailingUntilSeconds;
}

void UAcTargetedUseDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	UAcUiInventoryModel* Model = Inventory != nullptr ? Inventory->GetModel() : nullptr;
	if (State == EState::Armed || State == EState::AskingProtected)
	{
		// Target mode, or its Protected question, ends with its context: the world, the player, the item (USE_TARGET's),
		// and a presentation whose input is UE's.
		FAcUiInventoryItem Source;
		if (!Ctx.bInWorld || Model == nullptr || !Model->IsValid() || Model->GetPlayerIid() != ArmedPlayerIid ||
			((Mode == EAcTargetMode::UseTarget || Mode == EAcTargetMode::Give) && !Model->FindItem(SourceIid, Source)) || !IsPresentationLive())
		{
			if (State == EState::Armed)
			{
				Cancel();
			}
			else
			{
				State = EState::Idle;
				SourceIid = 0;
				TargetIid = 0;
				WithdrawQuestion(AcInventoryWidgetParts::TargetUseForcePromptKey);
			}
		}
	}
	UAcBridgeInput* Input = Subsystem != nullptr ? Subsystem->GetInputSource() : nullptr;
	if (Input != nullptr)
	{
		// The world's clicks come here before the subsystem turns them into select, use and examine.
		if (State == EState::Armed)
		{
			if (Input->ConsumeExaminePressed())
			{
				Cancel();
			}
			else if (Input->ConsumeSelectPressed())
			{
				Input->ConsumeUsePressed();
				HandleWorldClick(Subsystem->PickUseTargetUnderCursor(Ctx.PlayerGuid));
			}
		}
		else if (bTrailingWorld && FPlatformTime::Seconds() < TrailingUntilSeconds && Input->IsDoubleClickPressed() &&
			Subsystem->PickUseTargetUnderCursor(Ctx.PlayerGuid) == static_cast<uint32>(TrailingIid))
		{
			// The pick's own second click (a double-click habit) would use the object it picked: a chest
			// opens. Any other click, and the F key's Use, go on as usual.
			Input->ConsumeSelectPressed();
			Input->ConsumeUsePressed();
			bTrailingWorld = false;
		}
	}
	ApplyPressCancel(FSlateApplication::IsInitialized() && FSlateApplication::Get().GetPressedMouseButtons().Num() > 0);
	if (State == EState::Armed)
	{
		SyncCursor();
	}
	FAcBridgeInputWriter* Writer = Input != nullptr ? Input->GetWriter() : nullptr;
	if (const UAcLobbyDomain* Lobby = GetNativeLobby())
	{
		FAcNativeCraftingPrompt Prompt;
		if (AcLobbyNativeCrafting::CopyCraftingPrompt(*Lobby, LastConfirmationGeneration, Prompt))
		{
			FAcCraftingConfirmationState Confirmation;
			Confirmation.Generation = Prompt.Generation;
			Confirmation.Flags = Prompt.bActive ? AC_CRAFTING_CONFIRMATION_VALID | AC_CRAFTING_CONFIRMATION_ACTIVE : 0u;
			Confirmation.BridgeEpoch = Ctx.BridgeEpoch;
			Confirmation.PlayerEpoch = Ctx.BridgeEpoch;
			Confirmation.RequestId = Prompt.RequestId;
			Confirmation.Kind = Prompt.bServerChance ? AC_CRAFTING_CONFIRMATION_KIND_SERVER_CHANCE
				: AC_CRAFTING_CONFIRMATION_KIND_LOCAL_DESTRUCTIVE;
			Confirmation.SourceIid = Prompt.SourceId;
			Confirmation.TargetIid = Prompt.TargetId;
			Confirmation.ServerType = Prompt.bServerChance ? 5u : 0u;
			Confirmation.ServerContext = Prompt.ServerContext;
			Confirmation.Text = MoveTemp(Prompt.Text);
			HandleConfirmation(Confirmation);
		}
	}
	else if (Writer != nullptr)
	{
		FAcCraftingConfirmationState Confirmation;
		if (Writer->ReadCraftingConfirmation(LastConfirmationGeneration, Confirmation))
		{
			HandleConfirmation(Confirmation);
		}
	}
	if (State == EState::Running && Model != nullptr && Model->GetPlayerIid() != ArmedPlayerIid)
	{
		Finish();
	}
	else if (Ctx.bInWorld)
	{
		RefreshClientQuestion();
	}
	else if (ActiveConfirmationGeneration)
	{
		ClearConfirmation();
	}
}

bool UAcTargetedUseDomain::IsPresentationLive() const
{
	EAcLegacyViewMode PresentationMode = EAcLegacyViewMode::Remastered;
#if WITH_DEV_AUTOMATION_TESTS
	if (PresentationModeForTesting.IsSet())
	{
		PresentationMode = PresentationModeForTesting.GetValue();
	}
	else
#endif
	{
		const UAcLegacyViewDomain* LegacyView = Subsystem != nullptr ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
		PresentationMode = LegacyView != nullptr ? LegacyView->GetNativePresentationMode() : EAcLegacyViewMode::Remastered;
	}
	// #5403: Original View's emulated renderer hosts retail's UI on UE's own input, so target mode stays there; inside
	// retail's own frame the client has the input, and UE's target mode would pick nothing.
	return PresentationMode == EAcLegacyViewMode::Remastered || IsRetailUiHosting();
}

bool UAcTargetedUseDomain::IsRetailUiHosting() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (PresentationModeForTesting.IsSet())
	{
		return bRetailUiHostingForTesting;
	}
#endif
	const UAcRetailUiDomain* RetailUi = Subsystem != nullptr ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	return RetailUi != nullptr && RetailUi->IsHosting();
}

const UAcLobbyDomain* UAcTargetedUseDomain::GetNativeLobby() const
{
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby && Lobby->IsNativeBackend() ? Lobby : nullptr;
}

void UAcTargetedUseDomain::SyncCursor()
{
	if (CursorSubsystem == nullptr)
	{
		return;
	}
	UAcBridgeInput* Input = Subsystem != nullptr ? Subsystem->GetInputSource() : nullptr;
	FAcBridgeInputWriter* Writer = Input != nullptr ? Input->GetWriter() : nullptr;
	if (State != EState::Armed)
	{
		if (bCursorLeased)
		{
			CursorSubsystem->ClearVisibilityLease(TargetedUseCursorOwner);
			CursorSubsystem->ClearRoleLease(TargetedUseCursorOwner);
			bCursorLeased = false;
			if (Writer != nullptr)
			{
				Writer->SetTargetQuery(0u, 0u);
			}
		}
		return;
	}
	// Retail's target cursors (ClientUISystem::UpdateCursorState): none under the pointer, or a target
	// the client's own check says the source takes or will not take (#1946).
	const UAcCursorDomain* CursorDomain = Subsystem != nullptr ? Subsystem->GetDomain<UAcCursorDomain>() : nullptr;
	const uint32 Hovered = HoveredSlotIid != 0 ? static_cast<uint32>(HoveredSlotIid)
		: (CursorDomain != nullptr && CursorDomain->IsWorldHoverActive() ? CursorDomain->GetWorldHoverIid() : 0u);
	uint32 Answer = AC_TARGET_QUERY_NONE;
	// USE and EXAMINE wear the same cursors, unasked: their own (a category-6 cursor in retail) are not resolved yet.
	const UAcLobbyDomain* NativeLobby = GetNativeLobby();
	if (Mode == EAcTargetMode::UseTarget && NativeLobby)
	{
		// #7113: native asks its own port of the client's check, in the same frame.
		Answer = Hovered != 0u ? NativeLobby->QueryNativeUseTarget(static_cast<uint32>(SourceIid), Hovered)
			: AC_TARGET_QUERY_NONE;
	}
	else if (Mode == EAcTargetMode::UseTarget && Writer != nullptr)
	{
		const uint32 Source = Hovered != 0u ? static_cast<uint32>(SourceIid) : 0u;
		Writer->SetTargetQuery(Source, Hovered);
		Answer = Hovered != 0u ? Writer->ReadTargetQueryAnswer(Source, Hovered) : AC_TARGET_QUERY_NONE;
	}
	const uint32 Role = AcTargetedUse::TargetCursorRole(Hovered != 0u, Answer);
	if (!bCursorLeased || Role != CursorRole)
	{
		// #7146: target mode is UE's in Remastered and in native Original View (IsPresentationLive), so its cursor is a
		// local-gameplay lease, as the world hover's is; a Remastered lease is ignored in Original View.
		CursorSubsystem->SetRoleLease(TargetedUseCursorOwner, Role, TargetedUseCursorPriority,
			EMattekarCursorLeaseScope::LocalGameplay);
		CursorSubsystem->SetVisibilityLease(TargetedUseCursorOwner, true, TargetedUseCursorPriority,
			EMattekarCursorLeaseScope::LocalGameplay);
		bCursorLeased = true;
		CursorRole = Role;
	}
}

void UAcTargetedUseDomain::Notify(const FText& Text, bool bWarning)
{
	if (Inventory != nullptr)
	{
		Inventory->Notify(Text, bWarning ? EAcNotificationSeverity::Warning : EAcNotificationSeverity::Info);
	}
}

void UAcTargetedUseDomain::Ask(const FText& Text, bool bWarning)
{
	Asked.Add(Text);
	Notify(Text, bWarning);
}

FText UAcTargetedUseDomain::RefusalText(const FAcUiInventoryOperationResult& Result) const
{
	const UAcUiInventoryModel* Model = Inventory != nullptr ? Inventory->GetModel() : nullptr;
	FAcUiInventoryItem Source;
	const bool bHaveSource = Model != nullptr && Model->FindItem(Result.SourceIid, Source);
	const int64 PlayerIid = GetPlayerIid();
	return AcInventoryHelpers::TargetedUseRefusalText(Result, bHaveSource ? Source.Name : FString(),
		Inventory != nullptr ? Inventory->FindObjectName(Result.TargetIid) : FString(),
		Result.TargetIid != 0 && Result.TargetIid == PlayerIid, bHaveSource && AcTargetedUse::IsIncompleteSalvage(Source));
}

FText UAcTargetedUseDomain::ItemName(int64 Iid) const
{
	const UAcUiInventoryModel* Model = Inventory != nullptr ? Inventory->GetModel() : nullptr;
	FAcUiInventoryItem Item;
	if (Model != nullptr && (Model->FindItem(Iid, Item) || Model->FindExternalItem(Iid, Item)) && !Item.Name.IsEmpty())
	{
		return FText::FromString(Item.Name);
	}
	if (Iid != 0 && Iid == GetPlayerIid())
	{
		return LOCTEXT("Yourself", "yourself");
	}
	return LOCTEXT("Target", "target");
}

int64 UAcTargetedUseDomain::GetPlayerIid() const
{
	const UAcUiInventoryModel* Model = Inventory != nullptr ? Inventory->GetModel() : nullptr;
	return Model != nullptr ? static_cast<int64>(Model->GetPlayerIid()) : 0;
}

// Live checks: drive target mode as the pointer would. begin <iid> is a Use of that item; use and examine arm
// USE and EXAMINE (the toolbar's buttons with nothing selected); acquire <iid> picks a target; world uses the
// ordinary world-object route; cancel leaves; status logs the state.
static FAutoConsoleCommandWithWorldAndArgs GTargetedUseCmd(
	TEXT("ac.TargetedUse"),
	TEXT("Live certification: target mode. Args: begin <iid> | use | examine | acquire <iid> | world <iid> | cancel | status."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcTargetedUseDomain* Domain = Bridge != nullptr ? Bridge->GetDomain<UAcTargetedUseDomain>() : nullptr;
		UAcInventoryDomain* InventoryDomain = Bridge != nullptr ? Bridge->GetInventoryDomain() : nullptr;
		const FString Verb = Args.IsValidIndex(0) ? Args[0] : FString(TEXT("status"));
		const int64 Iid = Args.IsValidIndex(1) ? static_cast<int64>(FCString::Strtoui64(*Args[1], nullptr, 0)) : 0;
		bool bDone = false;
		if (Domain != nullptr && InventoryDomain != nullptr)
		{
			if (Verb.Equals(TEXT("begin"), ESearchCase::IgnoreCase))
			{
				bDone = InventoryDomain->UseItem(Iid);
			}
			else if (Verb.Equals(TEXT("use"), ESearchCase::IgnoreCase))
			{
				bDone = Domain->BeginPick(EAcTargetMode::Use);
			}
			else if (Verb.Equals(TEXT("examine"), ESearchCase::IgnoreCase))
			{
				bDone = Domain->BeginPick(EAcTargetMode::Examine);
			}
			else if (Verb.Equals(TEXT("acquire"), ESearchCase::IgnoreCase))
			{
				bDone = Domain->Acquire(Iid);
			}
			else if (Verb.Equals(TEXT("world"), ESearchCase::IgnoreCase) && Iid > 0 && Iid <= MAX_uint32)
			{
				Bridge->SendObjectCommand(AC_USE_VERB_USE, static_cast<uint32>(Iid));
				bDone = true;
			}
			else if (Verb.Equals(TEXT("cancel"), ESearchCase::IgnoreCase))
			{
				Domain->Cancel();
				bDone = true;
			}
			else
			{
				bDone = true;
			}
		}
		UE_LOG(LogAcBridge, Display, TEXT("AC_TARGETED_USE verb=%s done=%d armed=%d busy=%d source=0x%08llX"),
			*Verb, bDone ? 1 : 0, Domain != nullptr && Domain->IsArmed() ? 1 : 0, Domain != nullptr && Domain->IsBusy() ? 1 : 0,
			static_cast<unsigned long long>(Domain != nullptr ? Domain->GetSourceIid() : 0));
	}));

#undef LOCTEXT_NAMESPACE
