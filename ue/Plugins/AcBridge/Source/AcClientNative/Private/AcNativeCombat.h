#pragma once

#include "AcCore/AcCombatGameplay.h"
#include "AcNativeSessionTypes.h"
#include "ac_bridge_protocol.h"

#include <string_view>

namespace AcCore { struct FInboundMessage; }

struct FAcNativeCombatFeedback;

inline constexpr uint32 AcNativeMagicChatType = 7;
FString AcDecodeNativeCombatNarrowText(std::string_view Text);
bool AcProjectNativeCombatFeedback(const AcCore::FInboundMessage& Message, uint32 PlayerId,
	FAcNativeCombatFeedback& Out);
bool AcParseNativeMagicCombatFeedback(const FAcNativeGameplayText& Text, FAcNativeCombatFeedback& Out);

struct FAcNativeCombatStep
{
	std::vector<uint8> Bytes;
	const TCHAR* Notice = nullptr;
	FAcNativeAttackRequestSnapshot Attack{};
	// The stance Bytes asks for: the client takes it once sent (AcCore::SetSentPlayerCombatMode).
	AcCore::ECombatMode SentMode = AcCore::ECombatMode::Unknown;
};

enum class EAcNativeStanceRequest : uint8
{
	Accepted,
	// Another stance change is still waiting for the server.
	Pending,
	InPortal,
	// The player's mode is unknown, or what they hold cannot enter the mode.
	Incompatible
};

class FAcNativeCombat final
{
public:
	const TCHAR* ApplyInput(const FAcNativeCombatInput& Input, const AcCore::FShadowState& World,
		const AcCore::FCombatMotionState& Motion, uint32 Selection, double Now);
	// Asks the server for a stance, as the stance toggle does; Advance sends it once motion allows.
	// Asking for the current or the pending stance is accepted and changes nothing.
	EAcNativeStanceRequest RequestMode(AcCore::ECombatMode Target, const AcCore::FShadowState& World,
		const AcCore::FCombatMotionState& Motion, double Now);
	// Retail's ClientCombatSystem::AbortAutomaticAttack: an attack the server has, or its repeat, is cancelled and the
	// repeat pauses until the next attack request. New movement, taking control back from the server and a stance
	// change call it (#7431). Reason names the caller in the log.
	void AbortAutomaticAttack(const TCHAR* Reason);
	FAcNativeCombatStep Advance(const AcCore::FShadowState& World, const AcCore::FCombatMotionState& Motion,
		uint32 Selection, uint64 PlayerOptionBits, uint32 Sequence, double Now);
	void Observe(const AcCore::FInboundMessage& Message, uint32 PlayerId);
	void ObserveMoveToObject(uint32 TargetId);
	AcCombatBar MakeBar(AcCore::ECombatMode Mode, double Now, uint64 PlayerOptionBits,
		std::optional<float> JumpCharge) const;
	bool IsAttacking() const { return bAttackInProgress; }
	bool IsAwaitingAttackReply() const { return bAttackReplyPending; }
	// The player's advanced combat interface option, as last latched (ObserveCombatMode).
	bool IsAdvancedCombat() const { return bAdvancedCombat; }
	// An attack input waiting to be sent (for the stance, or the charge).
	bool IsAttackPending() const { return WaitingAttack.has_value() || Charge.IsBuilding(); }
	AcCore::ECombatMode GetRequestedMode() const { return RequestedMode; }
	// Latches player option 12 when the combat mode has changed since the last call, as retail does at
	// ClientCombatSystem::SetCombatMode. Advance calls it; call it before ApplyInput too, so input handled on the tick
	// a mode change arrives reads the new stance's latch.
	void ObserveCombatMode(AcCore::ECombatMode Mode, uint64 PlayerOptionBits);

private:
	struct FWaitingAttack
	{
		uint32 TargetId = 0;
		uint32 Height = 0;
		AcCore::ECombatMode Mode = AcCore::ECombatMode::Unknown;
		std::optional<double> PressedDuringStanceChange;
	};

	enum class ESliderFollowUpStage : uint8
	{
		WaitForPreviousSwing,
		WaitForChargedSwing,
		Ready,
	};

	struct FSliderFollowUp
	{
		AcCore::FTargetedAttack Attack{};
		AcCore::ECombatMode Mode = AcCore::ECombatMode::Unknown;
		ESliderFollowUpStage Stage = ESliderFollowUpStage::WaitForChargedSwing;
	};

	void ClearAttackInput();
	void ClearRepeatAttack();
	void QueueCancel(const TCHAR* Reason);
	void ClearSentAttack();

	AcCore::FAttackCharge Charge;
	AcCore::FAttackCharge RepeatCharge;
	AcCore::ECombatMode RequestedMode = AcCore::ECombatMode::Unknown;
	AcCore::ECombatMode RepeatMode = AcCore::ECombatMode::Unknown;
	// The stance the advanced combat interface was last latched in: retail reads player option 12 only when the
	// combat mode changes (ClientCombatSystem::SetCombatMode), so a change made in a stance applies at the next one.
	AcCore::ECombatMode LatchedMode = AcCore::ECombatMode::Unknown;
	std::optional<FWaitingAttack> WaitingAttack;
	// Why the pending cancel goes, for the log.
	const TCHAR* CancelReason = TEXT("");
	double ModeDeadline = 0.0;
	double AttackDeadline = 0.0;
	double ResponseDeadline = 0.0;
	float DesiredPower = 0.5f;
	float HeldRepeatCharge = 0.0f;
	AcCore::FTargetedAttack LastAttack{};
	// The melee follow-up waits for the server to start the charged swing.
	std::optional<FSliderFollowUp> SliderFollowUp;
	uint32 AttackHeight = AC_ATK_HEIGHT_MEDIUM;
	uint32 ObservedSelection = 0;
	uint32 UnansweredAttackTarget = 0;
	bool bModeSent = false;
	bool bAdvancedCombat = false;
	bool bInputHeld = false;
	bool bAttackReplyPending = false;
	bool bAttackInProgress = false;
	bool bMeleeSwingInProgress = false;
	// An attack or repeat cancel this client sent stays open until its AttackDone (retail's
	// attackServerResponsePending). A press builds only once it clears. The server's own repeat swings leave it clear,
	// so a press during a repeat charges at once (#7147).
	bool bAttackResponsePending = false;
	bool bRepeatCompletionPending = false;
	bool bRepeatPowerPending = false;
	bool bCancelPending = false;
};
