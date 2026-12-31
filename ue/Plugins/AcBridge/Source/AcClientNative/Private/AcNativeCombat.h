#pragma once

#include "AcCore/AcClientRuleProfile.h"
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
	// Why the input is refused, for the player, else null. The text lasts until the next call.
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
	// A plugin's attack (a Decal plugin, Rynth) asks for its own power: call it just before that attack's Press. The
	// power goes into that attack and its repeats only, never into the player's power slider, as a plugin's write reaches
	// retail's ClientCombatSystem but never the combat bar's slider, which only the player moves (#8316).
	void RequestPluginAttackPower(float Power);
	FAcNativeCombatStep Advance(const AcCore::FShadowState& World, const AcCore::FCombatMotionState& Motion,
		uint32 Selection, uint64 PlayerOptionBits, uint32 Sequence, double Now,
		const AcCore::FClientRuleProfile& Rules = AcCore::RetailClientRules);
	// Ends a started attack whose server AttackDone never arrived after StartedAttackSeconds (#9623).
	FAcNativeCombatStep ExpireTimedOutAttack(uint32 Sequence, double Now);
	void Observe(const AcCore::FInboundMessage& Message, uint32 PlayerId);
	void ObserveMoveToObject(uint32 TargetId);
	// How long an attack the server started may last without its AttackDone. The slowest measured on ACE is 3.8 s (a
	// two-handed axe at the server's lowest speed); GDLE counts up to 2 s of charge into the attack as well.
	static constexpr double StartedAttackSeconds = 10.0;
	AcCombatBar MakeBar(AcCore::ECombatMode Mode, double Now, uint64 PlayerOptionBits,
		std::optional<float> JumpCharge) const;
	bool IsAttacking() const { return bAttackInProgress; }
	/** Whom the player attacks, or did until moments ago; else 0. */
	uint32 GetRecentAttackTarget(double Now) const { return Now <= LastAttackLiveAt + RecentAttackSeconds ? LastAttack.TargetId : 0u; }
	/** The attack is to be cancelled at the next Advance. */
	bool IsCancelPending() const { return bCancelPending; }
	// How long ago the server started the attack under way; 0 with none.
	double GetAttackSeconds(double Now) const { return AttackStartedAt ? Now - *AttackStartedAt : 0.0; }
	bool IsRepeatingAttack() const { return RepeatMode != AcCore::ECombatMode::Unknown || bRestartsRepeat; }
	bool IsAwaitingAttackReply() const { return bAttackReplyPending; }
	// The player's advanced combat interface option, as last latched (ObserveCombatMode).
	bool IsAdvancedCombat() const { return bAdvancedCombat; }
	// An attack input waiting to be sent (for the stance, or the charge).
	bool IsAttackPending() const { return WaitingAttack.has_value() || Charge.IsBuilding() || PausedAttack.has_value(); }
	AcCore::ECombatMode GetRequestedMode() const { return RequestedMode; }
	// The power the player's slider asks for (retail's m_rUIRequestedPower).
	float GetDesiredPower() const { return DesiredPower; }
	// Latches player option 12 when the combat mode has changed since the last call, as retail does at
	// ClientCombatSystem::SetCombatMode. Advance calls it; call it before ApplyInput too, so input handled on the tick
	// a mode change arrives reads the new stance's latch.
	void ObserveCombatMode(AcCore::ECombatMode Mode, uint64 PlayerOptionBits);

private:
	// A Press with bDrawsWeapon: takes the default stance from peace and attacks once there.
	const TCHAR* DrawAndAttack(const FAcNativeCombatInput& Input, const AcCore::FShadowState& World,
		const AcCore::FCombatMotionState& Motion, double Now);
	struct FWaitingAttack
	{
		uint32 TargetId = 0;
		uint32 Height = 0;
		AcCore::ECombatMode Mode = AcCore::ECombatMode::Unknown;
		std::optional<double> PressedDuringStanceChange;
		/** An attack that opens the fight: it keeps TargetId with the advanced interface too, which else takes the selection. */
		bool bKeepsTarget = false;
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

	FAcNativeCombatStep SendAttack(const AcCore::FTargetedAttack& Attack, AcCore::ECombatMode Mode, bool bAutoRepeat,
		uint32 Sequence, double Now);
	// Starts the server's pause at a completion Observe saw.
	void AdvanceAttackPause(double Now, double ServerAttackPause);
	// A server with an attack pause refused a request: the repeat goes on, and the request goes again after the pause.
	// False when it was refused too often, or nothing repeats.
	bool RetryRefusedAttack();
	void ClearAttackInput();
	void ClearRepeatAttack();
	void QueueCancel(const TCHAR* Reason);
	void ClearSentAttack();
	// Where a request ends the attack under way (bRequestEndsSwing): cancels the server's repeat, so that the waiting
	// attack goes once the server has answered.
	FAcNativeCombatStep CancelServerRepeat(uint32 Sequence, double Now);
	// Drops an attack that would have gone on with the repeat at the slider's power.
	void ClearRepeatRestart();

	// The last stance refusal that names what the player holds; ApplyInput returns it.
	FString StanceRefusal;
	AcCore::FAttackCharge Charge;
	AcCore::FAttackCharge RepeatCharge;
	AcCore::ECombatMode RequestedMode = AcCore::ECombatMode::Unknown;
	AcCore::ECombatMode RepeatMode = AcCore::ECombatMode::Unknown;
	// The stance the advanced combat interface was last latched in: retail reads player option 12 only when the
	// combat mode changes (ClientCombatSystem::SetCombatMode), so a change made in a stance applies at the next one.
	AcCore::ECombatMode LatchedMode = AcCore::ECombatMode::Unknown;
	// A magic or melee stance confirmed by our own sent mode, watched for the server putting the player back in peace:
	// ACE refuses magic without a caster, and melee with a caster or missile weapon, that way and says nothing (#8665).
	AcCore::ECombatMode RefusalWatchMode = AcCore::ECombatMode::Unknown;
	std::optional<FWaitingAttack> WaitingAttack;
	// Why the pending cancel goes, for the log.
	const TCHAR* CancelReason = TEXT("");
	double ModeDeadline = 0.0;
	double RefusalWatchDeadline = 0.0;
	double AttackDeadline = 0.0;
	// Stamped by the first Advance after CommenceAttack, whose Observe has no clock.
	std::optional<double> AttackStartedAt;
	double ResponseDeadline = 0.0;
	// The player's power slider: only the player's own power input moves it.
	float DesiredPower = 0.5f;
	// The power attacks charge to and repeat at: the slider's, or a plugin's for the plugin's own attack.
	float AttackPower = 0.5f;
	// A plugin's power, waiting for the Press it belongs to.
	std::optional<float> PluginPower;
	float HeldRepeatCharge = 0.0f;
	AcCore::FTargetedAttack LastAttack{};
	// When LastAttack was last sent, under way or repeating.
	double LastAttackLiveAt = 0.0;
	// An arrow can land this long after its attack is done.
	static constexpr double RecentAttackSeconds = 5.0;
	// The melee follow-up waits for the server to start the charged swing.
	std::optional<FSliderFollowUp> SliderFollowUp;
	// A charged attack ready to go, kept while the server's pause after a swing lasts.
	std::optional<AcCore::FTargetedAttack> PausedAttack;
	bool bPausedAttackKeepsTarget = false;
	// The server's AttackPause, as Advance last got it, and when the pause under way ends.
	double AttackPause = 0.0;
	double AttackPauseUntil = 0.0;
	// The server's bRequestEndsSwing, as Advance last got it.
	bool bRequestEndsSwing = false;
	int32 RefusedAttacks = 0;
	uint32 AttackHeight = AC_ATK_HEIGHT_MEDIUM;
	uint32 ObservedSelection = 0;
	uint32 UnansweredAttackTarget = 0;
	bool bModeSent = false;
	bool bAdvancedCombat = false;
	bool bInputHeld = false;
	/** The slider was set for the attack being held, or released and still building: it goes at that power. */
	bool bAttackAtSlider = false;
	bool bAttackReplyPending = false;
	bool bAttackInProgress = false;
	bool bMeleeSwingInProgress = false;
	// An attack or repeat cancel this client sent stays open until its AttackDone (retail's
	// attackServerResponsePending). A press builds only once it clears. The server's own repeat swings leave it clear,
	// so a press during a repeat charges at once (#7147).
	bool bAttackResponsePending = false;
	bool bRepeatCompletionPending = false;
	bool bRepeatPowerPending = false;
	// WaitingAttack, and then Charge, goes on with a repeat cancelled to change its power; the player pressed nothing.
	bool bRestartsRepeat = false;
	bool bAttackPauseStarts = false;
	bool bResendRefusedAttack = false;
	bool bCancelPending = false;
};
