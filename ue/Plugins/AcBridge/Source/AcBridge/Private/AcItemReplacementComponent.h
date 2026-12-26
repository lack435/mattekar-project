#pragma once

#include "AcPlacedSleep.h"
#include "Components/ActorComponent.h"
#include "AcItemReplacementComponent.generated.h"

class UMaterialInterface;
class UStaticMeshComponent;

/** ac.RemasteredItems 0: every item presents Classic, for review (development builds only). Game thread. */
bool AcRemasteredItemsReviewedOff();

/**
 * Presentation overlay for a Remastered portable item (ADR 0045): draws the registered replacement mesh in
 * place of the Classic Setup mesh, wielded or dropped, while the hidden source keeps all collision. Shown
 * only when the Characters family is Remastered (ADR 0027 places equipment presentation there).
 */
UCLASS(Transient)
class UAcItemReplacementComponent final : public UActorComponent, public FAcPlacedSleeper
{
	GENERATED_BODY()

public:
	UAcItemReplacementComponent();

	/** Called by the object mirror every frame for a static item actor (bHeldByPlayer while the player wields or
	 *  holds it), and by AttachStatic; a no-op for unregistered Setups. A new overlay
	 *  presents in this call, so the frame the item appears never draws it Classic (#7413). WeenieClassId (0 for a
	 *  static) picks a weenie variant payload over the Setup's own (AcItemReplacement::FindWeeniePayload). */
	static void Attach(UStaticMeshComponent& Source, uint32 SetupId, uint32 PlacementVariant, bool bNoDraw,
		bool bHeldByPlayer, bool bMatchesSetupGeometry = true, uint32 WeenieClassId = 0);

	/** Called by the world streamer once for a static: one standing on an item's world Setup (a smith's wall, a weapon
	 *  rack: #4291), at rest and not held, or one that is a weapon's or shield's bare GfxObj (a dungeon wall: #9069)
	 *  with a reviewed equivalent (AcItemReplacement::FindPlacedItemSetup). A no-op for any other model. */
	static void AttachStatic(UStaticMeshComponent& Source, uint32 ModelId);

	/** Called by the character domain every frame for a recolored item: the payload its texture overrides draw
	 *  (AcItemReplacement::FindMaterialPayload; empty draws Classic, as for a material it has no payload for), and
	 *  that payload's materials for its live palette, one per material slot, or none for its default look (the
	 *  authored colours, or an alias's tinted surfaces). A no-op when Source has no overlay. */
	static void SetRecolor(const UStaticMeshComponent& Source, const FString& Payload,
		TConstArrayView<UMaterialInterface*> Materials);

	/** The payload directory of the replacement Owner shows now (or hides the item for while its mesh loads), or empty
	 *  while it draws its Classic mesh. */
	static FString FindDrawnPayload(const AActor& Owner);

	/** Whether Owner's item draws nothing while its Remastered mesh loads (#7413): what it carries (a weapon's
	 *  element) waits with it. */
	static bool IsHiddenForLoad(const AActor& Owner);

	/** Whether SetRecolor with Payload would switch Source's overlay to another payload, which rebuilds the
	 *  replacement presentation (the costly part of a recolor; #4502 budgets it per tick). */
	static bool WouldSwitchPayload(const UStaticMeshComponent& Source, const FString& Payload);

	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	uint32 GetSleepSignature() const override;

private:
	friend class FAcPlacedSleepItemTest;
	friend class FAcItemReplacementStaticOwnersTest;
	friend class FAcItemReplacementPlacedGfxObjTest;
	friend class FAcItemReplacementMaterialSwitchTest;
	friend class FAcItemReplacementRetainedLookTest;
	friend class FAcItemReplacementRestingVelocityTest;
	void Present();
	/** Whether the item should draw now: not no-draw, Remastered items on, a source mesh, no placed prop
	 *  holding the object at rest, and no town remaster drawing the static itself. */
	bool IsWanted() const;
	static bool IsTakenByTownRemaster(const UStaticMeshComponent& Source);
	void Restore();
	/** Hide the source as the overlay's own (it gives it back on Restore). */
	void TakeSource();
	/** Keep a once-held item's drawn look alive for its next wield (AcItemReplacement::RetainLook). */
	void RetainDrawnLook() const;
	/** ac.RemasteredItems.Trace: log what a held item draws when it changes (development builds), at the end of each
	 *  frame's ticks (TraceAfterTick). */
	void TraceDrawn();
	static void TraceAfterTick(UWorld* World, ELevelTick TickType, float DeltaSeconds);
	void ApplyRecolor();
	/** Draw Payload from now on (empty: Classic), dropping what the old one resolved. */
	void SwitchPayload(const FString& Payload);

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Source = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Replacement = nullptr;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> Recolor;

	/** The default look of an alias whose surfaces show other textures than its base's (FindVariantMaterials), one
	 *  per slot; empty when it draws the authored materials. Resolved once the mesh loads. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> VariantMaterials;

	/** The payload drawn: the Setup's own until its texture overrides pick another, or none (SetRecolor). */
	FString Directory;
	FTransform Pose = FTransform::Identity;
	uint32 SetupId = 0;
	/** The bare GfxObj the static places, whose frame the payload stands in (FindPlacedPose); 0 for a Setup. */
	uint32 PlacedGfxObjId = 0;
	uint32 PlacementVariant = 0;
	uint32 PosedVariant = MAX_uint32;
	bool bPoseValid = false;
	bool bNoDraw = false;
	bool bApplied = false;
	bool bSourceVisible = true;
	bool bReportedFailure = false;
	bool bVariantResolved = false;
	/** A fade held a slot at the last ApplyRecolor, so the wanted look may still be to come. */
	bool bFadeUnresolved = false;
	// The player wielded or held the item while this overlay drew it: its look is kept when it goes (RetainLook).
	bool bPlayerHeld = false;
	// When the wanted mesh started loading (world real time): the item hides meanwhile. Negative when none loads.
	double MeshPendingSinceSeconds = -1.0;
	// What TraceDrawn last logged.
	const TCHAR* TracedDrawn = nullptr;
	// A placed prop held the object at rest at the last mirror call (UAcAuthoredPropComponent::ClaimsRestingSource).
	bool bClaimedByProp = false;
};
