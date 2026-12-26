#pragma once

#include "Containers/Map.h"
#include "Framework/Application/IInputProcessor.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "InputCoreTypes.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

/**
 * #9732: keeps the gamepad from the game, its menus and the editor while another program is in front. Windows gives a
 * pad to every program, and Slate reads it whichever is in front.
 *
 * Losing focus lets go of what is held. A control down as focus returns does nothing until it has been released once.
 * The pad is still read all the while (Slate.RequireFocusForGamepadInput stops that), or a running motor would never
 * hear its stop.
 */
class FAcGamepadFocusGate final : public IInputProcessor
{
public:
	/**
	 * Focus gone for less than this is still focus: a window changing its mode or handing over to a dialog drops it for a
	 * moment.
	 */
	static constexpr float GraceSeconds = 0.25f;
	/**
	 * A control down says so again and again (a button repeats within 0.2 s, a stick speaks every frame). One silent this
	 * long is up, though its release never came: the pad was unplugged, or came back as another device.
	 */
	static constexpr float SilenceSeconds = 0.6f;

	FAcGamepadFocusGate(TFunction<bool()> InHasFocus, TFunction<float()> InStickDeadZone);

	/** One frame: notices focus going, and forgets the controls that have gone silent. */
	void Advance(float DeltaSeconds, FSlateApplication& Slate);

	virtual void Tick(const float DeltaTime, FSlateApplication& Slate, TSharedRef<ICursor>) override { Advance(DeltaTime, Slate); }
	virtual bool HandleKeyDownEvent(FSlateApplication& Slate, const FKeyEvent& Event) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& Slate, const FKeyEvent& Event) override;
	virtual bool HandleAnalogInputEvent(FSlateApplication& Slate, const FAnalogInputEvent& Event) override;
	virtual const TCHAR* GetDebugName() const override { return TEXT("MattekarGamepadFocusGate"); }

private:
	/** A button, a whole stick or a trigger's axis, on one pad. */
	using FControl = TPair<FInputDeviceId, FKey>;
	/** A control that is down. */
	struct FHeld
	{
		TOptional<int32> User;
		/** A stick's place; a trigger's pull is its X. */
		FVector2D Value{FVector2D::ZeroVector};
		float SilentSeconds = 0.0f;
		/** Kept from the game until it is released. */
		bool bIgnored = false;
	};

	bool IsAway();
	void LetGo(FSlateApplication& Slate);

	TFunction<bool()> HasFocus;
	TFunction<float()> StickDeadZone;
	TMap<FControl, FHeld> Held;
	float UnfocusedSeconds = 0.0f;
	bool bAway = false;
	/** The releases below are the gate's own. */
	bool bLettingGo = false;
};
