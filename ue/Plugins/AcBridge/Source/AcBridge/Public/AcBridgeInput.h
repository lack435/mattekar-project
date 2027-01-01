#pragma once

#include "CoreMinimal.h"
#include "AcInputActionCatalog.h"
#include "AcCameraOrbit.h"
#include "AcGamepad.h"
#include "AcGamepadCross.h"
#include "AcGamepadCursor.h"
#include "AcGamepadPointer.h"
#include "AcGamepadFocus.h"
#include "AcGamepadLockOn.h"
#include "AcGamepadMovement.h"
#include "AcGamepadSpellPlacer.h"
#include "AcGamepadSides.h"
#include "AcGamepadSpellAim.h"
#include "AcGamepadSpellWalk.h"
#include "AcGamepadWheel.h"
#include "AcGamepadZoom.h"
#include "AcHeldKeyReport.h"
#include "AcLastPress.h"
#include "AcLookCursorHold.h"
#include "AcRetailUserPreferences.h"
#include "Engine/EngineBaseTypes.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "UObject/Object.h"
#include "AcBridgeInput.generated.h"

class UInputAction;
class UInputMappingContext;
class APlayerController;
class UGameViewportClient;
class UAcLobbyDomain;
class UAcUiConfirmation;
struct FInputActionValue;
struct FAcNativeCombatInput;
enum class EAcNativeMovementAction : uint8;
class FAcBridgeInputWriter;
class FAcGameInputPreprocessor;
class FAcOriginalViewKeymap;
namespace AcCore { struct FInventoryIntent; }

DECLARE_MULTICAST_DELEGATE_OneParam(FAcExamineRequested, uint32 /* ObjectId */);
DECLARE_MULTICAST_DELEGATE_OneParam(FAcObjectUseRequested, uint32 /* ObjectId */);

/**
 * #3490: a left press held on the world has just moved past the camera-orbit threshold; true when the
 * owner started a drag of the object pressed on instead (the camera then does not orbit). Given where
 * the press went down and the move that crossed.
 */
DECLARE_DELEGATE_RetVal_TwoParams(bool, FAcWorldDragStarter, const FVector2D& /*PressPosition*/, const struct FPointerEvent& /*Event*/);

/**
 * UE-side input source for the bridge. Creates Enhanced Input actions + a mapping
 * context in C++ (no content assets needed -- the default PlayerController already
 * uses an EnhancedInputComponent), binds movement keys, accumulates a held-button
 * bitfield (AcInputButtons), and publishes it to the bridge shared memory every tick.
 *
 * Driven by UAcBridgeSubsystem: it owns one of these, calls Tick() each frame. Binding
 * happens lazily once a local PlayerController exists (PIE/standalone). While unbound
 * (e.g. before play) it publishes nothing, so the original client keeps input control.
 */
UCLASS()
class ACBRIDGE_API UAcBridgeInput : public UObject
{
	GENERATED_BODY()

public:
	void Init(UAcLobbyDomain* InNativeLobby = nullptr);
	void Shutdown();

	/** Set the world to find the local PlayerController in. */
	void SetWorld(UWorld* InWorld) { World = InWorld; }

	/** Bind (once a PlayerController exists) and publish the current button state. */
	void Tick();
	/** Route a plugin's own posted game key. Returns whether it pressed a UI action that needs time to settle. */
	bool ApplyDecalKey(uint32 Message, uint32 VirtualKey, uint32 LParam);
	/** A held plugin game key keeps its route when an edit gains focus before key-up. */
	bool IsDecalKeyHeld(uint32 VirtualKey, uint32 LParam) const;
	bool HasDecalBinding(uint32 VirtualKey, uint32 LParam);
	bool IsGameTextEntryFocused() const;
	/** #8410: every bound key and modifier some layer holds down now, the engine's state beside the OS's. */
	TArray<FAcHeldKeyState> CollectHeldKeyStates() const;
	/** The run key's binding is held now (the hold-run state before Run As Default turns it around). */
	bool IsRunKeyHeld() const;
	void ReleaseDecalKeys();
	/** Rebind the RW mapping when the reader observes a different bridge instance. */
	void SynchronizeBridgeEpoch(uint32 BridgeEpoch);

	//~ WoW mouse-look state, consumed by the subsystem's camera.
	/** True while the right mouse button is held (UE owns the camera). */
	bool IsMouseLook() const { return bMouseLook; }
	bool IsMouseLookTurning() const { return bMouseLook && (!bUseNativeOriginalViewCamera || bOriginalViewMouseTurning); }
	/** #9968: both mouse-look and the left button are held to move forward, as retail does. */
	bool IsMouseRunActive() const { return bMouseRunActive && bMouseLeftWorldHeld && IsMouseLookTurning(); }
	bool IsCameraOrbitDragging() const { return OrbitGesture.IsDragging(); }
	/** A left press on the world is held: the next moves may start an orbit (ac_ui refuses). */
	bool IsCameraOrbitHeld() const { return OrbitGesture.IsHeld(); }
	/** Consume presentation-only yaw; vertical-only rotation also restarts the idle timer. */
	bool ConsumeCameraOrbitRotation(float& OutYawDelta);
	/** UE-owned camera pitch (degrees) during mouse-look. */
	static constexpr float DefaultPitchDeg = -15.0f;
	static constexpr float DefaultArmLengthCm = 600.0f;
	/** The follow camera's zoom limits (cm): the closest view behind and the farthest. */
	static constexpr float MinArmLengthCm = 120.0f;
	static constexpr float KeyZoomCmPerSecond = 600.0f; // a held zoom key, or the pad's stick pushed all the way
	static constexpr float MaxArmLengthCm = 1200.0f;
	/**
	 * #8415: the player's default follow distance (Settings > Controls), which the view-default key returns to. A
	 * camera still at the old default moves to the new one; one the player zoomed stays. Original View's retail
	 * camera keeps retail's default.
	 */
	void SetDefaultFollowDistanceCm(float ArmCm);
	float GetDefaultFollowDistanceCm() const { return PreferredArmLengthCm; }
	/** #8415: the Remastered follow camera's distance (cm); false in first person, map mode or Original View. */
	bool GetRemasteredFollowDistanceCm(float& OutArmCm) const;
	float GetCameraPitchDeg() const;
	/** UE-owned camera arm length (cm); scroll-wheel zoom (stays third-person). */
	float GetCameraArmLengthCm() const;
	EAcCameraView GetCameraView() const { return bUseNativeOriginalViewCamera ? OriginalViewCamera.GetView() : CameraView; }
	const FAcOriginalViewCameraControls& GetOriginalViewCamera() const { return OriginalViewCamera; }
	bool HandleOriginalViewWheel(const FKey& Key);
	/** -1 = left shoulder, 0 = centered, +1 = right shoulder. V cycles the views. */
	int32 GetCameraShoulderSide() const { return CameraShoulderSide; }
	/** #6065: a bug snapshot's camera pose, restored: the view, its tilt, the follow distance and the shoulder. */
	void RestoreCameraPose(EAcCameraView View, float Pitch, float ArmLength, int32 ShoulderSide,
		const FAcOriginalViewViewpoint* OriginalViewBase = nullptr);
	/** #6065: turn the camera's free orbit by DeltaDeg, as a drag would (presentation only). */
	void AddCameraOrbitYaw(float DeltaDeg);
	/** #3698: true once after the view-default key: the camera's free orbit returns behind the character. */
	bool ConsumeCameraRecenter();
	/** #9506: the camera keeps its own yaw while a gamepad plays; only the recenter action puts it behind the character. */
	bool HoldsCameraForGamepad() const;
	/** The camera domain feeds the yaw it shows (UE degrees), which the movement stick steers by. */
	void SetCameraYawDeg(float UeYaw) { CameraHeadingDeg = FRotator3f::ClampAxis(UeYaw + 90.0f); }
	/** The device used last, for button pictures. Always mouse and keyboard while ac.Gamepad is off. */
	EAcInputDevice GetLastInputDevice() const;
	void SetGamepadSettings(const FAcGamepadSettings& Settings);
	const FAcGamepadSettings& GetGamepadSettings() const { return GamepadSettings; }
	/** Whether the trigger sets may open: the world has the pad, and nothing holds gameplay input back. */
	bool CanUseGamepadCrosses() const;
	FAcGamepadCrosses& GetGamepadCrosses() { return GamepadCrosses; }
	const FAcGamepadCrosses& GetGamepadCrosses() const { return GamepadCrosses; }
	/** Whether the gamepad's Inspect was pressed since last asked: UAcTargetHudDomain opens or folds the target's Details. */
	bool ConsumeGamepadInspect();
	/** The height of the attack a gamepad's button has held long enough for its hint, else 0. */
	uint32 FindGamepadAttackHeight() const;
	/** The power, or accuracy, that attack goes at. */
	float GetGamepadAttackPower() const { return GamepadAttackPower; }
	/** Steps the slider while D-pad left or right is held with the pad's attack. SliderPower is what the bar shows now. */
	void StepGamepadAttackPower(float SliderPower, float DeltaSeconds);
	/** Whether the window cursor may be on: the world, with no shell menu over it. */
	bool CanUseGamepadCursor() const;
	FAcGamepadCursor& GetGamepadCursor() { return GamepadCursor; }
	const FAcGamepadCursor& GetGamepadCursor() const { return GamepadCursor; }
	/** Whether a target may be locked on: the native world, seen from behind or through the character's eyes. */
	bool CanUseGamepadLockOn() const;
	/** The setting that shows at a thing in the world what the use button does to it, and a view that has room for it. */
	bool ShowsGamepadUseInWorld() const { return GamepadSettings.bShowUse && CanUseGamepadLockOn(); }
	FAcGamepadLockOn& GetGamepadLockOn() { return GamepadLockOn; }
	const FAcGamepadLockOn& GetGamepadLockOn() const { return GamepadLockOn; }
	/** The windows' mark, which has the pad's buttons while it is on. */
	FAcGamepadFocus& GetGamepadFocus() { return GamepadFocus; }
	const FAcGamepadFocus& GetGamepadFocus() const { return GamepadFocus; }
	/** Target mode, while the pad plays the game: its buttons choose the target. */
	class UAcTargetedUseDomain* FindGamepadAim() const;
	/** The button that chooses the player, and what is chosen now. */
	FKey FindGamepadAimSelfKey() const;
	uint32 GetGamepadAimTarget() const;
	/** #10023: the use button would go to the world now, and the player wants to see on what. */
	bool OffersGamepadUse() const;
	/** #9506: this input while a gamepad is what the player last used, else null. */
	UAcBridgeInput* IfGamepadInUse();
	/** Whether something that stands in the world, not the player, is targeted while the pad is in use. */
	bool HasGamepadWorldTarget() const;
	/** Off to the world with the windows still open, to choose who gets the item: the nearest who can is targeted. */
	void ChooseGiveTargetWithGamepad(uint32 ItemId);
	/** Whether the pad's spell bar buttons may act: the magic stance, with the pad playing the game. */
	bool CanUseGamepadSpells() const;
	FAcGamepadSpellWalk& GetGamepadSpellWalk() { return GamepadSpellWalk; }
	/** #10024: the selected spell when it is a helpful item spell, who the cast button gives it, and what may be chosen. */
	struct FGamepadCast
	{
		int64 SpellId = 0;
		/** 0 for any other spell. */
		uint32 Target = 0;
		/** The player, then what is worn, wielded and a shield carried that it is for. */
		TArray<uint32> Choices;
	};
	FGamepadCast FindGamepadCast() const;
	/** Turns back to the last friend or enemy as what the pad does next changes (#10029); bCasts: the spell goes now. */
	void FollowGamepadSides(float DeltaSeconds, bool bCasts);
	/** Choosing one of them, which the cast button does when held. */
	const FAcGamepadSpellAim& GetGamepadSpellAim() const { return GamepadSpellAim; }
	/** #10119: the other player who is the target, over whom the use button held opens a wheel; 0 when it would not now. */
	uint32 FindGamepadPlayer() const;
	FAcGamepadWheel& GetGamepadPlayerWheel() { return GamepadPlayerWheel; }
	const FAcGamepadWheel& GetGamepadPlayerWheel() const { return GamepadPlayerWheel; }
	/** Who that wheel was last held on. */
	uint32 GetGamepadPlayerHeld() const { return GamepadPlayerHeld; }
	/** Everything else, another wheel too, lets go of the pad. */
	void GiveGamepadToWheel(const FAcGamepadWheel& Opened);
	/** As the examine button does: the target's details open, or fold. */
	void RequestGamepadInspect() { bGamepadInspects = true; }
	const FAcGamepadSides& GetGamepadSides() const { return GamepadSides; }
	void TickGamepadCast(float DeltaSeconds);
	/** Every frame, the pad in use or not: what the session does for a pad in the magic stance (FAcNativeSession::SetGamepadMagic). */
	void TellGamepadMagic() const;
	/** A frame of the friend or enemy the pad turns back to (#10029). */
	void TickGamepadSides(float DeltaSeconds) { FollowGamepadSides(DeltaSeconds, /*bCasts=*/false); }
	/** Has the pad while spells are put on the spell bar from a window. */
	FAcGamepadSpellPlacer& GetGamepadSpellPlacer() { return GamepadSpellPlacer; }
	const FAcGamepadSpellPlacer& GetGamepadSpellPlacer() const { return GamepadSpellPlacer; }
	/** The wheel of spell tabs, on the right stick alone. */
	FAcGamepadWheel& GetGamepadTabWheel() { return GamepadTabWheel; }
	const FAcGamepadWheel& GetGamepadTabWheel() const { return GamepadTabWheel; }
	/** Its button let go before the wheel opened: the nearest target, as in the other stances, if that is on it too. A press
	 *  that was the placer's waits for it, and is dropped once it has stopped. */
	void TakeGamepadTabTap();
	FAcGamepadWheel& GetGamepadWheel() { return GamepadWheel; }
	const FAcGamepadWheel& GetGamepadWheel() const { return GamepadWheel; }
	/** A wheel that has every button and both sticks. */
	bool IsWholePadWheelOpen() const { return GamepadWheel.IsOpen() || GamepadPlayerWheel.IsOpen(); }
	bool IsAnyGamepadWheelOpen() const { return IsWholePadWheelOpen() || GamepadTabWheel.IsOpen(); }
	/** The button the wheel of windows is on does something else when tapped. */
	bool IsGamepadWheelShared() const;
	float GetStickDeadZone() const { return GamepadSettings.StickDeadZone; }
	/** The system's pointer, away while a gamepad plays. */
	const FAcGamepadPointer& GetGamepadPointer() const { return GamepadPointer; }
	/** The pad button that runs ActionId now, for its picture; invalid when none does. */
	FKey FindGamepadKey(FName ActionId) const;
	/** The same, and invalid while the spell bar has that button (the magic stance). */
	FKey FindGamepadKeyNow(FName ActionId) const;
	/** The character heading (AC degrees) UE is commanding this frame. */
	float GetHeadingDeg() const { return HeadingDeg; }
	/** Subsystem feeds the live character heading (AC degrees) so RMB-press seeds without a snap. */
	void SetCharacterHeadingDeg(float Deg) { CharHeadingDeg = Deg; bHaveCharHeading = true; }
	/**
	 * #3698: the character's combat mode (one EAcInputCombatModes bit; Peace until one is read), fed each frame by the
	 * action bar domain. A key's mode-specific bindings run only in their modes and win there (WinsKeyPress).
	 */
	void SetCombatMode(EAcInputCombatModes Mode);
	EAcInputCombatModes GetCombatMode() const { return CurrentCombatMode; }

	//~ Object commands (retail AC gestures). The input layer only latches the player's
	//~ intent; the subsystem -- which owns the mirrored-actor map -- picks the target
	//~ under the cursor and calls SendObjectCommand:
	//~   single LMB click        -> select   (click empty world = deselect)
	//~   LMB double-click / F    -> use      (open door, pull lever, talk to NPC ...)
	//~   RMB click without drag  -> examine  (identify/appraise; RMB drag stays mouse-look)
	/** True once per use intent (F / double-click); clears the latch. */
	bool ConsumeUsePressed() { const bool b = bUsePressed; bUsePressed = false; return b; }
	/**
	 * A pointer double-click's second click is latched (select and use together, without clearing them):
	 * target mode's check for a pick's trailing click. The F key latches use alone.
	 */
	bool IsDoubleClickPressed() const { return bUsePressed && bSelectPressed; }
	/** True once per select intent (single click on the viewport); clears the latch. */
	bool ConsumeSelectPressed() { const bool b = bSelectPressed; bSelectPressed = false; return b; }
	/** True once per examine intent (RMB click without drag); clears the latch. */
	bool ConsumeExaminePressed() { const bool b = bExaminePressed; bExaminePressed = false; return b; }
	/** Publish a one-shot object command (AcUseVerb) for an AC object id to the bridge. */
	void SendObjectCommand(uint32 Verb, uint32 ObjectId, bool bOriginalViewToolbarUse = false);
	/**
	 * #5403: the examines the player asked for (every Examine path sends the examine verb here), as retail's
	 * examination window records the object it waits on (RecvNotice_ExamineObject): how many have been sent this
	 * session, and the last one's object. A background appraisal never comes this way.
	 */
	uint32 GetExamineRequestCount() const { return ExamineRequestCount; }
	uint32 GetLastExamineIid() const { return LastExamineIid; }
	FAcExamineRequested& OnExamineRequested() { return ExamineRequested; }
	/** #10610: fired when the player initiates a world-object Use (opening a corpse/chest, etc.) so mod queues yield. */
	FAcObjectUseRequested& OnPlayerObjectUseRequested() { return PlayerObjectUseRequested; }

	/** Request a character animation emote supported by the active gameplay backend. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Input")
	bool RequestAnimationEmote(int64 MotionId);

	/**
	 * Request a one-shot spell cast by AC spell id (v26). Returns false for id 0 or an
	 * out-of-range value; a valid nonzero id is published to the bridge, which calls the
	 * client's own CastSpell once. The spell is NOT hard-coded here -- callers (a Blueprint,
	 * a debug key binding, a quickbar widget) supply the id. The server accepts the cast
	 * only from a settled MAGIC stance; this surface only requests the cast, it does not
	 * manage stance.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Input")
	bool RequestSpellCast(int64 SpellId);

	/** Select an active-tab favorite through the client's own spell submenu (v34). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Input")
	bool RequestSpellSelection(int64 SpellId);
	/** Select an active-tab favorite and cast only if the client accepts that selection. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Input")
	bool RequestFavoriteSpellCast(int64 SpellId);

	/** Pulse the production combat/peace toggle (AC_IN_COMBAT_TOGGLE) for a few frames, so the
	 *  bridge fires ToggleCombatMode once. The cursor-cert harness's non-frida stance stimulus
	 *  (ADR 0024 C1d-A); driven from the ac.Combat.Toggle console command. */
	bool RequestCombatToggle(int32 Frames);
	/** #10576: ask for one stance (retail's combat-mode value) rather than the other one. The native session's only. */
	bool RequestCombatMode(uint32 Mode);

	/** Publish a desired melee/missile slider value; the next client snapshot is authority. */
	bool RequestAttackPower(float Power);
	/** Set/clear the held retail attack-height button intent (height 1/2/3); the attack keys hold it too. */
	void SetCombatAttackHeld(int32 Height, bool bHeld);
	bool RequestChatCommand(const FString& Command, uint32 RecipientId = 0);
	/** A click on a chat link (<Tell:IIDString:id:text>) for the Decal plugins; native sessions only. */
	bool RequestChatLinkClick(uint32 Id, const FString& Text);
	/** A click on a chat coordinate (NS then EW, S and W negative) for RynthLink plugins; native sessions only. */
	bool RequestChatCoordinateClick(double NorthSouth, double EastWest);

	/**
	 * Return the character to the pre-world character-select screen (Shift+Esc, v54).
	 * Asks the client for its OWN deferred logoff -- the same routine its idle timer uses --
	 * so the UDP session stays up and the pre-world snapshot drives the UE screen change.
	 * Returns false only when the channel could not be published (no bridge / version
	 * mismatch); a published request can still be declined by the client (e.g. one is
	 * already in flight).
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Input")
	bool RequestLogoff();
	/** Publish ADR 0022 producer heartbeat/request through the existing writer owner;
	 * bHideClientUi asks the bridge for the client's frame without its own UI (v155). */
	bool PublishLegacyViewControl(bool bConsumerReady, bool bRequested,
		uint32 RequestSeq, bool bHideClientUi);
	/** Publish the game viewport's size, from which the bridge sizes the hidden client (#2836). */
	bool PublishClientDisplaySize(uint32 Width, uint32 Height);
	/** Publish the retail camera override request (v142, #2892 P3); see
	 * FAcBridgeInputWriter::WriteRetailCameraRequest. */
	bool PublishRetailCameraRequest(bool bEnabled, uint32 CellId, const float Origin[3],
		const float Rotation[4], float VerticalFov);

	/** Internal ADR 0017 domain seam; never exposed to Blueprint/raw mods. */
	FAcBridgeInputWriter* GetWriter() const { return Writer; }

	/** Publish that UE finished streaming a teleport destination landblock (v27, ADR 0012),
	 *  releasing the bridge's withheld load-complete ack. Fire once per teleport on readiness. */
	void PublishStreamReady(uint32 Landblock);
	/** Hold the v167 fast-portal level for a survey teleport; false when the write did not happen. */
	bool SetFastPortal(bool bEnabled);

	//~ Called by the Slate preprocessor on raw RMB down/up, BEFORE the viewport routes
	//~ the event (Enhanced Input fires too late -- after mouse capture is acquired).
	/** Hide/show the cursor for RMB mouse-look; hidden-at-capture selects the raw-input path. */
	void SetLookCursorHidden(bool bHidden);
	/**
	 * #9172: hold the system cursor for the look that starts now, until the cursor shows again
	 * (SetLookCursorHidden(false)). ScreenPress is where its button went down; unset, where the cursor is.
	 */
	void HoldLookCursor(const TOptional<FVector2D>& ScreenPress);
	/** Where a look pressed by Event starts: its press, or that of the drag it takes over. Ask before cancelling the drag. */
	FVector2D FindLookPress(const struct FPointerEvent& Event) const;
	/** True when the cursor is over the game viewport (so RMB on editor/UI chrome is ignored). */
	bool IsMouseOverGameViewport() const;
	/** #6683: this press belongs to a Decal window, so world input leaves it alone (as over a native HUD). */
	bool IsPressOverDecalWindow(const struct FPointerEvent& Event) const;
	/** #8491: this press belongs to a RynthLink plugin window under the current viewport order. */
	bool IsPressOverRynthWindow(const struct FPointerEvent& Event) const;
	/** LMB selects on release unless the gesture crosses the camera-orbit threshold, or joins mouse-run while looking. */
	bool NotifyViewportPointerDown(const struct FPointerEvent& Event);
	bool NotifyViewportPointerMove(const struct FPointerEvent& Event);
	bool NotifyViewportPointerUp(const struct FPointerEvent& Event);
	/** #3490: who may turn a world press's drag into a drag of the object under it (unbind: none). */
	void SetWorldDragStarter(const FAcWorldDragStarter& Starter) { WorldDragStarter = Starter; }
	/**
	 * #2430: where the wheel event Slate is about to route is, from the preprocessor (which runs first for every
	 * wheel event). A wheel over Mattekar UI (anything UAcHudPanel::IsPointerOverHud counts, the rule a press
	 * follows) never acts in the world, even when the UI under it leaves it unhandled (a scroll box at its end):
	 * the game viewport client drops it as it arrives (IsWheelKeyOverHud), so each event keeps its own place.
	 */
	void NotifyWheelPointer(const struct FPointerEvent& Event);
	/** Whether the latest wheel event was over Mattekar UI. */
	bool IsWheelOverHud() const { return bWheelOverHud; }
	/** Wheel events the preprocessor has judged (tooling: whether an event reached it at all). */
	uint64 GetWheelEventSerialForDiagnostics() const { return WheelEventSerial; }
	/** Key is a mouse-wheel key and the wheel event being routed is over Mattekar UI: the world must not see it. */
	bool IsWheelKeyOverHud(const FKey& Key) const;
	/** Shift+backtick (console) / Shift+Esc (logoff). True == consumed, so the plain-key
	 *  gameplay bind underneath never sees the press. */
	bool TryHandleShellChord(const struct FKeyEvent& Event);
	/** Publish neutral state and suppress gameplay intent until the modal shell closes. */
	void SetModalInputBlocked(bool bBlocked);
	/** Original View's keyboard dialog has its own modal lifetime and still allows view switching. */
	void SetRetailKeyboardInputBlocked(bool bBlocked);
	/** Independent suppression while the authored-creature review panel is open. */
	void SetReviewInputBlocked(bool bBlocked);
	/** #3699: a viewport handed back to gameplay (a modal or chat closing) captures on the right button only while
	 *  that button is Mouse Look. */
	static void RestoreGameplayMouseCapture(UGameViewportClient& Viewport);
	/**
	 * Independent suppression while the cinematic free camera flies (ac.Cine.Free): WASD/QE and the mouse
	 * move the camera, so they must not also move the character or the follow camera.
	 */
	void SetCinematicInputBlocked(bool bBlocked);
	/** Scripted movement for the character autopilot (marketing capture, #2892 P2): while set, each
	 * tick publishes these AcInputButtons (with mouse-look at HeadingDeg, AC degrees, when bSteer) in
	 * place of the player's input, through any gameplay suppression (the cinematic free camera blocks
	 * the keyboard, and capture runs without focus). AttackHeight goes with AC_IN_ATTACK. Clear hands
	 * the character back. */
	void SetAutopilotCommand(uint32 InButtons, bool bInSteer, float InHeadingDeg, uint32 InAttackHeight);
	void ClearAutopilotCommand();
	bool IsAutopilotActive() const { return bAutopilot; }
	/** The buttons the autopilot command holds now (a tool that set one checks it still owns it). */
	uint32 GetAutopilotButtons() const { return AutopilotButtons; }
	/** Independent presentation-exclusive suppression; never clears a settings modal. */
	void SetLegacyViewInputBlocked(bool bBlocked);
	/**
	 * #2808: the PIE viewport is ejected (Shift+F8), so the editor camera owns the mouse and keyboard. The ejected
	 * editor viewport reuses the game's SViewport widget, so without this the world-pointer gestures (LMB orbit,
	 * RMB look cursor, select/examine) and the shell chords would still claim input meant for the editor camera.
	 */
	void SetEjectedInputBlocked(bool bBlocked);
	/** Track physical key transitions consumed by Original View's exclusive preprocessor. */
	bool NotifyLegacyViewPhysicalKey(const FKey& Key, bool bDown,
		const FModifierKeysState& Modifiers, bool bRepeat = false);
	/**
	 * #4014: whether retail's keyboard focus is in one of its own text fields (chat entry, a book
	 * page; CInputManager text mode). While it is, Original View claims no movement keys, so every
	 * key reaches the field, and any movement already held stops (a charged jump at its Space-up).
	 */
	void SetLegacyViewClientTextMode(bool bTextMode);
	/**
	 * Apply the committed account binding set through a quiescent atomic context rebuild. While Original View's keys
	 * are live the set is kept, not applied, and comes back when Original View ends.
	 */
	bool ApplyCommittedBindings(const FAcInputBindingSet& Bindings);
	/**
	 * While active, the user's Original View keymap replaces their Remastered keyboard bindings.
	 * Switching back restores the last ApplyCommittedBindings set.
	 */
	void SetOriginalViewBindingsActive(bool bActive, bool bUseNativeCamera = false);
	bool AreOriginalViewBindingsActive() const { return bOriginalViewBindings; }
	bool CopyOriginalViewKeymap(FAcOriginalViewKeymap& OutKeymap) const;
	bool ApplyOriginalViewKeymap(const FAcOriginalViewKeymap& Keymap, FString& OutError);
	/** Preview/commit machine-local look multipliers without rebuilding mappings. */
	void SetLookSettings(float HorizontalSensitivity, float VerticalSensitivity,
		bool bInvertVertical);
	/** Central one-shot route used by UI/gameplay domains instead of polling hard-coded keys. */
	bool ConsumeActionPressed(FName ActionId, double* OutSourceSeconds = nullptr, bool bAllowPlayerInput = true);
	bool HasActionPressed(FName ActionId) const;
	/** Whether a control bound to ActionId is down and acting for it. */
	bool IsActionHeld(FName ActionId) const;
	/** Some action's committed keyboard binding is exactly Chord (its key and every modifier). */
	bool HasExactCommittedChord(const FAcInputChord& Chord) const;
	/** #8569: one of ActionId's committed keyboard bindings is Key with no modifiers (a chat start action's layout key). */
	bool HasCommittedKey(FName ActionId, const FKey& Key) const
	{
		return CommittedBindings.MatchesKeyboardPress(ActionId, Key, FModifierKeysState());
	}
	/**
	 * The keyboard is another owner's: a modal shell (Settings, a rebind capture), the review panel, the
	 * cinematic free camera or the legacy view or the ejected editor camera holds it, or the application is
	 * inactive (the chat start keys, review C9-3, stand aside).
	 */
	bool IsKeyboardOwnedElsewhere() const
	{
		return bRetailKeyboardInputBlocked || bModalInputBlocked || bReviewInputBlocked || bCinematicInputBlocked ||
			bLegacyViewInputBlocked || bEjectedInputBlocked || bApplicationInactive;
	}
	/** Match an exclusive-mode key event against the current committed action binding. */
	bool MatchesCommittedAction(FName ActionId, const struct FKeyEvent& Event) const;
	/** Player-facing label for the first committed chord, or an empty string if unbound. */
	FString GetCommittedActionDisplayString(FName ActionId) const;
	/** Moves at every write of the committed binding set: a label read from it is stale once this changes. */
	uint64 GetCommittedBindingsGeneration() const { return CommittedBindingsGeneration; }
	/**
	 * The key that uses slot Number of a numbered action ("action_bar", 3 -> action_bar.3), in a slot's short
	 * words (FAcInputChord::ToShortDisplayString: "3", "Ctrl+3", "MMB"); empty when it is unbound or there is no
	 * such action (action_bar has .1 to .9, item_shortcut .1 to .18).
	 */
	FText GetSlotHotkeyLabel(const TCHAR* ActionPrefix, int32 Number) const;
	/** ActionId's key as a slot's corner shows it (short words, as GetSlotHotkeyLabel); empty when it is unbound. */
	FText GetSlotKeyLabel(FName ActionId) const;
	/** Focus changes enter the same physical-release gate as a mapping rebuild. */
	void NotifyApplicationActivationChanged(bool bActive);
	void NotifyModifierKeysChanged(const FModifierKeysState& Modifiers)
	{
		CurrentModifierKeys = Modifiers;
	}
	void NotifyPhysicalKeyReleased(const FKey& Key);
	/** Record a physical key-down, including Options modifiers for deferred Enhanced Input dispatch. */
	void NotifyPhysicalKeyPressed(const FKey& Key, bool bIsRepeat = false);
	void NotifyAnalogInput(const FKey& Key, float Value);
	/** The newest key or mouse press, for a log line that says what started an action. */
	FString DescribeLastPress() const;
	const FAcInputBindingSet& GetCommittedBindingsForDiagnostics() const { return CommittedBindings; }
	int32 GetDigitalReleaseGateCountForDiagnostics() const { return KeysRequiringRelease.Num(); }
	int32 GetAnalogReleaseGateCountForDiagnostics() const { return AnalogAxesRequiringNeutral.Num(); }
	FName GetLastActivatedActionForDiagnostics() const { return LastActivatedActionId; }
	uint64 GetActionActivationSerialForDiagnostics() const { return ActionActivationSerial; }
	FName GetLastConsumedActionForDiagnostics() const { return LastConsumedActionId; }
	uint64 GetActionConsumptionSerialForDiagnostics() const { return ActionConsumptionSerial; }
	uint64 GetStaleActionPressDropsForDiagnostics() const
	{
		return PressedActions.GetStaleDropCount();
	}
#if WITH_EDITOR
	void SetDiagnosticPlatformFocusOverride(bool bEnabled)
	{
		bDiagnosticPlatformFocusOverride = bEnabled;
		if (bEnabled) { NotifyApplicationActivationChanged(true); }
	}
	bool HasDiagnosticPlatformFocusOverride() const { return bDiagnosticPlatformFocusOverride; }
	/** Count an injected key as physically held (Windows cannot see it), as its real press and release would. */
	void SetDiagnosticPhysicalKeyHeld(const FKey& Key, bool bHeld);
	bool SetDiagnosticOriginalViewMouseLook(bool bHeld);
	bool QueueDiagnosticOriginalViewMouse(const FVector2f& Counts);
#endif
	bool IsModalInputBlocked() const { return bModalInputBlocked; }
	/** The application lost OS focus; gameplay keys are dropped until it returns. */
	bool IsApplicationInactive() const { return bApplicationInactive; }
	bool IsGameplayInputSuppressed() const
	{
		return bRetailKeyboardInputBlocked || IsGameplayInputSuppressedOutsideRetailKeyboard();
	}
	/**
	 * #8754: whether gameplay input is suppressed for background item appraisal. Excludes bTextEntryInputBlocked:
	 * typing in chat or leaving Stay in Chat Mode on must not hold item tooltips back.
	 */
	bool IsBackgroundAppraisalInputSuppressed() const
	{
		return bRetailKeyboardInputBlocked || bModalInputBlocked || bReviewInputBlocked || bCinematicInputBlocked ||
			bLegacyViewInputBlocked || bEjectedInputBlocked || bApplicationInactive;
	}
	/** What holds gameplay input back right now (the flags and the keys awaiting release), for the log. */
	FString DescribeGameplayInputSuppression() const;
	/** Read-only live-proof diagnostic; never use this to mutate input state. */
	uint32 GetHeldButtonMaskForDiagnostics() const { return ButtonMask; }
	bool UsesNativeGameplayInput() const { return NativeLobby.IsValid(); }
	bool RequestNativeInventory(const struct FAcInventoryOperationRequest& Request, bool bMergeFromGround = false);
	/** #10610: open a world container on the native backend without changing the player's target selection. */
	bool RequestNativeOpenContainer(uint32 ContainerId, uint64 RequestId);
	bool RequestNativeEndowmentCast(uint32 ItemId, uint32 SpellId);
	bool RequestNativeVendor(const struct FAcInventoryOperationRequest& Request, uint64 StageRevision = 0,
		bool bWholeStageSide = false);
	bool CopyNativeVendorStage(uint32 Epoch, struct FAcNativeVendorStageView& InOut) const;
	uint64 EditNativeVendorStage(uint32 Epoch, const struct FAcNativeVendorStageEdit& Edit);
	bool RequestNativeTrade(uint32 Epoch, uint32 SessionGeneration, uint32 Operation, uint32 TargetId, uint32 Sequence);
	bool TakeNativeInventoryResult(struct FAcNativeInventoryResult& Out);
	void GetNativeGameplayStatusForDiagnostics(int32& OutPendingCommands, uint32& OutLastActionSequence,
		bool& bOutCoreMovement, float& OutLastServerDistance, float& OutMaximumServerDistance,
		uint32& OutForceCorrections) const;

private:
	struct FRuntimeBinding;

	uint32 GetNativeSelectedObjectId() const;
	void RequestNativeObjectUse(uint32 ObjectId, bool bOriginalViewToolbarUse = false);
	bool SubmitNativeInventoryIntent(const AcCore::FInventoryIntent& Intent, uint64 RequestId);
	void RequestSelectedNativeItem(bool bPickUp);
	void RequestSelectedNativeShortcut();
	friend class FAcCreatureReviewEditsTest;
	friend class FAcEjectedInputTest;
	friend class FAcNativeViewHeldInputTest;
	friend class FAcGameInputPreprocessor;
	friend class UMattekarGameViewportClient;
	friend struct FAcBridgeInputTestAccess;
	bool RefuseUnsupportedNativeGameplay();
	void PostNativeInputRefusal(const FText& Message) const;
	bool EnsureBound();
	/** The action's first committed chord (keyboard and mouse before gamepad, primary before secondary); null when unbound. */
	const FAcInputChord* FindFirstCommittedChord(FName ActionId) const;
	/** Validated: a set ValidateAndRepair has already run on (#6113: the switch paid for it twice). */
	bool RebuildMappings(const FAcInputBindingSet& Validated, bool bNativeViewSwitch = false);
	enum class EBindingUpdateReason : uint8
	{
		SettingsCommit,
		OriginalViewKeymap,
		NativeViewSwitch,
		GamepadSwitch,
	};
	/** Make Bindings the live set (the rebuild ApplyCommittedBindings asks for, whoever's set it is). */
	bool CommitBindings(const FAcInputBindingSet& Bindings,
		EBindingUpdateReason Reason = EBindingUpdateReason::SettingsCommit);
	/** Make the player's own set live, with the pad's default buttons laid over it while ac.Gamepad is on. */
	bool CommitPlayerBindings(FAcInputBindingSet Player, EBindingUpdateReason Reason);
	/** Remap when ac.Gamepad or ac.UiMods was switched at run time. */
	void FollowGamepadSwitch();
	bool IsAxisActuated(const APlayerController& PlayerController, const FKey& Key) const;
	bool HasWorldForGamepad() const;
	/** A menu, a prompt or a text field has the pad, or there is no world for it to act in. */
	bool IsGamepadOutsideWorld() const;
	struct FGamepadStick
	{
		FVector2D Value{FVector2D::ZeroVector};
		uint64 Frame = 0;
	};
	void RecordStick(FName ActionId, const FVector2D& Value);
	FVector2D ReadStick(const FGamepadStick& Stick) const;
	void ApplyLookStick(float DeltaSeconds);
	/** Previous Target on a pad button: it zooms with the look stick while held, and acts as it is let go (#10644). */
	bool IsGamepadZoomButton(const FRuntimeBinding& Binding) const;
	bool IsGamepadZoomHeld() const;
	void ReleaseGamepadZoom(const FRuntimeBinding& Binding, int32 BindingIndex);
	/** The movement stick as buttons, and the heading that goes with them; unset leaves the buttons as they are. */
	TOptional<float> ApplyMoveStick(uint32& InOutButtons, float DeltaSeconds);
	/** The pad was used last and the player's Autorun is on: the character runs where the camera looks. */
	bool IsGamepadSteeringAutorun() const;
	bool DispatchGamepadBinding(FName ActionId);
	/**
	 * A key press on its way to the game: true when it is the pad's first since the mouse was used and an open window
	 * waits for the pad. It only hands the window over; the character does nothing.
	 */
	bool HandGamepadOver(const FKey& Key, bool bRepeat);
	/** A frame of Slate's, in the shells too: the system's pointer goes while a pad plays. */
	void TickGamepadPointer();
	/** A key press on its way to the game: true when the wheel of windows takes it, before all else of the pad's. */
	bool HandleGamepadWheelPress(const FKeyEvent& Event);
	/** The same while spells are put on the spell bar. */
	bool HandleGamepadPlacePress(const FKeyEvent& Event);
	void HoldGamepadTabWheel(const FKeyEvent& Event, bool bForPlacer);
	/** The same for a held trigger's set. */
	bool HandleGamepadCrossPress(const FKey& Key, bool bRepeat, bool bGameHasPad);
	bool IsGamepadButtonOf(FName ActionId, const FKey& Key) const;
	/** The same in target mode (UAcTargetedUseDomain): none of its buttons ever does what it does otherwise. */
	bool HandleGamepadAimPress(const FKey& Key, bool bRepeat);
	/** What is done to an item in a window leaves the pad's target in the world alone, which has no pointer to pick again. */
	bool KeepsGamepadTarget(uint32 ObjectId) const;
	bool IsPlacedInWorld(uint32 ObjectId) const;
	void ReturnGamepadToWindows();
	/** The same for the spell bar's buttons in the magic stance, after target mode's. */
	bool HandleGamepadSpellPress(const FKeyEvent& Event);
	bool IsGamepadSpellButton(const FKey& Key) const;
	/** The same for a button that does one thing tapped and another held, after target mode's. */
	bool HandleGamepadCastPress(const FKey& Key, bool bRepeat);
	void ReleaseGamepadCast(const FKey& Key);
	/** The same for the use button with another player targeted (#10119). */
	bool HandleGamepadPlayerPress(const FKeyEvent& Event);
	bool ReleaseGamepadPlayer(const FKey& Key);
	bool DoGamepadWheelsHoldSticks() const { return GamepadWheel.HoldsSticks() || GamepadPlayerWheel.HoldsSticks(); }
	/** At peace with an enemy targeted: the attack a tap opens the fight with. Unset with no enemy. */
	TOptional<FAcNativeCombatInput> FindGamepadOpening() const;
	/** The same for D-pad up and down while the pad's attack button is held: they choose the attack's height. */
	bool HandleGamepadAttackHeightPress(const FKey& Key, bool bRepeat);
	/** The same for D-pad left and right, which choose its power. */
	bool HandleGamepadAttackPowerPress(const FKey& Key, bool bRepeat);
	bool IsGamepadAttackHeld() const;
	/** The same for the window cursor, after the trigger sets. */
	bool HandleGamepadCursorPress(const FKey& Key, bool bRepeat);
	/** What Escape closes, without opening the System Menu; whether there was anything. */
	bool CloseTopForGamepad();
	/** Back to the game: no menu or question of a window stays open behind, each answered as the cancel button does. */
	void LeaveMenusForGamepad();
	TArray<UAcUiConfirmation*> FindPendingQuestions() const;
	/** While the pad plays the game, B and View take the keyboard from a text field, which holds every other button back. */
	bool LeaveTextFieldForGamepad(const FKey& Key);
	void ResetBindings();
	/** Drop held input when Enhanced Input loses the key or when a view switch changes its action. */
	void ReleaseHeldInput(uint32 RetainedNativeMovement = 0, bool bRetainNativeAttack = false);
	void PublishLegacyViewMovementInput();
	void ReconcileLegacyViewMovementPhysicalState();
	void ApplyCursorMode(APlayerController* PC);
	/**
	 * The physical-release gate is not part of this: a key held through a transition holds back only its own bindings
	 * (IsRuntimeBindingSuppressed, IsKeyAwaitingRelease). A key the OS kept reporting down once blocked every key
	 * and click until an Alt+Tab.
	 */
	bool IsGameplayInputSuppressedOutsideRetailKeyboard() const
	{
		return bCinematicInputBlocked || IsViewSwitchSuppressed();
	}
	/** What also holds back the Original View key. The free camera does not: it keeps its place across a switch (#10564). */
	bool IsViewSwitchSuppressed() const
	{
		return bModalInputBlocked || bReviewInputBlocked || bLegacyViewInputBlocked || bEjectedInputBlocked ||
			bApplicationInactive || bTextEntryInputBlocked;
	}
	/** Whether Key was down at a transition and has not been released since; its presses wait for that release. */
	bool IsKeyAwaitingRelease(const FKey& Key) const
	{
		return KeysRequiringRelease.Contains(Key) || AnalogAxesRequiringNeutral.Contains(Key);
	}
	/** Source names the transition for the log. */
	void BeginPhysicalReleaseGate(const TCHAR* Source, const FAcInputBindingSet& NextBindings,
		TConstArrayView<FRuntimeBinding> NativeViewBindings = {});
	void CarryNativeViewHolds(TConstArrayView<FRuntimeBinding> NextRuntimeBindings);
	void ReconcilePhysicalReleaseGate();
	bool IsKeyHeldForReleaseGate(const APlayerController& PlayerController, const FKey& Key) const;
	FString DescribeViewportPointerBlocker(const struct FPointerEvent& Event) const;
	void ReconcileActivePhysicalState();
	void ReleaseGamepadBindingsHeldByUi();
	bool IsRuntimeBindingSuppressed(int32 BindingIndex) const;
	bool IsGamepadBindingHeldByUi(const FRuntimeBinding& Binding) const;
	void RecordSuppressedRuntimeControl(int32 BindingIndex);
	bool RuntimeBindingModifiersMatch(int32 BindingIndex) const;
	bool RuntimeBindingModifiersMatch(const FRuntimeBinding& Candidate,
		TConstArrayView<FRuntimeBinding> Candidates, const FModifierKeysState& Modifiers,
		TOptional<EAcInputCombatModes> ResolvedAttackMode = {}) const;
	EAcInputCombatModes ReadPhysicalAttackBindingMode() const;
	bool ShouldDeferStanceBinding(const FRuntimeBinding& Binding) const;
	void DispatchDeferredStanceBindings();
	void DispatchCatalogStarted(const FInputActionValue& Value, int32 BindingIndex, const FModifierKeysState& Modifiers,
		TOptional<EAcInputCombatModes> ResolvedAttackMode = {});
	void OnCatalogStarted(const FInputActionValue& Value, int32 BindingIndex);
	void OnCatalogTriggered(const FInputActionValue& Value, int32 BindingIndex);
	void OnCatalogReleased(const FInputActionValue& Value, int32 BindingIndex);
	void DispatchCatalogReleased(const FInputActionValue& Value, int32 BindingIndex);
	void RecomputeBridgeButton(uint32 Bit);
	struct FNativeMovementTap
	{
		uint32 Buttons = 0;
		bool bRunModifier = false;
	};
	void RecordNativeMovementKey(const FKey& Key, EInputEvent Event, bool bAcceptGameplay);
	void ClearNativeMovementTaps();
	FNativeMovementTap TakeNativeMovementTaps();
	bool DispatchNativeBinding(const FRuntimeBinding& Runtime, bool bDecal);
	bool DispatchCameraBinding(FName ActionId);
	bool DispatchOriginalViewCameraAdjustment(FName ActionId, bool bPressed);
	void BuildDecalBindings(const FAcOriginalViewKeymap& Keymap);
	void EnsureDecalBindings();
	void RecomputeDecalButtons();
	bool IsUnpublishedHeldMotionRepress(uint32 Buttons) const;
	uint32 TakeDecalMovementButtons();
	/** One attack source (bRequestedAttackHeld or bAttackKeyHeld) held or let go; AC_IN_ATTACK while either holds. */
	void SetAttackSourceHeld(bool& bOutSourceHeld, int32 Height, bool bHeld);
	bool RequestNativeCombat(const FAcNativeCombatInput& Input);
	/** #5767, #5771: Autorun, Stop and the posture keys, which the native session takes once per press. */
	bool RequestNativeMovementAction(FName ActionId);
	/** #5765: retail's keyboard selection keys, which the native session cycles over its own world. */
	void RequestNativeSelectionKey(uint32 RetailAction);
	bool RequestNativeAnimationEmoteAction(FName ActionId);
	bool RequestNativeSpellCast(int64 SpellId, uint32 TargetId = 0);
	void HandleInputDeviceConnectionChanged(EInputDeviceConnectionState NewState,
		FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId);
	void OnLookPressed(const FInputActionValue& Value);
	void OnLookReleased(const FInputActionValue& Value);
	void OnUsePressed(const FInputActionValue& Value);
	void OnMouseMove(const FInputActionValue& Value);
	bool UsesOriginalViewMouseSamples() const
	{
		return bUseNativeOriginalViewCamera && (CameraView == EAcCameraView::Follow || CameraView == EAcCameraView::FirstPerson);
	}
	void PollOriginalViewMouse(double Now, double FrameSeconds);
	void ApplyOriginalViewMouseSample(const FVector2f& Counts, double Now, double FrameSeconds);
	uint32 GetOriginalViewMouseTurnButtons(float& OutTurnSpeed) const;
	void OnZoom(const FInputActionValue& Value);
	void OnShoulderPressed(const FInputActionValue& Value);
	/** #3698: the held camera keys' turn, tilt and zoom this tick. */
	void ApplyHeldCameraKeys(float DeltaSeconds);
	void RefreshOriginalViewAlternateArrows();
	void RequestOriginalViewHeadingStep(EAcCameraRotation Direction);
	void PollOriginalViewCameraPreferences();
	/** #5943: retail's alternate camera key (CameraActivateAlternateMode) is held: the arrows turn the camera. */
	bool IsAlternateCameraHeld() const;
	/** #5943: lets go of whatever the arrow keys hold when the alternate camera key takes them. */
	void ReleaseArrowKeyBindings();
	/** #5943: the alternate camera key let go, an arrow still down presses its own binding again. */
	void ResumeHeldArrowKeyBindings();
	bool IsArrowKeyHeld(const FKey& Key) const;
	/** #3698: the view-default and look-down camera keys. */
	void ResetCameraView();
	void LookDown();
	/** #3713: the first-person and map-mode keys: enter View, or leave it when it shows. */
	void ToggleCameraView(EAcCameraView View);
	/** #3713: back to the follow view at the tilt it had before first person or map mode. */
	void LeaveCameraView();
	/** The wheel's and held move keys' zoom (positive = out). Out of first person leaves it; either way leaves map mode. */
	void ZoomCamera(float DeltaCm);
	/** The mouse's and keys' tilt limits: first person looks further up. */
	float ClampCameraPitch(float Pitch) const;
	void CancelCameraOrbitGesture();
	void ReleaseCameraOrbitCapture();
	void SyncMouseRunState();
	void CancelMouseRun(bool bPreserveLeftConsumed = false);
	bool IsWorldMovementInterrupted() const;
	void ReconcileWorldInterruptions();
	uint32 ComposeMovementButtonMask(uint32 BaseMask) const;
	/** The viewport's high-precision capture for a gesture (a left-button orbit, a button look); false without one. */
	bool AcquireGestureCapture(const FPointerEvent* Event, const TOptional<FVector2D>& ScreenPress);
	void BeginOriginalViewAlternateLook();
	void EndOriginalViewAlternateLook();
	/** #3699: Key is one of camera.look's committed mouse buttons. */
	bool IsMouseLookButton(const FKey& Key) const;
	/** #3699: the viewport captures on the right button only while it is mouse-look. */
	void ApplyLookCaptureMode(APlayerController& PC);
	EMouseCaptureMode GetGameplayMouseCaptureMode() const;
	/** The edges of a game text field holding the keyboard: pause gameplay input, then resume it (#7462, #8412). */
	void UpdateTextEntryInputBlock(bool bTextEntryFocused);
	/** #8412: put the gameplay capture mode back after a text field let go, once no other owner holds it. */
	void RestorePendingGameplayCapture();
	bool IsCaptureRestoreInWorld(const APlayerController& PC) const;
	/** #3699: mouse-look on a button other than the right one, from the preprocessor's press and release. */
	void BeginButtonLook(const FPointerEvent& Event);
	void EndButtonLook(const FKey& Button);
	/** #3699: with mouse-look off the right button, a right click without a drag examines. */
	void BeginExamineClick();
	void NotifyExamineClickMove(const FPointerEvent& Event);
	void EndExamineClick();
	/** The cursor subsystem of the bound PlayerController's game instance (else the world's); may be null. */
	class UMattekarCursorSubsystem* FindCursorSubsystem() const;
	/** Hold the hidden 'input.ejected' cursor lease exactly while ejected; retries until the subsystem exists. */
	void ReconcileEjectedCursorLease();

	TWeakObjectPtr<UWorld> World;

	/** The PlayerController we bound to; if it changes (repossess/travel) we re-bind. */
	TWeakObjectPtr<APlayerController> BoundPC;
	bool bWarnedNoEIC = false;

	/** Runtime-created mapping context + actions (kept referenced so they aren't GC'd). */
	UPROPERTY(Transient)
	TObjectPtr<UInputMappingContext> Mapping;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInputAction>> Actions;

	struct FRuntimeBinding
	{
		FName ActionId;
		FAcInputChord Chord;
		EAcInputContext Context = EAcInputContext::Gameplay;
		EAcInputCombatModes CombatModes = EAcInputCombatModes::Any;
		EAcInputValueType ValueType = EAcInputValueType::Digital;
		uint32 BridgeButtonBit = 0;
		uint32 RetailAction = 0;
		uint32 RetailInputMap = 0;
	};
	TArray<FRuntimeBinding> RuntimeBindings;
	TArray<FRuntimeBinding> DecalBindings;
	TSet<int32> ActiveDecalBindings;
	TSet<uint32> DecalKeys;
	uint32 DecalButtonMask = 0;
	uint32 PublishedDecalButtonMask = 0;
	TArray<uint32> DecalMovementTransitions;
	TSet<int32> ActiveRuntimeBindings;
	struct FDeferredStancePress
	{
		uint64 Frame = 0;
		int32 BindingIndex = INDEX_NONE;
		FModifierKeysState Modifiers;
		bool bReleased = false;
	};
	TArray<FDeferredStancePress, TInlineAllocator<4>> DeferredStancePresses;
	FKey StanceToggleKey;
	uint64 StanceToggleFrame = 0;
	FAcInputPressBuffer PressedActions;
	/** Plugin presses survive the physical input flush on app or text focus changes. */
	FAcInputPressBuffer DecalPressedActions;
	TMap<FKey, FNativeMovementTap> UnpublishedNativeMovementKeys;
	TSet<FKey> NativeRunModifierKeys;
	TSet<FKey> NativeAlternateCameraKeys;
	FNativeMovementTap NativeMovementTaps;
	FName LastActivatedActionId;
	FName LastConsumedActionId;
	uint64 ActionActivationSerial = 0;
	uint64 ActionConsumptionSerial = 0;
	/** The live set: the player's, or Original View's while bOriginalViewBindings. */
	FAcInputBindingSet CommittedBindings;
	uint64 CommittedBindingsGeneration = 0;
	/** #5940: the player's set, held while Original View's keys are live. */
	FAcInputBindingSet PlayerBindings;
	/** #9506: the player's set under the live one's default pad buttons; unset while none are laid. */
	TOptional<FAcInputBindingSet> UnlayeredBindings;
	/** ac.Gamepad as the live set was made with it. */
	bool bGamepadApplied = false;
	/** Whether the live mappings were made with ac.UiMods on. */
	bool bModKeysApplied = false;
	FAcGamepadSettings GamepadSettings;
	FAcInputDeviceTracker DeviceTracker;
	FAcGamepadMovement GamepadMovement;
	FAcGamepadCrosses GamepadCrosses;
	FAcGamepadCursor GamepadCursor;
	FAcGamepadPointer GamepadPointer;
	FAcGamepadLockOn GamepadLockOn;
	FAcGamepadZoom GamepadZoom;
	FAcGamepadFocus GamepadFocus;
	FAcGamepadWheel GamepadWheel;
	FAcGamepadWheel GamepadTabWheel{true};
	/** Its button was pressed for GamepadSpellPlacer; HoldGamepadTabWheel sets it. */
	bool bTabWheelForPlacer = false;
	FAcGamepadSpellWalk GamepadSpellWalk;
	FAcGamepadSpellAim GamepadSpellAim;
	FAcGamepadWheel GamepadPlayerWheel{false, false};
	uint32 GamepadPlayerHeld = 0;
	FAcGamepadSides GamepadSides;
	FAcGamepadSpellPlacer GamepadSpellPlacer;
	/** Until when a second press on the button that chose a target is still that. */
	double GamepadAimedUntil = 0.0;
	/** What the pad's attack button attacks at, until changed or the weapon is put away. */
	uint32 GamepadAttackHeight = 2;
	double GamepadAttackHeldFrom = 0.0;
	FAcGamepadSpellWalk GamepadPowerWalk;
	float GamepadAttackPower = 0.0f;
	/** The power was set while the pad holds an attack: the bar shows it a moment later, so steps go on from here. */
	bool bGamepadSetPower = false;
	bool bGamepadInspects = false;
	/** That target was given something, so the press may come after the pad is back in the windows. */
	bool bGamepadAimGave = false;
	FGamepadStick MoveStick;
	FGamepadStick LookStick;
	TOptional<float> CameraHeadingDeg;
	TSharedPtr<const FAcOriginalViewKeymap> OriginalViewKeymap;
	/**
	 * #6113: Original View's keymap as last loaded or saved, and the set it projects from OriginalViewProjectionSource
	 * (the player's set), kept across view switches so an entry reads the config and projects only after a change.
	 */
	TSharedPtr<const FAcOriginalViewKeymap> SavedOriginalViewKeymap;
	FAcInputBindingSet OriginalViewProjectionSource;
	FAcInputBindingSet OriginalViewProjection;
	bool bOriginalViewProjectionValid = false;
	bool bOriginalViewBindings = false;
	bool bUseNativeOriginalViewCamera = false;
	FAcOriginalViewCameraControls OriginalViewCamera;
	FAcRetailPreferenceReader OriginalViewControlPreferences;
	float OriginalViewAdjustmentSpeed = 40.0f;
	bool bOriginalViewMouseTurning = false;
	bool bOriginalViewInvertMouseLook = false;
	float OriginalViewMouseSensitivity = 0.25f;
	float OriginalViewMouseSmoothing = 0.0f;
	FAcOriginalViewMouseInput OriginalViewMouseInput;
	bool bOriginalViewAlternateLook = false;
#if WITH_EDITOR
	bool bDiagnosticOriginalViewMouseLook = false;
#endif
	TSet<FKey> KeysRequiringRelease;
	/** #5943: the arrow keys physically down, which the held alternate camera key reads. */
	TSet<FKey> HeldArrowKeys;
	uint32 OriginalViewAlternateArrowMask = 0;
	/** Digital numpad holds dispatched before the viewport; never inferred from its key state. */
	TSet<FKey> HeldNumPadKeys;
	static bool IsNumPadKey(const FKey& Key);
	bool HandleNumPadKeyDown(const FKeyEvent& Event);
	TSet<FKey> AnalogAxesRequiringNeutral;
	TSet<FKey> LegacyViewReleasedKeys;
	TSet<FKey> LegacyViewHeldMovementKeys;
	TSet<FKey> LegacyViewRestoredMovementKeys;
	/** Keys pressed for the free camera and not yet seen released: their repeats never reach the client. */
	TSet<FKey> LegacyViewFlightKeys;
	TMap<FKey, uint32> LegacyViewMovementBitsByKey;
	uint32 LegacyViewMovementButtonMask = 0u;
	FModifierKeysState CurrentModifierKeys;
	struct FOptionsKeyPress
	{
		FModifierKeysState Modifiers;
		uint64 Frame = 0;
	};
	TMap<FKey, FOptionsKeyPress> OptionsKeyPresses;
	EAcInputCombatModes CurrentCombatMode = EAcInputCombatModes::Peace;

	/** Held-button bitfield (AcInputButtons), maintained by the press/release handlers. */
	uint32 ButtonMask = 0;
	uint32 CombatAttackHeight = 2;
	/** #3698: the attack held by a request (SetCombatAttackHeld) and by an attack key; see SetAttackSourceHeld. */
	bool bRequestedAttackHeld = false;
	bool bAttackKeyHeld = false;
	bool bDecalAttackHeld = false;
	bool bBound = false;
	bool bModalInputBlocked = false;
	bool bRetailKeyboardInputBlocked = false;
	bool bReviewInputBlocked = false;
	bool bCinematicInputBlocked = false;
	bool bAutopilot = false;
	uint32 AutopilotButtons = 0;
	bool bAutopilotSteer = false;
	float AutopilotHeadingDeg = 0.0f;
	uint32 AutopilotAttackHeight = 2;
	bool bLegacyViewInputBlocked = false;
	bool bLegacyViewClientTextMode = false;
	bool bEjectedInputBlocked = false;
	bool bEjectedCursorLeaseHeld = false;
	bool bAwaitingPhysicalRelease = false;
	bool bReleaseOnlyHeldControls = false;
	bool bApplicationInactive = false;
	bool bTextEntryInputBlocked = false;
	/** A text field let go while another owner held the viewport's capture mode (#8412). */
	bool bGameplayCaptureRestorePending = false;
#if WITH_DEV_AUTOMATION_TESTS
	/** Stands in for the bridge's in-world frame flag in a test world, which has no bridge frames. */
	TOptional<bool> InWorldOverrideForTest;
	TOptional<bool> WorldMovementInterruptedForTest;
	TOptional<FString> ViewportPointerBlockerForTest;
	TWeakObjectPtr<class UAcTargetedUseDomain> GamepadAimForTest;
	TOptional<uint32> GamepadAimTargetForTest;
	TFunction<bool(uint32 ObjectId)> PlacedForTest;
	TFunction<bool(const FAcNativeCombatInput&)> CombatForTest;
	TOptional<FGamepadCast> GamepadCastForTest;
	TFunction<TOptional<FAcNativeCombatInput>()> GamepadOpeningForTest;
	TFunction<bool(int64, uint32)> SpellCastForTest;
	uint32 GamepadPlayerForTest = 0;
	TFunction<bool(FName ActionId)> GamepadActionForTest;
#endif
	FAcLastPress LastPress;
	/** Rate limit for "World click dropped" (#7462, #8422). */
	FAcRepeatLogThrottle DroppedWorldClickLog{2.0, 30.0};
	/** The last left press began the click gesture; a later cancel leaves this set until the release (#8422). */
	bool bClickPressAccepted = false;
	bool bWheelOverHud = false;
	uint64 WheelEventSerial = 0;
#if WITH_EDITOR
	bool bDiagnosticPlatformFocusOverride = false;
	TSet<FKey> DiagnosticPhysicalKeys;
	/** #2808 diagnostic: the ejected editor camera's yaw last frame (and whose), to log a one-frame snap. */
	float LastEjectedViewYawDeg = 0.0f;
	const class FLevelEditorViewportClient* LastEjectedViewClient = nullptr;
	/** Core ticker: follow PIE eject/possess into SetEjectedInputBlocked, and log an ejected camera's yaw snap. */
	bool UpdateEjectedViewport(float DeltaTime);
	FTSTicker::FDelegateHandle EjectedViewportTicker;
#endif
	float LookHorizontalSensitivity = 1.0f;
	float LookVerticalSensitivity = 1.0f;
	bool bInvertVerticalLook = false;

	//~ Mouse-look (WoW right-mouse). bMouseLook while RMB held; HeadingDeg is the
	//~ character yaw UE commands (seeded from the live char heading on RMB-press, then
	//~ accumulated from mouse-X); PitchDeg is the UE-owned camera pitch from mouse-Y.
	bool  bMouseLook = false;
	/** #9968: hold mouse-look and the left button together to move forward. */
	bool bMouseLeftWorldHeld = false;
	bool bMouseRunActive = false;
	bool bMouseLeftParticipatedInRun = false;
	bool bLookUsedForMouseRun = false;
	int32 LastObservedPortalHolds = 0;
	/** #3699: the buttons a button look is held on (BeginButtonLook); none for the right button's look. */
	TArray<FKey, TInlineAllocator<2>> HeldLookButtons;
	bool bExamineClickHeld = false;
	float ExamineClickTravel = 0.0f;
	float HeadingDeg = 0.0f;
	float PitchDeg = DefaultPitchDeg;
	float ArmLengthCm = DefaultArmLengthCm; // wider third-person composition; scroll wheel remains authoritative
	float PreferredArmLengthCm = DefaultArmLengthCm; // #8415: the player's default distance, the view-default key's
	bool bCameraRecenterRequested = false;
	EAcCameraView CameraView = EAcCameraView::Follow;
	float FollowPitchDeg = DefaultPitchDeg; // the follow view's tilt while first person or map mode shows
	int32 CameraShoulderSide = 0;   // centered -> right -> left, cycled with V
	float CharHeadingDeg = 0.0f;
	bool  bHaveCharHeading = false; // a live character heading has been fed at least once

	//~ Object-command intents, consumed by the subsystem's pick.
	bool   bUsePressed = false;     // F / LMB double-click
	bool   bSelectPressed = false;  // LMB release below the drag threshold (use also selects)
	bool   bExaminePressed = false; // RMB released without a meaningful look drag
	void PublishExamineRequest(uint32 ObjectId);
	FAcExamineRequested ExamineRequested;
	FAcObjectUseRequested PlayerObjectUseRequested;
	uint32 ExamineRequestCount = 0;
	uint32 LastExamineIid = 0;
	FAcCameraOrbitGesture OrbitGesture;
	/** #8164: why the last left press did not start an orbit, logged if it is dragged. */
	FAcCameraOrbitRefusal OrbitRefusal;
	/** A left press that will not orbit: remember why (the preprocessor's gates and NotifyViewportPointerDown's). */
	void NoteLeftPressRefused(const struct FPointerEvent& Event, const FString& Reason);
	/** A drag the orbit gave up partway (no press to wait on): log why now, rate-limited. */
	void ReportOrbitAbandoned(const TCHAR* Reason);
	FAcWorldDragStarter WorldDragStarter;
	TWeakPtr<class SViewport> OrbitCapturedViewport;
	bool bOrbitCaptureTaken = false; // outlives the viewport, so the cursor is put back without it
	FAcLookCursorHold::FCalls MakeLookCursorCalls() const;
	FAcLookCursorHold LookCursorHold;
#if WITH_DEV_AUTOMATION_TESTS
	/** Stands in for the system cursor. */
	TOptional<FAcLookCursorHold::FCalls> LookCursorCallsForTest;
#endif
	float PendingOrbitYawDelta = 0.0f;
	bool bOrbitRotated = false;

	//~ RMB click-vs-drag: mouse-look deltas accumulated over the current RMB hold. A
	//~ release with (near) zero accumulated motion is a CLICK -> examine, not a look.
	float LookDragAccum = 0.0f;

	/** Slate input preprocessor: raw RMB down/up ahead of viewport capture, plus the
	 *  modifier chords (Shift+backtick console, Shift+Esc logoff) it consumes. */
	TSharedPtr<FAcGameInputPreprocessor> GamePreprocessor;
	FDelegateHandle InputDeviceConnectionHandle;

	/** Exactly one gameplay backend belongs to this input source. */
	TWeakObjectPtr<UAcLobbyDomain> NativeLobby;
	FAcBridgeInputWriter* Writer = nullptr;
	uint32 WriterBridgeEpoch = 0u;
};
