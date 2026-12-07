#pragma once

#include "CoreMinimal.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h" // the IPC contract (shared/include)

struct FAcWorldNameAckState;
THIRD_PARTY_INCLUDES_END

struct FAcInventoryOperationRequest
{
	uint64 RequestId = 0;
	uint32 PlayerEpoch = 0;
	uint64 InventoryGeneration = 0;
	uint64 ExternalGeneration = 0;
	uint64 VendorGeneration = 0;
	uint32 Action = AC_INVENTORY_ACTION_NONE;
	uint32 Flags = 0;
	uint32 SourceIid = 0;
	uint32 TargetIid = 0;
	uint32 DestinationIid = 0;
	uint32 OrdinalOrWieldLocation = 0;
	uint32 Quantity = 0;
	uint32 VendorSessionGeneration = 0;
	uint32 VendorCurrencyWcid = 0;
	uint32 VendorTotal = 0;
	TArray<AcVendorTransactionLine> VendorLines;
};

struct FAcInventoryOperationResultState
{
	uint32 PublishedSeq = 0;
	uint32 RequestSeq = 0;
	uint64 RequestId = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 Action = 0;
	uint32 State = 0;
	uint32 Error = 0;
	uint32 Flags = 0;
	uint32 SourceIid = 0;
	uint32 TargetIid = 0;
	uint32 NativeError = 0;
	uint64 ObservedInventoryGeneration = 0;
	uint64 ObservedExternalGeneration = 0;
	uint64 ObservedVendorGeneration = 0;
};

struct FAcCraftingOperationRequest
{
	uint64 RequestId = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint64 InventoryGeneration = 0;
	uint32 SessionGeneration = 0;
	uint32 ToolIid = 0;
	uint32 Flags = 0;
	TArray<uint32> ItemIids;
};

struct FAcCraftingOperationResultState
{
	uint32 PublishedSeq = 0;
	uint32 RequestSeq = 0;
	uint64 RequestId = 0;
	uint32 TerminalState = 0;
	uint32 SubmittedBridgeEpoch = 0;
	uint32 SubmittedPlayerEpoch = 0;
	uint32 ErrorCode = 0;
	uint32 Flags = 0;
	uint32 SkillUsed = 0;
	double PercentReturn = 0.0;
	uint32 AugmentationBonus = 0;
	uint64 ObservedInventoryGeneration = 0;
	TArray<uint32> UnsuitableIids;
	TArray<AcCraftingResultRow> Materials;
};

struct FAcCraftingConfirmationState
{
	uint32 Generation = 0;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 RequestSeq = 0;
	uint64 RequestId = 0;
	uint32 Kind = AC_CRAFTING_CONFIRMATION_KIND_NONE;
	uint32 SourceIid = 0;
	uint32 TargetIid = 0;
	uint32 ServerType = 0;
	uint32 ServerContext = 0;
	FString Text;
	bool IsActive() const
	{
		return (Flags & (AC_CRAFTING_CONFIRMATION_VALID |
			AC_CRAFTING_CONFIRMATION_ACTIVE)) ==
			(AC_CRAFTING_CONFIRMATION_VALID |
			 AC_CRAFTING_CONFIRMATION_ACTIVE);
	}
};

/** v139 (#2903): one edit, Apply or Cancel for retail's barber page (AcBarberRequest's operation fields). */
struct FAcBarberRequest
{
	uint32 Operation = AC_BARBER_OP_NONE;
	uint32 Target = 0;
	int32 Value = 0;
	float Shade = 0.0f;
};

/** v147 (#3225): one move, stalemate offer, resign or close for retail's chess board (AcMiniGameRequest's fields). */
struct FAcMiniGameRequest
{
	uint32 Operation = AC_MINIGAME_OP_NONE;
	/** MOVE: the squares, in board coordinates (x the file, y the rank, 0-7). */
	uint32 FromX = 0;
	uint32 FromY = 0;
	uint32 ToX = 0;
	uint32 ToY = 0;
	/** STALEMATE: 1 offers a stalemate, 0 takes the offer back. */
	uint32 Stalemate = 0;
};

struct FAcCharacterOperationRequest
{
	uint64 RequestId = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint64 ExpectedGeneration = 0;
	uint32 PlayerIid = 0;
	uint32 Operation = AC_CHARACTER_OPERATION_NONE;
	uint32 TargetId = 0;
	uint32 ExpectedAdvancementClass = 0;
	uint32 ExpectedBaseValue = 0;
	uint32 ExpectedEffectiveValue = 0;
};

struct FAcItemShortcutRequest
{
	uint64 RequestId = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint64 ExpectedGeneration = 0;
	uint32 Action = AC_ITEM_SHORTCUT_ACTION_NONE;
	uint32 SlotIndex = 0;
	uint32 ObjectIid = 0;
};

struct FAcItemShortcutResultState
{
	uint32 PublishedSeq = 0;
	uint32 RequestSeq = 0;
	uint64 RequestId = 0;
	uint32 SubmittedBridgeEpoch = 0;
	uint32 SubmittedPlayerEpoch = 0;
	uint32 Action = 0;
	uint32 SlotIndex = 0;
	uint32 ObjectIid = 0;
	uint32 TerminalState = 0;
	uint32 ErrorCode = 0;
	uint32 Flags = 0;
	uint32 BeforeObjectIid = 0;
	uint32 AfterObjectIid = 0;
	uint64 ObservedGeneration = 0;
};

struct FAcPlayerOptionRequest
{
	uint64 RequestId = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 ExpectedGeneration = 0;
	uint32 OptionId = 0;
	bool bDesiredValue = false;
};

struct FAcTitleRequest
{
	uint64 RequestId = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 ExpectedGeneration = 0;
	uint32 TitleId = 0;
};

struct FAcTitleResultState
{
	uint32 RequestSeq = 0;
	uint64 RequestId = 0;
	uint32 TerminalState = 0;
	uint32 ErrorCode = 0;
	uint64 ObservedGeneration = 0;
};

struct FAcContractActionRequest
{
	uint64 RequestId = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 ExpectedGeneration = 0;
	uint32 ContractId = 0;
};

struct FAcContractActionResultState
{
	uint32 RequestSeq = 0;
	uint64 RequestId = 0;
	uint32 TerminalState = 0;
	uint32 ErrorCode = 0;
	uint64 ObservedGeneration = 0;
};

struct FAcHousingActionRequest
{
	uint64 RequestId = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 ExpectedProfileGeneration = 0;
	uint32 Action = 0;
	uint32 MarkerIid = 0;
	bool bConfirmed = false;
	TArray<uint32> ItemIids;
};

struct FAcHousingActionResultState
{
	uint32 PublishedSeq = 0;
	uint32 RequestSeq = 0;
	uint64 RequestId = 0;
	uint32 State = 0;
	uint32 ErrorCode = 0;
	uint32 Flags = 0;
	uint64 ObservedProfileGeneration = 0;
};

struct FAcHousingManagementRequest
{
	uint64 RequestId = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 ExpectedAccessGeneration = 0;
	uint64 ExpectedHouseGeneration = 0;
	uint64 ExpectedHookGeneration = 0;
	uint32 Action = AC_HOUSING_ACTION_NONE;
	uint32 Value = 0;
	FString Name;
};

struct FAcHousingManagementResultState
{
	uint32 PublishedSeq = 0;
	uint32 RequestSeq = 0;
	uint64 RequestId = 0;
	uint32 State = 0;
	uint32 ErrorCode = 0;
	uint32 Flags = 0;
	uint64 ObservedAccessGeneration = 0;
	uint64 ObservedHouseGeneration = 0;
};

struct FAcSocialOperationRequest
{
	uint64 RequestId = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 ExpectedGeneration = 0;
	uint32 Operation = AC_SOCIAL_OPERATION_NONE;
	uint32 TargetIid = 0;
	uint32 Value = 0;
	uint32 InviteContext = 0;
	FString Name;
};

struct FAcSocialOperationResultState
{
	uint32 PublishedSeq = 0;
	uint32 RequestSeq = 0;
	uint64 RequestId = 0;
	uint32 Operation = 0;
	uint32 TargetIid = 0;
	uint32 Value = 0;
	uint32 TerminalState = 0;
	uint32 ErrorCode = 0;
	uint32 Flags = 0;
	uint64 ObservedGeneration = 0;
	uint32 ObservedLeaderIid = 0;
	uint32 ObservedMemberCount = 0;
	/** v130 (#2455): the server's WeenieError code with AC_SOCIAL_ERROR_SERVER_REFUSED, else 0. */
	uint32 ServerError = 0;
};

/** ADR 0046 P3-14b (v98): the bridge's answer to one background appraisal request. */
struct FAcAppraisalAckState
{
	uint32 BridgeEpoch = 0;
	uint32 RequestSeq = 0;
	uint32 Iid = 0;
	uint32 Result = AC_APPRAISAL_ACK_NONE;
};

/** ADR 0035 P1 (v112, #2191): the bridge's answer to one spell-favorite edit. */
struct FAcSpellFavoriteAckState
{
	uint32 BridgeEpoch = 0;
	uint32 RequestSeq = 0;
	uint32 Op = AC_SPELL_FAVORITE_OP_NONE;
	uint32 SpellId = 0;
	uint32 Result = AC_SPELL_FAVORITE_RESULT_NONE;
	int32 ObservedIndex = -1;
	uint32 ObservedCount = 0;
};

struct FAcPreWorldOperationRequest
{
	uint64 RequestId = 0;
	uint32 BridgeEpoch = 0;
	uint64 ExpectedGeneration = 0;
	uint32 Operation = AC_PREWORLD_OPERATION_NONE;
	uint32 TargetGid = 0;
	bool bHasCreationProposal = false;
	AcPreWorldCreationProposal CreationProposal{};
	FString DeletionConfirmedName;
};

/**
 * Writes the AcInput region of the bridge shared memory (reader->client channel).
 * Opens the EXISTING named section read/write -- it never creates it, so it can't lock
 * the writer (bridge) out. Input publications take the protocol's named mutex so
 * an exclusive harness writer can temporarily own the channel. Windows-only;
 * elsewhere it stays disconnected and Write() is a no-op.
 */
class ACBRIDGE_API FAcBridgeInputWriter
{
public:
	~FAcBridgeInputWriter();

	/**
	 * Try to open the existing shared section read/write. Cheap no-op if already open. Opens
	 * nothing (and closes an open section) while AC_BRIDGE_TEST_SECTION names a Harness section:
	 * UE is showing synthetic data then, so nothing it sends may reach a live client.
	 */
	bool EnsureOpen();
	void Close();
	bool IsConnected() const { return Shared != nullptr; }

	/**
	 * Publish the held-button state + flags + desired heading with a heartbeat (bumps
	 * seq). Call every frame while UE is driving -- the bridge releases all motion if
	 * the heartbeat stalls. No-op if not open or the section isn't the bridge's.
	 */
	void Write(uint32 Flags, uint32 Buttons, float DesiredHeadingDeg, uint32 AttackHeight);

	/**
	 * Hold AC_IN_COMBAT_TOGGLE set for the next `Frames` button writes (ADR 0024 C1d-A). The
	 * bridge edge-detects the rising edge and fires ClientCombatSystem::ToggleCombatMode once,
	 * so holding across a few writes guarantees the bridge (which reads at ~100 Hz) observes the
	 * press. This is the production combat/peace stance stimulus the cursor-cert harness drives
	 * (via the ac.Combat.Toggle console command) instead of the frida SetCombatMode path, which
	 * re-enters the EndScene pump (issue #531). One toggle from peace enters combat.
	 */
	bool RequestCombatToggle(int32 Frames);

	/**
	 * Issue a one-shot object command (Verb = AcUseVerb: use / select / examine) for
	 * an AC object id. Writes the verb+iid then bumps input.use_seq; the bridge
	 * edge-detects the counter and calls the client's own path on its main thread.
	 * ObjectId 0 is valid only for AC_USE_VERB_SELECT (deselect). Fire on player
	 * intent only (a click), never per-frame. No-op if not open/mismatched.
	 */
	void RequestObjectCommand(uint32 Verb, uint32 ObjectId);

	/** Publish a whitelisted one-shot animation-emote KEY motion id. */
	bool RequestAnimationEmote(uint32 MotionId);

	/**
	 * #3698 (v154): queue one of retail's keymap actions (its input action id and the input map that binds it),
	 * which the bridge hands to the client's own input dispatch, as a key press (bStart) or release does. False
	 * when not connected, the input mutex is contended, or the bridge has 16 not yet run.
	 */
	bool QueueRetailAction(uint32 Action, uint32 InputMap, bool bStart);

	/**
	 * Publish that UE has finished streaming `Landblock` (the teleport destination), so the
	 * bridge can release the withheld load-complete ack (v27, ADR 0012). Stores the landblock
	 * then bumps input.ue_ready_seq; the bridge releases once it matches AcTeleport.dest_landblock.
	 * Fire once per teleport (on readiness), not per-frame. No-op if not open/mismatched.
	 */
	void RequestReady(uint32 Landblock);

	/** Hold the v167 fast-portal level (AcInput.ue_fast_portal). False when the write did not happen. */
	bool SetFastPortal(bool bEnabled);

	/**
	 * Publish a one-shot spell-cast request as one atomic spell id + sequence pair.
	 * The bridge edge-detects the counter and calls the client's own CastSpell on its main
	 * thread. Returns false (no channel write) for spell id 0; a nonzero id is passed
	 * through and the CLIENT validates whether the spell exists. No-op if not open/mismatched.
	 */
	bool RequestSpellCast(uint32 SpellId);

	/** Publish a one-shot active-tab favorite selection through the v34 native UI path. */
	bool RequestSpellSelection(uint32 SpellId);

	/** Atomically request native favorite selection followed by cast only on success. */
	bool RequestFavoriteSpellCast(uint32 SpellId);

	/** Publish one desired combat-power slider intent through the v35 client-owned field. */
	bool RequestAttackPower(float Power);

	/** Publish one bounded UTF-8 command through the v30 native chat channel. */
	bool RequestChatCommand(const FString& Command);

	/** Request the client's own deferred logoff to character select (v54). Payload-free:
	 *  the bumped sequence IS the request. */
	bool RequestLogoff();

	/**
	 * ADR 0046 P3-14b (v98): publish one background appraisal of Iid. The bridge sends it through
	 * the client's CM_Item::Event_Appraise, which never selects the item, and answers it in the
	 * appraisal ack. Returns the request's sequence, or 0 when nothing was published (not
	 * connected, the input mutex contended, a mismatched section, or iid 0). Not a player command.
	 */
	uint32 RequestAppraisal(uint32 Iid);

	/** The bridge's latest appraisal ack, read through its seqlock; false without a stable copy. */
	bool ReadAppraisalAck(FAcAppraisalAckState& Out) const;

	/**
	 * ADR 0035 P1 (v112, #2191): publish one edit of the open spell tab's favorites -- Op PLACE inserts
	 * SpellId before Position (== ExpectedTabCount appends; a spell the tab holds moves), REMOVE takes it
	 * out -- bound to the tab and count UE decided from. The bridge makes the client's own call and
	 * answers in the spell-favorite ack. Returns the request's sequence, or 0 when nothing was published
	 * (not connected, the input mutex contended, a mismatched section, op NONE, or spell 0 for an edit;
	 * SELECT_TAB, v116, takes none). SourceTabPlusOne is PLACE_IN_TAB's optional source tab (v133, #2590: 0 none,
	 * else the tab + 1 the spell moves out of in the same client frame); 0 for every other op.
	 */
	uint32 RequestSpellFavorite(uint32 Op, uint32 SpellId, uint32 Tab, uint32 Position, uint32 ExpectedTabCount,
		uint32 SourceTabPlusOne);

	/** The bridge's latest spell-favorite ack, read through its seqlock; false without a stable copy. */
	bool ReadSpellFavoriteAck(FAcSpellFavoriteAckState& Out) const;

	/**
	 * #2199 (v115, WT-2): ask the bridge for the client's own name for Iid (the world tooltip's name
	 * query). The bridge answers on the client main thread in the world-name ack. Returns the request's
	 * sequence, or 0 when nothing was published (not connected, the input mutex contended, a mismatched
	 * section, or iid 0). A read: not a player command.
	 */
	uint32 RequestWorldName(uint32 Iid);

	/** The bridge's latest world-name ack, read through its seqlock; false without a stable copy. */
	bool ReadWorldNameAck(FAcWorldNameAckState& Out) const;

	/**
	 * FPlatformTime seconds when this writer last published a one-shot player command (an
	 * object command, a cast or spell selection, chat, an emote, a combat toggle, a logoff); 0
	 * before any. Background work yields to the player for a moment after one.
	 */
	double GetLastCommandSeconds() const { return LastCommandSeconds; }

	/** ADR 0022 consumer-ready/request heartbeat. The producer stops all full-frame
	 * work within one second if this publication disappears. */
	bool WriteLegacyViewControl(bool bConsumerReady, bool bRequested,
		uint32 RequestSeq, bool bHideClientUi);

	/** Publish the viewport size the hidden client's frames are shown at (protocol v136
	 * AcClientDisplayRequest, #2836); 0 x 0 withdraws the request. The bridge picks the
	 * client resolution from it. */
	bool WriteClientDisplayRequest(uint32 Width, uint32 Height);

	/** Publish the retail camera override request (protocol v142 AcRetailCameraRequest, #2892 P3):
	 * the pose the hidden client's camera takes, in AC terms. Every call bumps the request's seq,
	 * which the bridge also reads as the heartbeat, so republish every tick while it should hold;
	 * bEnabled false lets the client's own camera go back. */
	bool WriteRetailCameraRequest(bool bEnabled, uint32 CellId, const float Origin[3],
		const float Rotation[4], float VerticalFov);

	/** The bridge's v142 retail camera status (an AcRetailCameraState and the request seq it is
	 * for); false when not connected or mid-write. */
	bool ReadRetailCameraStatus(uint32& OutState, uint32& OutRequestSeq, uint32& OutHeldFrames) const;

	/** Publish an ADR 0025 audio-mode request (protocol v62 AcAudioRequest). UE is the sole
	 * writer; this seqlock-writes {mode_gen, desired_mode} under the input mutex. The caller
	 * owns the mode_gen policy (strictly newer than the last acked to be actionable, skip 0);
	 * this is a pure publication primitive. DesiredMode is an AcAudioMode: REPLAY makes UE the
	 * audible owner; EMITTING authorizes direct client audio for Original View. Returns false if not connected, the input
	 * mutex could not be taken, or magic/version mismatch. */
	bool WriteAudioRequest(uint32 ModeGen, uint32 DesiredMode);

	/** Publish one non-coalescing ADR 0022 P2 event. The writer fills its queue
	 * sequence; BridgeEpoch and ModeGeneration must already name the live mode. */
	bool SubmitLegacyInput(AcLegacyInputEvent Event, uint32& OutSequence);

	/** Drain every ordered bridge result currently available and acknowledge the
	 * result publications. Status/cursor are sampled from the same channel. */
	uint32 DrainLegacyInputResults(TArray<AcLegacyInputResult>& Out,
		uint32& OutStatusFlags, uint32& OutFailure, uint32& OutCursorDid,
		uint32& OutCursorSeq);

	/** Non-coalescing ADR 0017 request publication. P0 transport is live but the
	 * bridge deliberately returns NOT_IMPLEMENTED until P2 wires native shims. */
	bool SubmitInventoryOperation(const FAcInventoryOperationRequest& Request);

	/** Copy every retained result since InOutCursor and acknowledge copied
	 * terminals under the input mutex. Returns records appended to Out and the
	 * current AcInventoryOperationResultsFlags in OutResultFlags. */
	uint32 DrainInventoryOperationResults(uint32& InOutCursor,
		TArray<FAcInventoryOperationResultState>& Out, uint32& OutDropped,
		uint32& OutResultFlags);
	/**
	 * v106 (#1946): ask whether SourceIid would take TargetIid (the target-mode hover question; 0/0
	 * withdraws it). A new pair is a new question; the same pair is left alone.
	 */
	void SetTargetQuery(uint32 SourceIid, uint32 TargetIid);
	/** The bridge's AcTargetQueryResult for the pair asked now; AC_TARGET_QUERY_NONE until it answers that pair. */
	uint32 ReadTargetQueryAnswer(uint32 SourceIid, uint32 TargetIid) const;

	bool SubmitCraftingOperation(const FAcCraftingOperationRequest& Request,
		uint32& OutRequestSeq);
	bool ReadCraftingOperationResult(uint32& InOutLastSeq,
		FAcCraftingOperationResultState& Out);
	bool ReadCraftingConfirmation(uint32& InOutGeneration,
		FAcCraftingConfirmationState& Out);
	bool SubmitCraftingConfirmationResponse(
		const FAcCraftingConfirmationState& Confirmation, bool bAccept);
	/**
	 * v138 (#2902): answer the yes/no Serial the bridge of BridgeEpoch published. False when the bridge has not
	 * taken the last answer yet, or the mapping is not this protocol's. The dialogs are read by
	 * FAcBridgeReader::ReadServerDialogs.
	 */
	bool SubmitServerDialogResponse(uint32 BridgeEpoch, uint32 Serial, bool bYes);
	/**
	 * v182 (#5387): move (AC_RETAIL_UI_WINDOW_OP_MOVE: A, B = x, y) or resize (AC_RETAIL_UI_WINDOW_OP_RESIZE: A, B =
	 * width, height) the retail client's gameplay window ElementId through the window's own MoveTo / ResizeTo, which
	 * store the box in its player module; v195: show or hide it (AC_RETAIL_UI_WINDOW_OP_SET_VISIBLE: A = 1 show, 0 hide)
	 * through its own SetVisible. False while the bridge has not answered the last request, or the mapping is not this
	 * protocol's.
	 */
	bool RequestRetailUiWindow(uint32 ElementId, uint32 Op, int32 A, int32 B);
	bool RequestRetailChatHistory(uint32& OutSequence);
	bool SubmitRetailSpellbook(const AcSpellbookRequest& Edit, uint32& OutSequence);
	bool ReadRetailSpellbookDispatch(uint32 Sequence, const AcSpellbookRequest& Edit, uint32& OutResult);
	/**
	 * v139: send Request for the barber session SessionGeneration of the bridge of BridgeEpoch; OutPublishSeq is
	 * the request's publish_seq (the session's last_request_seq once the bridge took it). False when the bridge
	 * has not taken the last request yet, or the mapping is not this protocol's.
	 */
	bool SubmitBarberRequest(uint32 BridgeEpoch, uint32 SessionGeneration, const FAcBarberRequest& Request,
		uint32& OutPublishSeq);
	/**
	 * v144 (#3019): send Operation (AcTradeOperation) for the trade SessionGeneration of the bridge of BridgeEpoch, with
	 * TargetIid (OPEN: the player; ADD: the item); OutPublishSeq is the request's seq. False when the bridge has not
	 * taken the last request yet, or the mapping is not this protocol's.
	 */
	bool SubmitTradeRequest(uint32 BridgeEpoch, uint32 SessionGeneration, uint32 Operation, uint32 TargetIid,
		uint32& OutPublishSeq);
	/**
	 * v146 (#3209): send Operation (AcSpellEndowmentOperation) for the endowment ItemIid of the bridge of BridgeEpoch
	 * (SELECT: on Tab, the open tab); OutPublishSeq is the request's seq. False when the bridge has not taken the last
	 * request yet, or the mapping is not this protocol's.
	 */
	bool SubmitSpellEndowmentRequest(uint32 BridgeEpoch, uint32 Operation, uint32 Tab, uint32 ItemIid,
		uint32& OutPublishSeq);
	/**
	 * v147 (#3225): send Request for the chess game GameGeneration of the bridge of BridgeEpoch; OutPublishSeq is the
	 * request's seq (the session's last_request_seq once the bridge took it). False when the bridge has not taken the
	 * last request yet, or the mapping is not this protocol's.
	 */
	bool SubmitMiniGameRequest(uint32 BridgeEpoch, uint32 GameGeneration, const FAcMiniGameRequest& Request,
		uint32& OutPublishSeq);
	/**
	 * v159 (#3987): send Operation (AcBookOperation; SHOW_PAGE shows Page) for the book BookGeneration of the bridge of
	 * BridgeEpoch; OutPublishSeq is the request's seq (the session's last_request_seq once the bridge took it). False
	 * when the bridge has not taken the last request yet, or the mapping is not this protocol's. SET_PAGE_TEXT carries
	 * its text, so it goes through SubmitBookPageText.
	 */
	bool SubmitBookRequest(uint32 BridgeEpoch, uint32 BookGeneration, uint32 Operation, int32 Page,
		uint32& OutPublishSeq);
	/**
	 * v160 (#3987): send SET_PAGE_TEXT for Page with Text (written as Windows-1252 into the book text before the request,
	 * under the same input-mutex hold) for the book BookGeneration of the bridge of BridgeEpoch. False when the bridge
	 * has not taken the last request yet, the mapping is not this protocol's, or Text holds a character the code page
	 * cannot carry or does not fit.
	 */
	bool SubmitBookPageText(uint32 BridgeEpoch, uint32 BookGeneration, int32 Page, const FString& Text,
		uint32& OutPublishSeq);
	/**
	 * v161 (#4010): send Text (Windows-1252; empty erases) as the inscription of the item Iid, for the bridge of
	 * BridgeEpoch; OutPublishSeq is the request's seq (the answer's once the bridge has answered,
	 * FAcBridgeReader::ReadInscriptionAnswer). False when the last request has no answer yet, the mapping is not this
	 * protocol's, or Text holds a character the code page cannot carry or does not fit.
	 */
	bool SubmitInscription(uint32 BridgeEpoch, uint32 Iid, const FString& Text, uint32& OutPublishSeq);

	/** Publish one non-coalescing, snapshot-bound ADR 0018 semantic request. */
	bool SubmitCharacterOperation(const FAcCharacterOperationRequest& Request,
		uint32& OutRequestSeq);

	/** Acknowledge a process-owned ADR 0018 terminal only while its control,
	 * result, and mailbox identities still form one coherent publication. */
	bool AcknowledgeCharacterOperationResult(uint32 PublishedSeq,
		uint32 RequestSeq, uint64 RequestId, uint32 TerminalState);

	/** Publish one snapshot-bound retail shortcut assignment/removal. */
	bool SubmitItemShortcut(const FAcItemShortcutRequest& Request,
		uint32& OutRequestSeq);
	/**
	 * The shortcut mailbox would take a request now (#2230): nothing pending, and the bridge has cleared the
	 * last request's acknowledged terminal, which it does on its next tick after the result is read. Advisory
	 * (read without the input lock); SubmitItemShortcut checks again under it.
	 */
	bool IsItemShortcutMailboxIdle() const;

	/** Copy and acknowledge one retained v52 shortcut terminal. */
	bool ReadItemShortcutResult(uint32& InOutLastSeq,
		FAcItemShortcutResultState& Out);

	/** Publish one non-coalescing, snapshot-bound ADR 0021 P4 option write. */
	bool SubmitPlayerOption(const FAcPlayerOptionRequest& Request,
		uint32& OutRequestSeq);

	/** Acknowledge one identity-matched ADR 0021 P4 retained terminal. */
	bool AcknowledgePlayerOptionResult(uint32 PublishedSeq,
		uint32 RequestSeq, uint64 RequestId, uint32 TerminalState);

	/** Publish one snapshot-bound ADR 0036 native display-title request. */
	bool SubmitTitle(const FAcTitleRequest& Request, uint32& OutRequestSeq);

	/** Copy one exact retained title terminal without acknowledging it. */
	bool ReadTitleResult(uint32 RequestSeq, uint64 RequestId,
		FAcTitleResultState& Out);

	/** Acknowledge one exact retained title terminal. */
	bool AcknowledgeTitleResult(uint32 RequestSeq, uint64 RequestId,
		uint32 TerminalState);

	/** Release a retained title terminal whose originating UI instance is gone.
	 * OutSettled is true only when the mailbox is idle or this call consumed the
	 * orphan, so a native request still in flight keeps the bounded cleanup poll alive. */
	bool AcknowledgeOrphanedTitleResult(bool& OutSettled);

	/**
	 * Publish one ADR 0043 in-world action: SET_LIGHTING_PHASE. Applies the AC-authored
	 * outdoor time-of-day `Phase` in [0,1) through the client's own GameTime /
	 * CRegionDesc::GetLighting / LScape::SetDayLight (sun, ambient AND the moons move
	 * together), or restores the normal client clock when bRestore. Same mailbox and
	 * seqlock discipline as the MCP `set_client_lighting_phase` tool (one action outstanding;
	 * a prior request still in flight refuses). OutPublishSeq is the published sequence to
	 * poll with ReadActionResult. Returns false if not connected, the mutex could not be
	 * taken, magic/version mismatch, the phase is out of range, or the slot is busy.
	 */
	bool SubmitLightingPhase(float Phase, bool bRestore, uint32& OutPublishSeq);

	/**
	 * Publish one v137 in-world action: SET_WEATHER_DAY_GROUP. Pins the client's weather day
	 * group to DayGroup (one of Dereth's 20; AC_WEATHER_DAY_GROUP_* name one per kind) until
	 * restore or a bridge eject, so the client's own sky and its rain/thunder scripts follow,
	 * or releases the pin when bRestore. Same mailbox, discipline and return contract as
	 * SubmitLightingPhase (the MCP `set_client_weather` tool is the other writer).
	 */
	bool SubmitWeatherDayGroup(uint32 DayGroup, bool bRestore, uint32& OutPublishSeq);

	/**
	 * Read the bridge-echoed terminal result for an action published with SubmitLightingPhase
	 * or SubmitWeatherDayGroup.
	 * Returns true once the result for PublishSeq is stable, with the AcActionTerminalState
	 * and AcActionError; acknowledges the slot so the next action can publish. Also returns
	 * true with AC_ACTION_TERMINAL_NONE when the request was superseded (another writer --
	 * the MCP server -- has published past it, so no result will ever arrive). False while
	 * the bridge has not answered yet.
	 */
	bool ReadActionResult(uint32 PublishSeq, uint32& OutTerminalState, uint32& OutErrorCode);

	/** Publish one snapshot-bound ADR 0037 Contract Abandon request. */
	bool SubmitContractAbandon(const FAcContractActionRequest& Request,
		uint32& OutRequestSeq);

	/** Copy one exact retained Contract Abandon terminal without acknowledging it. */
	bool ReadContractActionResult(uint32 RequestSeq, uint64 RequestId,
		FAcContractActionResultState& Out);

	/** Acknowledge one exact retained Contract Abandon terminal. */
	bool AcknowledgeContractActionResult(uint32 RequestSeq, uint64 RequestId,
		uint32 TerminalState);

	/** Consume an orphaned Contract Abandon terminal after its UI/domain instance is gone. */
	bool AcknowledgeOrphanedContractActionResult(bool& OutSettled);

	/** Publish one snapshot-bound ADR 0038 purchase or maintenance request. */
	bool SubmitHousingAction(const FAcHousingActionRequest& Request,
		uint32& OutRequestSeq);
	bool ReadHousingActionResult(uint32 RequestSeq, uint64 RequestId,
		FAcHousingActionResultState& Out);
	bool AcknowledgeHousingActionResult(uint32 PublishedSeq,
		uint32 RequestSeq, uint64 RequestId, uint32 TerminalState);
	bool AcknowledgeOrphanedHousingActionResult(bool& OutSettled);
	bool SubmitHousingManagement(const FAcHousingManagementRequest& Request,
		uint32& OutRequestSeq);
	bool ReadHousingManagementResult(uint32 RequestSeq, uint64 RequestId,
		FAcHousingManagementResultState& Out);
	bool AcknowledgeHousingManagementResult(uint32 PublishedSeq,
		uint32 RequestSeq, uint64 RequestId, uint32 TerminalState);
	bool AcknowledgeOrphanedHousingManagementResult(bool& OutSettled);

	/** Publish one snapshot-bound ADR 0034 semantic Social request. */
	bool SubmitSocialOperation(const FAcSocialOperationRequest& Request,
		uint32& OutRequestSeq);

	/** Copy and acknowledge one retained ADR 0034 Social terminal. */
	bool ReadSocialOperationResult(uint32& InOutLastSeq,
		FAcSocialOperationResultState& Out);

	/** Publish one non-coalescing, roster-bound ADR 0020 request. */
	bool SubmitPreWorldOperation(const FAcPreWorldOperationRequest& Request,
		uint32& OutRequestSeq);

	/** Acknowledge one identity-matched ADR 0020 retained terminal. */
	bool AcknowledgePreWorldOperationResult(uint32 PublishedSeq,
		uint32 RequestSeq, uint64 RequestId, uint32 TerminalState);

	/**
	 * Publish the debug-control block (developer-menu overrides) with a heartbeat
	 * (bumps debug.seq). Call every frame while the menu is open -- the bridge
	 * reverts all overrides if the heartbeat stalls. Vectors use the CLIENT's
	 * conventions (see AcDebugControl in the contract): SunDir points toward the
	 * sun and its length is the intensity factor; colors are linear RGB 0..1.
	 * No-op if not open or the section isn't the bridge's.
	 */
	void WriteDebug(uint32 Flags, const FVector3f& SunDir, const FVector3f& SunColor,
	                const FVector3f& AmbientColor);

private:
	/** v152 (#3490): fill InOutAck's icons from the world-name art when it answers the same request. */
	void ReadWorldNameArt(FAcWorldNameAckState& InOutAck) const;
	/** Automation tests attach a caller-owned shared block (AcSettingsVividTargetingTests.cpp). */
	friend struct FAcBridgeInputWriterTestAccess;

	bool TryLockInput(uint32 WaitMilliseconds = 0u);
	void UnlockInput();
	/** Publish one action-mailbox request; every payload field the operation does not use is zeroed. */
	bool SubmitAction(uint32 Operation, uint32 Flags, uint32 LightingPhaseBits, uint32 WeatherDayGroup,
		uint32& OutPublishSeq);
	void NoteCommand();

	void* MappingHandle = nullptr;  // HANDLE to the file mapping
	void* InputMutexHandle = nullptr; // HANDLE to the named input-writer mutex
	AcBridgeShared* Shared = nullptr; // mutable view (read/write)
	// >0 while a RequestCombatToggle pulse is active; each Write OR's AC_IN_COMBAT_TOGGLE into
	// the button mask and decrements it (C1d-A). Game-thread only, like every Write.
	int32 PendingCombatToggleFrames = 0;
	double LastCommandSeconds = 0.0;
};
