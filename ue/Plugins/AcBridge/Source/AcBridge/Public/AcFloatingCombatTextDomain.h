#pragma once

#include "AcDomain.h"
#include "AcUiModel.h"
#include "Math/Vector2D.h"
#include "Templates/SharedPointer.h"
#include "AcFloatingCombatTextDomain.generated.h"

class FAcFloatingCombatTextModel;
class SWidget;
class UAcBridgeSubsystem;
class UAcCameraDomain;
class UAcLegacyViewDomain;
class UAcObjectMirror;
class UGameViewportClient;
class FSlateWindowElementList;
struct FGeometry;

/**
 * #2341 S1: floating damage and miss numbers for the player's own combat. The UI model's typed combat
 * records (melee and missile hits and evasions both ways, the magic line parse: spell hits and drains
 * both ways, a resist on you) become numbers (AcFloatingCombatTextModel) over the target's head or the
 * player's; a record names the other party but carries no id, so an outgoing number rides the selection
 * when the names match, else the nearest radar contact of that name, else it is dropped. Incoming numbers
 * are hidden in first person (the user's 7(b)). #2341 S3: the model's vital changes (heals, restores and
 * periodic ticks the bridge parses from ACE's text) show the same way: "+N" in the heal tone, periodic
 * ticks smaller with no crit pop; stamina and mana show nothing (3(a)). #2409: a hit you deal takes its damage
 * type's colour (the theme's damage group), a number on you starts at your legs and falls, the killer's line puts
 * a skull over the creature it names (one you hit lately, else the selection), and Settings > Interface can hide
 * your evades, the hits on you for nothing and your resists. #7374: your target's resist (a Magic system line) shows
 * over it, and Settings can hide the target's evades, your hits on it for nothing and its resists. Drawn on a hit-test-invisible raw Slate overlay in its
 * own world-overlay band, over the selection markers, projected at paint time as they are.
 *
 * Registered after the selection indicator (and so after the object mirror, the camera and the UI model
 * it reads). Only shown in the Remastered HUD; cleared when it is hidden or the bridge is lost.
 */
UCLASS()
class ACBRIDGE_API UAcFloatingCombatTextDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	UAcFloatingCombatTextDomain();
	~UAcFloatingCombatTextDomain();

	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/** Paint the live numbers into the overlay's geometry (the overlay calls it at paint time). */
	int32 PaintNumbers(const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements, int32 LayerId,
		float InheritedOpacity) const;

	/** Harness/editor introspection: whether the overlay is in the viewport. */
	bool IsOverlayPresent() const { return Overlay.IsValid(); }
	/** Harness/editor introspection: how many numbers are live. */
	int32 GetLiveCount() const;

private:
	friend class FAcOriginalViewNativePresentationTest;

	UFUNCTION()
	void HandleCombatHit(const FAcUiCombatHit& Hit);
	void HandleVitalChange(const FAcUiVitalChange& Change);
	UFUNCTION()
	void HandleSystemMessage(const FAcUiSystemMessage& Message);

	void EnsureOverlay();
	void TeardownOverlay();
	void ClearNumbers();
	void SpawnPending(uint32 PlayerGuid);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcUiModel> UiModel = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcCameraDomain> Camera = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> OriginalView = nullptr;

	TWeakObjectPtr<UGameViewportClient> OverlayViewport;
	TSharedPtr<SWidget> Overlay;

	/** The live numbers (shared only so this header need not see the private model type). */
	TSharedPtr<FAcFloatingCombatTextModel> Model;
	/** Records the model broadcast this frame, spawned on this domain's tick (which knows the player). */
	TArray<FAcUiCombatHit> PendingHits;
	/** S3: vital changes the model broadcast this frame, spawned with the hits. */
	TArray<FAcUiVitalChange> PendingVitalChanges;
	FDelegateHandle VitalChangeHandle;
	/** #7374: this frame's "X resists your spell" lines, spawned with the hits. */
	TArray<FAcUiSystemMessage> PendingResists;
};
