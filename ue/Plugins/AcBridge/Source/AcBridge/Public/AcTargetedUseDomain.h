#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcEscapeDismissable.h"
#include "AcGamepadWindow.h"
#include "AcUiInventoryModel.h"
#include "AcTargetedUseDomain.generated.h"

class FAcTargetedUsePressWatcher;
class UAcBridgeSubsystem;
class UAcInventoryDomain;
class UAcLobbyDomain;
class UAcRetailDialogSurface;
class UMattekarCursorSubsystem;
class UMattekarSettingsSubsystem;
struct FAcCraftingConfirmationState;
enum class EAcLegacyViewMode : uint8;

/** Retail's target modes (ClientUISystem::targetMode, re/wire/ui-target-modes.md). */
enum class EAcTargetMode : uint8
{
	/** USE_TARGET (3): the pick is the target of an item's use. */
	UseTarget,
	/** USE (1): the pick is used. */
	Use,
	/** EXAMINE (2): the pick is examined. */
	Examine,
	/** #9506, not retail's: the pick is given the item. Its menu arms it while a gamepad is in use, with nobody targeted. */
	Give,
};

/**
 * ADR 0040 (F3): retail's target modes, owned by UE. The client's Use of an item whose use needs a target
 * (a salvage bag, a healing kit, a key; AcTargetedUse::NeedsTarget) arms USE_TARGET: the retail target cursor
 * shows, the Inventory's footer asks for a target, and the next click picks one -- a world object, an
 * item slot (a pack, the paper doll, the loot window), an item shortcut, or the player (the paper doll's
 * figure, or the character in the world). Escape, a right-click or a click on nothing leaves it. The pick
 * is one USE_SOURCE_ON_TARGET request; the client's questions about it (a salvage bag's destruction, the
 * server's chance) follow the current view, and a Protected or Favorite item is asked about
 * first. The toolbar's Use and Examine with nothing selected arm USE and EXAMINE, whose pick is used or
 * examined. Original View keeps them while retail's UI is hosted natively (#5403). Registered after Crafting
 * and before the item shortcuts, which use it.
 */
UCLASS()
class ACBRIDGE_API UAcTargetedUseDomain final : public UAcDomain, public IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	/** Escape declines a hosted crafting question or leaves an armed target mode. */
	virtual bool DismissForEscape() override;

	/** Arm target mode for the owned SourceIid, UseTarget or Give. False when it can't be used now (a request is running). */
	bool Begin(int64 SourceIid, EAcTargetMode ItemMode = EAcTargetMode::UseTarget);
	/**
	 * Arm USE or EXAMINE (Mode), replacing an armed mode as retail's SetTargetMode does. False for UseTarget (Begin
	 * arms that), and while a pick's question or use is still out.
	 */
	bool BeginPick(EAcTargetMode Mode);
	/**
	 * Complete the armed mode on TargetIid (an item, a world object, the player): the armed item is used on it, or it
	 * is used or examined. False when not armed, or for the armed item itself.
	 */
	bool Acquire(int64 TargetIid);
	/**
	 * A spell slot's pick (ClientUISystem::ExecuteTargetModeForSpell): in EXAMINE the spell is examined (the examination
	 * window's spell page) and the mode ends. False when not armed in EXAMINE: the other modes take no spell.
	 */
	bool AcquireSpell(uint32 SpellId);
	/** Leave target mode without using anything. */
	void Cancel();
	bool IsArmed() const { return State == EState::Armed; }
	/** Armed, and what waits is to be given to the pick. */
	bool IsGiving() const { return IsArmed() && Mode == EAcTargetMode::Give; }
	/** Target mode is on, asking, or its use is running: the item can't be used again until it ends. */
	bool IsBusy() const { return State != EState::Idle || ActiveConfirmationGeneration != 0u; }
	int64 GetSourceIid() const { return SourceIid; }
	/** The pointer entered (bHovered) or left an item slot holding Iid: the target cursor over it. */
	void NoteSlotHovered(int64 Iid, bool bHovered);
	/** A double-click on Iid right after it was picked as the target: the pick's own second click, swallowed. */
	bool ShouldSwallowDoubleClick(int64 Iid) const;
	/** The Inventory's prompt answered the Protected or Favorite question: use it anyway, or keep it. */
	void AnswerProtected(bool bUseAnyway);
	/** The Inventory's prompt answered the client's question (Escape and closing the window answer no). */
	void AnswerClientQuestion(bool bAccept);
	bool HasActiveClientQuestion() const { return ActiveConfirmationGeneration != 0u; }
	/** Detach the Inventory footer during a view handoff without answering the question. */
	void WithdrawInventoryClientQuestion();

	/** #9506: what a gamepad's buttons do in target mode while it plays the game (AcTargetedUseGamepad.cpp). */
	struct FGamepadAim
	{
		/** What the use button does to the selection, for the prompt at it and the line at the foot; empty while the
		 *  selection is no target. */
		FText Press;
		/** The item can be used on the player. */
		bool bTakesPlayer = false;
		/** On something in the world; else only on the player's own things, in the Inventory. */
		bool bTakesWorld = false;
	};
	FGamepadAim DescribeGamepadAim(uint32 SelectedIid) const;
	/** The armed item can be used on it (with bAllowCarried, also carried items in the Inventory). */
	bool IsGamepadTarget(uint32 Iid, bool bAllowCarried = false) const;
	/** The use button: the selection is the target. One that is not says why, and target mode stays. */
	void AimAtSelection(uint32 SelectedIid);
	/** What A does to an item in a window that is no target: it says to choose one, and nothing else happens to the item. */
	FAcGamepadWindow::FItemPress DescribeRefusedPress();
	/** The same for the player. */
	void AimAtPlayer();
	/** For a window's button that does so; false when the armed item can't be used on the player. */
	bool CanAimAtPlayer() const;

	/** Tests: a domain on this Inventory with no bridge (no cursor, Escape registry or world). */
	void ConnectForTesting(UAcInventoryDomain& InInventory);

private:
	friend struct FAcTargetedUseTestAccess;
	friend class FAcTargetedUsePressWatcher;

	enum class EState : uint8
	{
		Idle,
		Armed,
		AskingProtected,
		Running,
	};

	/** A press anywhere while armed (before Slate routes it): the doll's figure picks the player; else noted. */
	void NotePress(const FVector2D& ScreenPosition, bool bLeftButton);
	/** A click on the world while armed: PickedIid is the object under the pointer (the player too), 0 for none. */
	void HandleWorldClick(uint32 PickedIid);
	/** A press since arming that picked nothing leaves target mode once no button is held. */
	void ApplyPressCancel(bool bButtonHeld);
	/**
	 * Whether the presentation keeps target mode: the Remastered world (the UI preview's too), or Original View while
	 * retail's UI is hosted natively; retail's own frame takes its input itself.
	 */
	bool IsPresentationLive() const;
	/**
	 * Original View hosts retail's UI natively: its questions are retail's dialogs and its Inventory is the player's to
	 * open, so nothing here opens it or asks in its footer (#6481).
	 */
	bool IsRetailUiHosting() const;
	/** USE and EXAMINE's pick (ClientUISystem::ExecuteTargetModeForItem): Iid used or examined. */
	void CompletePick(EAcTargetMode PickMode, int64 Iid);
	void SendObjectCommand(uint32 Verb, int64 Iid);
	void Dispatch();
	void HandleConfirmation(const FAcCraftingConfirmationState& Confirmation);
	bool SendConfirmationResponse(const FAcCraftingConfirmationState& Confirmation, bool bAccept);
	void RefreshClientQuestion();
	FText GetClientQuestionText() const;
	void HideRetailClientQuestion();
	void RefreshEscapeRegistration();
	/** Withdraw the Inventory prompt's target-mode question Key, if it is the one asking. */
	void WithdrawQuestion(FName Key);
	UFUNCTION() void HandleInventoryOperationResult(const FAcUiInventoryOperationResult& Result);
	void Arm();
	void Disarm();
	/** Log Event with the armed item, the target (0: none) and the press that started it. */
	void LogTargetMode(const TCHAR* Event, int64 PickedIid) const;
	void Finish();
	void ClearConfirmation();
	const UAcLobbyDomain* GetNativeLobby() const;
	void SyncCursor();
	/** Target mode speaks centre-screen (F6b): the prompt, and a use's result the game didn't show. */
	void Notify(const FText& Text, bool bWarning);
	/** Notify for a line that asks for the target: Disarm takes it off the screen again. */
	void Ask(const FText& Text, bool bWarning);
	/** The plain words for a use on something that failed (the target may be another character). */
	FText RefusalText(const FAcUiInventoryOperationResult& Result) const;
	FText ItemName(int64 Iid) const;
	int64 GetPlayerIid() const;

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> Inventory = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcRetailDialogSurface> RetailClientQuestion = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMattekarCursorSubsystem> CursorSubsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMattekarSettingsSubsystem> SettingsSubsystem = nullptr;
	TSharedPtr<FAcTargetedUsePressWatcher> PressWatcher;
	EState State = EState::Idle;
	/** The mode armed (or last armed); SourceIid is UseTarget's and Give's. */
	EAcTargetMode Mode = EAcTargetMode::UseTarget;
	int64 SourceIid = 0;
	int64 TargetIid = 0;
	uint32 ArmedPlayerIid = 0u;
	uint64 PendingRequestId = 0u;
	/** What Ask put on the screen since arming. */
	TArray<FText> Asked;
	bool bPressSinceArmed = false;
	/** #1944, #2914: a left press on the doll's figure since arming, waiting for its release (it picks the player). */
	bool bPortraitPressSinceArmed = false;
	bool bCursorLeased = false;
	/** The target-mode cursor role leased now (AcTargetedUse::TargetCursorRole). */
	uint32 CursorRole = 0u;
	int64 HoveredSlotIid = 0;
	/** The target just picked, and until when its trailing second click is swallowed (a slot's, or the world's). */
	int64 TrailingIid = 0;
	bool bTrailingWorld = false;
	double TrailingUntilSeconds = 0.0;
	uint32 LastConfirmationGeneration = 0u;
	uint32 ActiveConfirmationGeneration = 0u;
	uint32 ActiveConfirmationFlags = 0u;
	uint32 ActiveConfirmationBridgeEpoch = 0u;
	uint32 ActiveConfirmationPlayerEpoch = 0u;
	uint32 ActiveConfirmationRequestSeq = 0u;
	uint64 ActiveConfirmationRequestId = 0u;
	uint32 ActiveConfirmationKind = 0u;
	uint32 ActiveConfirmationSourceIid = 0u;
	uint32 ActiveConfirmationTargetIid = 0u;
	uint32 ActiveConfirmationServerType = 0u;
	uint32 ActiveConfirmationServerContext = 0u;
	FString ActiveConfirmationText;
	bool bInventoryClientQuestion = false;
	bool bMovingClientQuestion = false;
	bool bEscapeRegistered = false;
#if WITH_DEV_AUTOMATION_TESTS
	/** Tests: the answer to a client question goes here instead of the bridge. */
	TFunction<bool(const FAcCraftingConfirmationState&, bool)> ConfirmationResponseSinkForTesting;
	/** Tests: object commands (a world use, an examine) go here instead of the bridge. */
	TFunction<void(uint32 Verb, uint32 Iid)> ObjectCommandSinkForTesting;
	/** Tests: the presentation IsPresentationLive reads (the native presentation mode, and whether retail's UI is hosted). */
	TOptional<EAcLegacyViewMode> PresentationModeForTesting;
	bool bRetailUiHostingForTesting = false;
	/** Tests: what the armed item takes, the native session's answer. */
	TFunction<bool(uint32 Iid)> AimTargetForTesting;
#endif
};
