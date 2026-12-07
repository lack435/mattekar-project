#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FAcLayoutProfileStore;
class FJsonObject;
class UUserWidget;
class UWorld;

/**
 * ADR 0046 P1 tooling: the one dispatcher behind the ac_ui MCP tool and the ac.Ui console
 * command, so both surfaces take the same JSON params and return the same JSON shape.
 */
namespace AcUiCommand
{
	/**
	 * One action's result, built in two steps: Execute acts and records what it did, and
	 * Complete adds what must be read once the UI has settled (the panel record, the
	 * Escape stack, keyboard focus). The console completes at once; the MCP tool waits
	 * SettleFrames frames first, because cached geometry and deferred z-orders land a frame
	 * late.
	 */
	struct FUiActionResult
	{
		TSharedPtr<FJsonObject> Json;
		/** The panel whose record Complete adds as "state", or none. */
		FName StatePanelId = NAME_None;
		/** Complete adds the Escape stack as "escape_stack_after". */
		bool bEscapeStackAfter = false;
		/** Complete adds the keyboard focus report as "keyboard_focus". */
		bool bKeyboardFocus = false;
		/** Frames the MCP tool lets pass before Complete (settle_frames). 0 for a read. */
		int32 SettleFrames = 0;
		/** Complete runs this first, when set: a settled read of the action's own (a pointer op's OS state). */
		TFunction<void(FJsonObject&)> OnSettled;
		/** capture: the caller starts it with StartCapture instead of calling Complete. */
		bool bCapture = false;
		/** capture: the panel to crop, or none for every visible registered panel. */
		FName CapturePanelId = NAME_None;
		FString CaptureName;
		int32 CapturePaddingUnits = 0;
	};

	/** Validate the params and run the action. False with the reason in OutError. */
	bool Execute(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult,
		FString& OutError);
	/** Add the settled fields and serialize to one line of JSON. False without a game viewport. */
	bool Complete(UWorld& World, const FUiActionResult& Result, FString& OutJson);

	/**
	 * Start the capture an Execute of action capture prepared (AcPanelCapture::Begin). True
	 * with the manifest path in OutManifestPathOrError; OnFinished (may be empty) then runs
	 * once, later, with the manifest JSON or the reason the capture failed. False with the
	 * reason, and OnFinished never runs.
	 */
	bool StartCapture(UWorld& World, const FUiActionResult& Result,
		TFunction<void(bool bSucceeded, const FString& ManifestJsonOrError)> OnFinished,
		FString& OutManifestPathOrError);

	/**
	 * Execute and Complete at once; a capture is started and reported as queued, and
	 * completes through its AC_UI_CAPTURE log line and manifest.json. True with one JSON object in OutJson, or false with the
	 * reason in OutJson (the console prints "ERROR: <reason>").
	 */
	bool RunSync(UWorld& World, const FJsonObject& Params, FString& OutJson);

	/**
	 * `profile op=status|reset|revert|save_default|copy [gid=<hex>]` (ADR 0046 section 5): the
	 * in-world character's layout profile, and the profile actions (AcUiWindowManagerProfiles.cpp).
	 * Not in Shipping: `profile op=readonly value=on|off`, the tooling's session read-only scope
	 * (UAcUiWindowManager::SetLayoutSessionReadOnly), under which the actions write no file.
	 */
	bool ExecuteProfile(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult, FString& OutError);
	/**
	 * profile's read of the active layout profile, every op's tail (#2395): the store's state and, while active,
	 * the file's top-level `character` and every placed panel's entry as its file holds it (anchor, size,
	 * detached, Chat's tabs, the effect pins, a HUD element's visible, scale, opacity and options).
	 */
	void WriteProfileStatus(const FAcLayoutProfileStore& Profiles, FJsonObject& OutJson);
	/**
	 * profile copy's gid: hex, as the profile files name it (optionally 0x-prefixed). A number
	 * (key=value turns an all-digit value into one) is read as its digits in hex, so gid=50000012
	 * is 0x50000012. False, with the reason, for anything else, zero or over 8 digits.
	 */
	bool ParseProfileGid(const FJsonObject& Params, uint32& OutGid, FString& OutError);

#if !UE_BUILD_SHIPPING
	/**
	 * `chat op=drag_pose tab=<n> dx=<units> dy=<units> [window=<main tab id>]` | `chat op=drag_end` (ADR 0046
	 * P3-27c, AcUiCommandChat.cpp): hold strip tab n of Chat (or of the detached window whose main tab is
	 * `window`) as a drag dx, dy layout units from a point just inside
	 * its top-left (12, 8 units in) would, through the chat domain's drag session alone (no pointer event,
	 * no OS effect, nothing
	 * recorded), so a capture shows the drag mid-gesture; drag_end cancels it, changing nothing.
	 * `chat op=sample_lines`: add one line in each chat colour to this session's log (nothing reaches the game).
	 * `chat op=color key=<filter key> value=#rrggbb|default|player`: a kind's Chat Settings colour for this
	 * session only (never saved); player reads the saved colours back.
	 */
	bool ExecuteChat(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult, FString& OutError);
	/**
	 * `world_tooltip op=pose [iid=<hex>|player] [anchor=bottom_right|at_cursor] [x= y=] [label=] [kind=]
	 * [health=]` | `world_tooltip op=end` (#2209, AcUiCommandWorldTooltip.cpp): hold the world tooltip on an
	 * object as if the pointer rested on it (at the pointer x, y in layout units for at_cursor), naming it
	 * label and kind (creature|door|item|self) when given, and as the selection at health percent; end lets
	 * the hover drive it again. No pointer event; nothing is saved.
	 */
	bool ExecuteWorldTooltip(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult, FString& OutError);
	/**
	 * `wheel x=<units> y=<units> [notches=-1]` (#2430, AcUiCommandWheel.cpp): the mouse wheel at a point in the
	 * viewport's layout units, one Slate wheel event per notch (negative toward the player), through the
	 * preprocessors, the widgets under it and the viewport as the player's wheel goes. It moves no pointer; the
	 * result gives over_hud, the scroll box under the point and its offset, the camera arm before and settled, and
	 * the OS pointer report.
	 */
	bool ExecuteWheel(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult, FString& OutError);
	/** #5387: press a point, optionally button=right or count=2 (a left double click). */
	bool ExecutePress(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult, FString& OutError);
	/** #5403: the pointer moved to a point with no button held, a retail tooltip's hover (AcUiCommandPress.cpp). */
	bool ExecuteHover(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult, FString& OutError);
	/** Hold a virtual Slate pointer over a hosted control for a rendered crawl sample. */
	bool ExecutePointerHold(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult, FString& OutError);
	/** #5403: text typed and a named key pressed into whatever holds the keyboard (AcUiCommandPress.cpp). */
	bool ExecuteType(const FJsonObject& Params, FUiActionResult& OutResult, FString& OutError);
	/**
	 * `choose <id> <widget> key=<option key>` (#2403, AcUiCommandChoose.cpp): choose an option of a kit dropdown
	 * (UAcUiDropdown) in a panel, or in the System Menu or pre-world shell, as the player's pick from its open
	 * list does (UAcUiDropdown::SelectKey, which the window hears). No pointer event is sent and no list opens, so
	 * nothing can move the OS pointer; the result still reports it as focus does. Only a kit dropdown may be
	 * chosen on. Refused (nothing changed): panel_missing, unsupported_panel, panel_not_visible, widget_missing,
	 * widget_not_visible, not_dropdown, widget_disabled, option_missing.
	 */
	bool ExecuteChoose(UWorld& World, FName PanelId, const FJsonObject& Params, FUiActionResult& OutResult,
		FString& OutError);
	/**
	 * choose's step on a built surface: the widget WidgetName (qualified through kit composites, as click
	 * names it) must be a shown, enabled kit dropdown offering Key; choose it. Null when chosen, with the key
	 * it showed before in OutPrevious; otherwise the refusal (widget_missing ... option_missing).
	 */
	const TCHAR* ChooseDropdownOption(UUserWidget& Surface, const FString& WidgetName, FName Key, FName& OutPrevious);
#endif

	/**
	 * Convert console argv to the tool's params: `<action> [id] [key=value ...]`. The
	 * second token is "id" unless it holds '='; the pointer ops take more positional tokens
	 * before any key=value (`click <id> <widget>`, `drag <id> <handle> <dx> <dy>`, dx and dy
	 * as numbers); "a,b" becomes an array; true/false become bools; numbers become numbers.
	 * False for an empty line, a stray positional token, a malformed or repeated key=value.
	 */
	bool ParseConsoleArgs(const TArray<FString>& Args, FJsonObject& OutParams);
}
