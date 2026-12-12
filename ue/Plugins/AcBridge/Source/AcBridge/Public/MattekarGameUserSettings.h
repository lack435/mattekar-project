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
}

/** Mattekar's player-facing frame rate limits: 0 is no limit, anything else is in Min-Max. */
namespace MattekarFrameRate
{
	inline constexpr float Min = 10.0f;
	inline constexpr float Max = 240.0f;

	ACBRIDGE_API bool IsValid(float Limit);

	/** Resolve a raw limit into the player-facing whole values; anything not finite and positive is no limit. */
	ACBRIDGE_API float Normalize(float Limit);

	/** An unset refresh rate means no pre-world screen. Zero means its refresh rate is unknown. */
	ACBRIDGE_API float ResolveEffective(float Limit, float BackgroundLimit, bool bHasFocus,
		TOptional<float> PreWorldRefreshRate = {});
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
#endif
	float GetBackgroundFrameRateLimit() const { return BackgroundFrameRateLimit; }
	void SetBackgroundFrameRateLimit(float Value) { BackgroundFrameRateLimit = Value; }
	/**
	 * Republish the frame rate limit when the active caps change. Poll focus because
	 * an activation event does not always arrive (#3381).
	 */
	void UpdateRuntimeFrameRateLimit(bool bHasFocus, TOptional<float> PreWorldRefreshRate);
	/**
	 * Publish the player's limit for the owner's teardown: t.MaxFPS outlives a play session,
	 * and an apply may have published a background limit since the last poll.
	 */
	void EndRuntimeFrameRateLimit();

	virtual void ConfirmVideoMode() override;
	virtual void SaveSettings() override;
	virtual void ValidateSettings() override;
	virtual void SetToDefaults() override;
	virtual float GetEffectiveFrameRateLimit() override;

private:
	/** Off by default, so a background editor or capture run keeps its full frame rate. */
	UPROPERTY(Config)
	float BackgroundFrameRateLimit = 0.0f;

	bool bBackgroundFrameRateLimitActive = false;
	TOptional<float> PreWorldRefreshRate;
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
