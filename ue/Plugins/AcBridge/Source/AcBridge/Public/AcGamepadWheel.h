#pragma once

#include "Containers/Set.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"

/**
 * #9506: the wheel of windows under a held gamepad button: a stick or the D-pad marks one of its places, letting go of
 * the button chooses it. Pressed only for a moment the button does what it did without a wheel, on its release. While the
 * wheel is open every pad button and both sticks are its own, and a stick is nothing else's until it has come to rest.
 * One made for the right stick alone (the spell tabs') leaves the left to the character.
 */
class ACBRIDGE_API FAcGamepadWheel final
{
public:
	explicit FAcGamepadWheel(bool bInRightStickOnly = false, bool bInOffersChat = true)
		: bRightStickOnly(bInRightStickOnly), bOffersChat(bInOffersChat && !bInRightStickOnly) {}
	/** The wheel's button is down. With bAtOnce it has nothing else to do, and the wheel opens now. */
	void Hold(const FKeyEvent& Event, bool bAtOnce);
	bool IsOpen() const { return bOpen; }
	/** Down, and not yet told from a tap. */
	bool IsHeld() const { return Held.IsSet(); }
	FKey GetHeldKey() const { return Held ? Held->GetKey() : FKey(); }
	/** Closes with nothing chosen. The button's release does nothing more. */
	void Close();

	/** A pad button, before anything else sees it: whether it is the wheel's. */
	bool Press(const FKey& Key, bool bRepeat);
	bool Release(const FKey& Key);
	/** Key is pressed anew and not for the wheel: a release it never heard is no longer awaited. */
	void Forget(const FKey& Key) { Taken.Remove(Key); }
	void NoteStick(const FKey& Key, float Value);
	/** The sticks move nothing else: the wheel is open, or one pushed for it has not come to rest. */
	bool HoldsSticks() const { return bOpen || Left.bHeld || Right.bHeld; }

	void Tick(int32 PlaceCount, float StickDeadZone, float DeltaSeconds);
	/** The marked place, clockwise from the top. */
	int32 GetMarked() const { return bOpen ? Marked : INDEX_NONE; }
	/** The place chosen since the last call. */
	int32 TakeChosen();
	/** Chat was asked for since the last call: Y, while it is open, if it offers that. */
	bool TakeChat();
	/** The press of a button let go before the wheel opened, to be sent on as if it came now. */
	TOptional<FKeyEvent> TakeTap();
	/** TakeTap's press is on its way: not the wheel's again. */
	void SetSending(bool bNewSending) { bSending = bNewSending; }
	bool IsSending() const { return bSending; }

	/** The place a push points at, clockwise from the top. */
	static int32 FindPlace(const FVector2D& Push, int32 PlaceCount);

	/** Longer than a tap, short enough not to be waited for. */
	static constexpr float HoldSeconds = 0.25f;

private:
	struct FStick
	{
		FVector2D Value{FVector2D::ZeroVector};
		/** Where it was pushed when the button went down: walking, not choosing. */
		FVector2D Before{FVector2D::ZeroVector};
		/** Not yet back at rest since the wheel had it. */
		bool bHeld = false;
	};
	void Open();
	/** Where the sticks point, or nowhere. */
	FVector2D FindPush(float StickDeadZone);

	TOptional<FKeyEvent> Held;
	TOptional<FKeyEvent> Tapped;
	TSet<FKey> Taken;
	TSet<FKey> Directions;
	FStick Left;
	FStick Right;
	float Seconds = 0.0f;
	float RestSeconds = 0.0f;
	int32 Marked = INDEX_NONE;
	int32 Chosen = INDEX_NONE;
	bool bChat = false;
	bool bByStick = false;
	bool bOpen = false;
	bool bSending = false;
	/** Neither the left stick nor the D-pad, whose thumb may be on the wheel's own button, marks a place. */
	bool bRightStickOnly = false;
	bool bOffersChat = true;
};
