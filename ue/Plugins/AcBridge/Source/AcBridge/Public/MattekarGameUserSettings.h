#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameUserSettings.h"
#include "Misc/Optional.h"
#include "MattekarGameUserSettings.generated.h"

/**
 * Mattekar's player-facing resolution-scale range. The engine's own floor
 * (Scalability::MinResolutionScale) is 0, and 0 is a sentinel rather than a value:
 * sg.ResolutionQuality defaults to 0, and Scalability::SetResolutionQualityLevel treats 0
 * as "leave the project's default screen percentage alone". Clamping that sentinel into
 * 25-100 would pin every fresh profile at the 25% floor, so it has to resolve to Default.
 */
namespace MattekarResolutionScale
{
	inline constexpr float Min = 25.0f;
	inline constexpr float Max = 100.0f;
	inline constexpr float Default = 100.0f;

	/** True when a raw engine scale carries no player choice yet. */
	ACBRIDGE_API bool IsUnset(float RawValue);

	/** Resolve a raw engine scale into Mattekar's range, mapping the unset sentinel to Default. */
	ACBRIDGE_API float Normalize(float RawValue, float EngineMin = Min, float EngineMax = Max);

	/** The lowest scale the change from a scaled desktop gives: FSR and DLSS go down to a third. */
	inline constexpr float ScaledDesktopMin = 33.0f;

	/** The scale that draws as many pixels on the real desktop as Value did on one Windows showed DisplayScale times smaller. */
	ACBRIDGE_API float FromScaledDesktop(float Value, float DisplayScale);
}

/**
 * Mattekar's player-facing frame rate limits: 0 is no limit, anything else is in Min-Max. The foreground limit
 * can also be MatchDisplay, its default (#9358): the refresh rate of the display the game window is on,
 * but never under MatchDisplayMin.
 */
namespace MattekarFrameRate
{
	inline constexpr float Min = 10.0f;
	inline constexpr float Max = 240.0f;
	/** The foreground limit follows the display. Never saved as a number: see bFrameRateUnlimited. */
	inline constexpr float MatchDisplay = -1.0f;
	/** The cap for a display whose refresh rate cannot be read. */
	inline constexpr float FallbackRefreshRate = 60.0f;
	/** MatchDisplay never caps below this: a remote session can report 32 Hz. */
	inline constexpr float MatchDisplayMin = 60.0f;
	/** Default unfocused FPS cap for EAcUnfocusedMode::Reduced (keeps 3D rendering alive at low GPU load). */
	inline constexpr float ReducedUnfocusedLimit = 15.0f;

	ACBRIDGE_API bool IsValid(float Limit);

	/** Resolve a raw limit into the player-facing whole values; anything not finite and positive is no limit. */
	ACBRIDGE_API float Normalize(float Limit);

	/** Normalize for the foreground limit, which keeps MatchDisplay. */
	ACBRIDGE_API float NormalizeForeground(float Limit);

	/** The cap a display's refresh rate gives; zero (unknown) is FallbackRefreshRate. */
	ACBRIDGE_API float FromRefreshRate(float RefreshRate);

	/** The cap MatchDisplay gives on a display with this refresh rate: at least MatchDisplayMin. */
	ACBRIDGE_API float MatchDisplayLimit(float RefreshRate);

	/** An unset PreWorldRefreshRate means no pre-world screen. Zero means its refresh rate is unknown.
	 *  An optional UnfocusedOverrideLimit caps the effective rate further (Reduced / Status-only hibernation).
	 *  DisplayRefreshRate is what MatchDisplay follows: zero when unknown, unset (no limit) with no game window. */
	ACBRIDGE_API float ResolveEffective(float Limit, float BackgroundLimit, bool bHasFocus,
		TOptional<float> PreWorldRefreshRate = {}, TOptional<float> UnfocusedOverrideLimit = {},
		TOptional<float> DisplayRefreshRate = {});
}

/** The size each display mode uses (#9822). Borderless is always the desktop's; the other two are the player's own. */
namespace MattekarDisplaySize
{
	inline constexpr int32 MinWidth = 640;
	inline constexpr int32 MinHeight = 480;

	/** False for a size no display mode offers, such as none stored or the Status Only tile's. */
	ACBRIDGE_API bool IsUsable(FIntPoint Size);

	/** The size a mode uses: what the player last had in it (LastUsed), else the desktop's, or a window that fits on it. */
	ACBRIDGE_API FIntPoint ForMode(EWindowMode::Type Mode, FIntPoint LastUsed, FIntPoint Desktop);

	/** Whether Size is no larger than the desktop either way. Everything fits an unknown desktop. */
	ACBRIDGE_API bool Fits(FIntPoint Size, FIntPoint Desktop);

	/**
	 * The size Alt+Enter and F11 go to (#10489): ForMode's, but a last size larger than the desktop counts only when it
	 * is the full screen size the player picked in Settings (PickedLarger).
	 */
	ACBRIDGE_API FIntPoint ForToggle(EWindowMode::Type Mode, FIntPoint LastUsed, FIntPoint Desktop, FIntPoint PickedLarger);

	/**
	 * A size saved while Windows scaled the game by Scale (#10487), in real pixels: a window keeps its size on the screen
	 * as far as there is room, and a full screen size that was the scaled desktop's becomes the real desktop's.
	 */
	ACBRIDGE_API FIntPoint FromScaledDesktop(EWindowMode::Type Mode, FIntPoint Size, float Scale, FIntPoint Desktop);
}

/** Engine-owned video/scalability settings and the sole display recovery record. */
UCLASS(Config = GameUserSettings)
class ACBRIDGE_API UMattekarGameUserSettings final : public UGameUserSettings
{
	GENERATED_BODY()

public:
	/** Suppress the engine's windowed-resize auto-confirm until Keep or Revert. */
	bool BeginMattekarDisplayPreview();
	bool KeepMattekarDisplayPreview();
	bool RevertMattekarDisplayPreview();
	bool IsMattekarDisplayPreviewPending() const { return bDisplayPreviewPending; }
	bool DidRecoverSafeMode() const { return bRecoveredSafeMode || bRecoveredScalabilitySafeMode; }
	/**
	 * The game window is a stand-in that is not the player's choice (the Status Only tile) from Begin to End. The
	 * engine stores and confirms every size a windowed game takes; meanwhile the player's own size stays (#9822).
	 */
	void BeginTemporaryWindow();
	void EndTemporaryWindow();
	bool IsTemporaryWindow() const { return HeldResolution.IsSet(); }
	/** The size last kept in a mode, zero when none was. Borderless has none. */
	FIntPoint GetLastResolution(EWindowMode::Type Mode) const;
	/** The desktop size of the display the game window is on. */
	FIntPoint GetGameDesktopResolution() const;
	/** The size Alt+Enter and F11 go to in this mode, on the display the game window is on. */
	FIntPoint GetToggleResolution(EWindowMode::Type Mode) const;
	/**
	 * Alt+Enter used to pick the largest mode the graphics driver lists, which can be far larger than the monitor (AMD
	 * Virtual Super Resolution, NVIDIA DSR), and it was saved (#10489). Forgets such a full screen size unless the player
	 * picked it in Settings; true when the size in use changed, to the desktop's.
	 */
	bool RepairLargeFullscreenResolution(FIntPoint Desktop);
	/**
	 * Turns the sizes saved before the game handled display scaling into real pixels, once; true when the size in use
	 * changed. A full screen size among Modes, the monitor's own, stays. Borderless and windowed games also lower their render scale, so the frame costs about what it did.
	 */
	bool CarrySizesOverScaling(float Scale, FIntPoint Desktop, const TArray<FIntPoint>& Modes);
	/** Publish and persist repairs discovered by ValidateSettings from an owning caller. */
	bool CommitMattekarValidationRepairs(FString& OutError);
	/** Route the current engine and Mattekar config candidates through the pair owner. */
	bool SaveMattekarPair(FString& OutError);
	/** Consume an engine-initiated virtual-save failure for player-visible reporting. */
	bool ConsumeMattekarPersistenceError(FString& OutError);
	/**
	 * True once after validation found no settings for the current version (a first run,
	 * or an engine version reset that already discarded the player's video choices), so
	 * the recommended tier can be chosen for this PC without overriding a real choice.
	 */
	bool ConsumeFreshProfile();
	/**
	 * Editor only: take the scalability groups (resolution scale and quality tiers) from the
	 * pair's GameUserSettings.ini. The editor process starts with EditorSettings.ini's groups
	 * instead, so without this a scale chosen in PIE was saved but never read back.
	 */
	void AdoptPairScalabilityInEditor();
#if WITH_DEV_AUTOMATION_TESTS
	bool HasValidationRepairsPendingForProof() const { return bValidationRepairsPending || bScalabilityRepairsPending; }
	bool HasValidVersionForProof() { return IsVersionValid(); }
#endif
	/** The player's foreground limit: MatchDisplay, 0 (Unlimited) or a number. GetFrameRateLimit reads 0 for both of the first two. */
	float GetForegroundFrameRateLimit() const;
	void SetForegroundFrameRateLimit(float Value);
	float GetBackgroundFrameRateLimit() const { return BackgroundFrameRateLimit; }
	void SetBackgroundFrameRateLimit(float Value) { BackgroundFrameRateLimit = Value; }
	/**
	 * Republish the frame rate limit when the active caps change. Poll focus because
	 * an activation event does not always arrive (#3381).
	 */
	void UpdateRuntimeFrameRateLimit(bool bHasFocus, TOptional<float> PreWorldRefreshRate,
		TOptional<float> UnfocusedOverrideLimit = {}, TOptional<float> DisplayRefreshRate = {});
	/**
	 * Publish the player's limit for the owner's teardown: t.MaxFPS outlives a play session,
	 * and an apply may have published a background limit since the last poll. With no game window
	 * left, MatchDisplay is no limit.
	 */
	void EndRuntimeFrameRateLimit();

	virtual void ConfirmVideoMode() override;
	virtual void LoadSettings(bool bForceReload = false) override;
	virtual void SaveSettings() override;
	virtual void ValidateSettings() override;
	virtual void SetToDefaults() override;
	virtual float GetEffectiveFrameRateLimit() override;

private:
	/** The desktop size, and Windows' display scale, of the display the settings open the game on, before there is a game window. */
	FIntPoint GetStartupDesktopResolution(float& OutScale, TArray<FIntPoint>& OutModes) const;

	/** Whether the loaded file is from before the game handled display scaling (#10487). */
	bool IsFileFromScaledDesktop() const;

	/** Confirms the running mode and remembers its size as that mode's. */
	void ConfirmAndRememberVideoMode();

	/** The rate to publish now, from the player's limits and the runtime caps below. */
	float ResolvePublishedFrameRateLimit(bool bHasFocus) const;

	/**
	 * Whether the engine's saved FrameRateLimit=0 is the player's own Unlimited (#9358). False, the default and what a
	 * file from before this key reads, makes that 0 MatchDisplay, which is what moves an older file's Unlimited over
	 * once; an Unlimited picked since is saved as True. A build without the key reads 0 as Unlimited, as it always has.
	 */
	UPROPERTY(Config)
	bool bFrameRateUnlimited = false;

	/** Off by default, so a background editor or capture run keeps its full frame rate. */
	UPROPERTY(Config)
	float BackgroundFrameRateLimit = 0.0f;

	/** The size last kept in Fullscreen and in Windowed; zero is none yet. */
	UPROPERTY(Config)
	FIntPoint LastFullscreenResolution = FIntPoint(0, 0);
	UPROPERTY(Config)
	FIntPoint LastWindowedResolution = FIntPoint(0, 0);
	/** The full screen size larger than the desktop that the player kept in Settings; zero for none. */
	UPROPERTY(Config)
	FIntPoint PickedLargerResolution = FIntPoint(0, 0);
	/** The saved sizes are in real pixels; a file from before #10487 lacks the line (IsFileFromScaledDesktop). */
	UPROPERTY(Config)
	bool bSizesInRealPixels = false;

	/** The player's size while the window is temporary. */
	TOptional<FIntPoint> HeldResolution;
	bool bBackgroundFrameRateLimitActive = false;
	TOptional<float> PreWorldRefreshRate;
	TOptional<float> UnfocusedOverrideLimit;
	TOptional<float> DisplayRefreshRate;
	bool bFrameRateUncappedActive = false;
	bool bDisplayPreviewPending = false;
	bool bRecoveredSafeMode = false;
	bool bValidationRepairsPending = false;
	// Kept apart from the other repairs and recoveries: in the editor they describe
	// EditorSettings.ini's groups, which AdoptPairScalabilityInEditor replaces with the pair's (#4556).
	bool bScalabilityRepairsPending = false;
	bool bRecoveredScalabilitySafeMode = false;
	bool bFreshProfile = false;
	FString PendingPersistenceError;
};
