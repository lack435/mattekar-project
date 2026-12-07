#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "HAL/Platform.h"
#include "InputCoreTypes.h"
#include "Math/Vector2D.h"
#include "ac_decal_overlay.h"

class FSlateApplication;
struct FGeometry;

/**
 * #7045: a Decal plugin's own posted input on the native backend. Stock acclient's window procedure takes a message a
 * plugin posts to the game window as it takes the player's, so a plugin such as Mag-Tools drives the retail UI by
 * posting clicks and keys. In Original View UE replays them through Slate as the player's input, at the overlay
 * pixel a pointer message names. This is what UE holds of them between messages.
 */
struct FAcPluginInputState
{
	/** The plugin's posted Shift, Control and Alt: the posted keys type with these, as the sidecar translates them. */
	bool bShiftDown = false;
	bool bControlDown = false;
	bool bAltDown = false;
	/** The keys and buttons Slate holds pressed from a replay: each one's release reaches Slate however focus moved. */
	TSet<uint32> SlateKeys;
	TSet<FKey> SlateButtons;
	/** Where the last replayed pointer message acted (absolute), for releasing its buttons. */
	FVector2D LastPointer{FVector2D::ZeroVector};
};

/**
 * Replays a plugin's posted pointer message (WM_MOUSEMOVE to WM_MBUTTONDBLCLK) through Slate at the window pixel in
 * LParam, OverlayGeometry's local space being the sidecar window's pixels.
 */
void AcReplayPluginPointer(FSlateApplication& SlateApp, const FGeometry& OverlayGeometry, uint32 Message, uint32 WParam,
	uint32 LParam, FAcPluginInputState& State);

/**
 * The character a plugin's posted key press types, as the sidecar's TranslateMessage gives it: with the plugin's own
 * modifiers and bCapsLock, under the player's keyboard layout. 0 when it types none.
 */
TCHAR AcPluginKeyCharacter(uint32 VirtualKey, uint32 LParam, const FAcPluginInputState& State, bool bCapsLock);

/**
 * Tracks a plugin's posted key. When bTyping a press goes to Slate's keyboard focus with the character it types; the
 * release of a key Slate holds goes there too. Returns whether the press went to Slate instead of the key bindings (a
 * release always reaches the bindings as well).
 */
bool AcReplayPluginKey(FSlateApplication& SlateApp, uint32 Message, uint32 VirtualKey, uint32 LParam,
	FAcPluginInputState& State, bool bTyping);

/** Lets go of everything the plugin holds: Slate's replayed keys and buttons, and its modifiers. */
void AcReleasePluginInput(FSlateApplication& SlateApp, FAcPluginInputState& State);

/**
 * #7090: stock acclient takes a plugin's posted messages one at a time, each one's effect in place before the next, so
 * Mag-Tools posts F12, F4, a click on the Fellowship page, the fellowship's name and a click on Create Fellowship all at
 * once. UE acts on a panel key when the panel domains tick and lays the page it opened out at the end of the frame, and
 * a retail button acts on a release that comes a frame after its press. The input after a panel key or a button press
 * waits until then, so it reaches the page as stock's would.
 */
class FAcPluginInputQueue final
{
public:
	/** The frames the rest waits after a panel key or a button press: the panel domains act this frame, Slate lays the
	 *  page out after. */
	static constexpr uint64 PanelSettleFrames = 2;
	/** At most this many wait: four of the ring's batches. A plugin that posts faster than its input settles loses it. */
	static constexpr int32 Capacity = 4 * static_cast<int32>(AcDecal::PostedKeyCapacity);

	/** Adds what the ring published. Returns false, keeping nothing, when that would pass Capacity; the caller then lets
	 *  go of what the plugin holds, since the releases it posted are gone. */
	bool Append(const TArray<AcDecal::FPostedKey>& Keys)
	{
		if (Pending.Num() + Keys.Num() > Capacity)
		{
			Reset();
			return false;
		}
		Pending.Append(Keys);
		return true;
	}
	void Reset()
	{
		Pending.Reset();
		ResumeFrame = 0;
	}
	/** Hands the waiting messages to Handle in order, from Frame on. Handle returns true when its message needs frames to
	 *  act (a panel key, a button press), which holds the rest for PanelSettleFrames. */
	template <typename HandlerType>
	void Drain(uint64 Frame, HandlerType&& Handle)
	{
		int32 Done = 0;
		while (Done < Pending.Num() && Frame >= ResumeFrame)
		{
			if (Handle(Pending[Done++]))
			{
				ResumeFrame = Frame + PanelSettleFrames;
			}
		}
		Pending.RemoveAt(0, Done);
	}
	int32 Num() const { return Pending.Num(); }

private:
	TArray<AcDecal::FPostedKey> Pending;
	uint64 ResumeFrame = 0;
};
