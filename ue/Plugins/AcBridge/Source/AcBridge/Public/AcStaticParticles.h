#pragma once

#include "Components/SceneComponent.h"
#include "AcParticlePrograms.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "ac_bridge_protocol.h"
#include "AcStaticParticles.generated.h"

class UAcAssetLibrary;
class UAcEffectsDomain;
struct FAcNativeParticleOwner;
struct AcObject;
namespace AcCore { struct FDatAnimationHook; }

USTRUCT()
struct FAcStaticParticleEmitter
{
	GENERATED_BODY()
	UPROPERTY(Transient)
	TObjectPtr<UAcParticleComponent> Component = nullptr;
	double LastUpdate = 0.0;
	/** A glow sprite on a fixture (a torch's halo), drawn only where glow cards are: the fixture's
	 *  light, its remastered fixture or the glow card stand-in replaces it. */
	bool bFixtureGlow = false;
	/** A retail haze card's emitter: drawn only where haze cards are (AcParticleHazeCard.h); in
	 *  Remastered UAcHazeCardComponent's lasting haze stands in. */
	bool bHaze = false;
	uint32 InfoId = 0;
	uint32 InstanceSerial = 0;
	uint32 ScriptId = 0;
};

/** One particle program and emitter table per locally simulated DAT placement. */
UCLASS()
class UAcStaticParticleComponent final : public USceneComponent
{
	GENERATED_BODY()
public:
	UAcStaticParticleComponent();
	bool InitializeProgram(TSharedPtr<const FAcParticleProgramLibrary> InPrograms,
		uint32 InSetupId, UAcAssetLibrary* InAssets, UAcEffectsDomain* InEffects,
		uint32 InParentCellId, bool bInExamination = false, bool bInSharedPlacement = false,
		bool bInPlacedObject = false, bool bStartDefault = true, const FAcParticleSetupProgram* InSetup = nullptr);
	void TickComponent(float DeltaTime, ELevelTick TickType,
		FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	void InvalidateVisuals();
	/** Cell eligibility moved: a program sleeping on a now-eligible cell resumes next frame. */
	void WakeForCellEligibility();
	/** The camera moved: a program sleeping beyond the distance cap resumes once the camera could
	 *  have brought an emitter back into range. Returns false when it no longer needs camera wakes
	 *  (it woke, or it is not distance-dormant), so the domain can drop it from its list. */
	bool WakeForViewDistance(const FVector& CamPos, bool bCamValid, bool bCapChanged);
	void ApplyWorldOffset(const FVector& InOffset, bool bWorldShift) override;
	FString GetStats() const;
	uint32 GetSetupId() const { return SetupId; }
	/** Sleeping: every retained emitter defers its hidden update until the next tick. */
	bool IsDormant() const { return bDormant; }
	/** Sleeping in an eligible cell because every retained emitter is beyond the distance cap. */
	bool IsDistanceDormant() const { return bDistanceDormant; }
	/** Keep this program out of Original View: it belongs to a fixture retail does not have. */
	void MarkRemasteredOnly() { bRemasteredOnly = true; }

private:
	friend class UAcEffectsDomain;
	friend class FAcDynamicParticleProgramTest;
	friend class FAcOriginalViewStaticParticleTest;
	bool PlayScript(uint32 ScriptId);
	bool ApplyAnimationHook(const AcCore::FDatAnimationHook& Hook);
	bool ApplySessionEvent(const struct FAcNativeParticleEvent& Event,
		const TSharedPtr<class FAcNativePresentationAudit, ESPMode::ThreadSafe>& Audit, double Now);
	void SetSessionDriven();
	/** UAcParticleComponent::SetHookTurnsWithPart, for every emitter running now. */
	void SetHooksTurnWithParts(bool bTurn);
	void SampleNativeOwner(const AcObject& Object, uint32 OwnerSerial, FAcNativeParticleOwner& Out) const;
	void VisitOriginalViewCards(const FVector& Camera, TFunctionRef<bool(uint32)> IsVisibleCell,
		TFunctionRef<void(uint32, const FAcParticleCard&)> Visit) const;
	/** bAnyDistance also visits an emitter past its view distance (its live particles, still held), as the
	 *  world portal's hue reads it (#8329). An emitting emitter with no live particle yet (a persistent swirl
	 *  first seen from past its view distance never emits) visits one near-transparent card of its
	 *  particle mesh, so the hue is known before the swirl is. */
	void VisitPlacedCards(const FVector& Camera, TFunctionRef<void(const FAcParticleCard&)> Visit,
		bool bAnyDistance = false) const;
	void SetPlacedState(uint32 CellId, bool bOwnerVisible, bool bDrawPrimitives, bool bReplaced);

    friend class UAcHoltburgFixtureComponent;
	friend class UAcStandingCandleComponent;
	friend class UAcFixtureSmokeComponent;
	friend class UAcWallTorchComponent;
	friend class UAcCupSconceComponent;
	friend class UAcFlameFixtureComponent;
	friend class UAcStaticWeaponElementComponent;
	friend class FAcStaticWeaponElementTest;
	friend class UAcGharundimLanternComponent;
	friend class UAcFurnishedChamberHearthComponent;
	friend class UAcFireplaceFireComponent;
	friend class UAcFireBurstComponent;
	friend class UAcContainedWaterComponent;
	friend class UAcGlowCardLightComponent;
	friend class UAcHazeCardComponent;
	friend class UAcLavaRunComponent;
	friend class FAcGlowCardLightTest;
	friend class FAcHazeCardStandInTest;
	friend class FAcLavaRunTest;
	friend class FAcFireBurstTest;
	friend class FAcContainedWaterTest;
	friend class FAcFireplaceFireTest;
	friend class FAcCoalBrazierGameFireTest;
	friend class FAcLooseFireTest;
	friend class FAcLooseFireVariantTest;
	friend class FAcHearthHeldFireTest;
	friend struct FAcFireKitTestFixture;
	friend class FAcWallTorchTest;
	friend class FAcCupSconceTest;
	friend class FAcFlameFixtureTest;
	friend class FAcGharundimLanternTest;
	friend class FAcStandingCandleTest;
	friend class FAcStaticParticleProgramTest;
	friend class FAcStaticParticleSchedulingTest;
	friend class FAcStaticParticleDistanceTest;
	void AdvanceProgram(float DeltaTime);
	void ScheduleNextUpdate();
	/** The one way a program asks for its component tick. A session program never gets one: the effects domain
	 *  advances it each frame, and an engine tick switched on and off every frame is slow in a dense town (#9386). */
	void SetOwnTickEnabled(bool bEnable);
	bool IsCellEligible() const;
	void ExecuteOperation(const FAcParticleOperation& Operation);
	void DestroyEmitter(uint32 Id);
	void RecordNativeEvent(AcParticleOperation Operation, uint32 ScriptId = 0,
		uint32 EmitterId = 0, const FAcStaticParticleEmitter* Emitter = nullptr) const;
	TSharedPtr<const FAcParticleProgramLibrary> Programs;
	TWeakObjectPtr<UAcAssetLibrary> Assets;
	TWeakObjectPtr<UAcEffectsDomain> Effects;
	uint32 ParentCellId = 0;
	bool bExamination = false;
	/** A retail glow card, drawn only in Classic (or with ac.GlowCards 1). */
	bool bGlowCard = false;
	/** A lightless fixture whose program also draws a glow sprite (a torch with a halo, #3727): with
	 *  the sprite gone nothing lights round it, so the glow card stand-in does. */
	bool bGlowFixture = false;
	/** A program that draws a retail haze card (AcParticleHazeCard.h): UAcHazeCardComponent stands
	 *  lasting haze in for it under Remastered. */
	bool bHazeCard = false;
	/** The kind of haze that stand-in draws (an EAcHazeKind, AcParticleHazeCard.h): only emitters of that
	 *  kind give way to it, so a haze it does not draw keeps retail's sprites. */
	uint8 HazeCardKind = 0;
	/** One of many placements sharing a block's scenery actor (an instanced mound's jet): it gets no
	 *  per-program stand-ins, so a haze card there keeps retail's sprites. */
	bool bSharedPlacement = false;
	bool bPlacedObject = false;
	/** A server object's program owned by a stationary creature (an NPC), not a fixture: its halo gets no
	 *  outdoor glow stand-in (#8555). */
	bool bPlacedCreature = false;
	/** A Mattekar-only fixture's flame (a generated light slot): retail has no such object, so Original View
	 *  never draws it. */
	bool bRemasteredOnly = false;
	bool bSessionDriven = false;
	bool bPlacedVisible = true;
	bool bPlacedDrawPrimitives = true;
	bool bPlacedReplaced = false;
	FAcParticleScriptQueue Queue;
	TWeakPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> PresentationAudit;
	FRandomStream Random;
	UPROPERTY(Transient)
	TMap<uint32, FAcStaticParticleEmitter> Emitters;
	uint32 SetupId = 0;
	uint32 NativeObjectId = 0;
	uint64 NativeHistoryGeneration = 0;
	uint32 SessionDefaultScriptId = 0;
	FAcParticleSetupProgram OwnerSetup;
	uint32 NextEmitterId = 0xFFFF0000;
	uint64 Creates = 0;
	double Clock = 0.0;
	double LastTickWorldTime = -1.0;
	/** Camera position the distance sleep was decided against, and how far it may move before
	 *  the nearest retained emitter could re-enter its cap (rebased with the world origin). */
	FVector DistanceSleepCamPos = FVector::ZeroVector;
	float DistanceSleepSlackCm = 0.0f;
	bool bDormant = false;
	bool bDistanceDormant = false;
	bool bReportedWorkLimit = false;
	/** The owner's setup lights follow the exterior night schedule (#3010): its flames go dark
	 *  by day with them. Decided on the first update, after the placement attached its lights. */
	bool bScheduleChecked = false;
	bool bExteriorSchedule = false;
	float DuskFraction = 0.0f;
};
