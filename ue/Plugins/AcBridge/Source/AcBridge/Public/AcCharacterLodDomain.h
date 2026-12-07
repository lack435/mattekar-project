#pragma once

#include "AcDomain.h"
#include "MattekarPlayerSettings.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcCharacterLodDomain.generated.h"

class UAcBridgeSubsystem;
class UAcCharacterPresentationDomain;
class UAcCreaturePilotComponent;
class USkinnedMeshComponent;

/**
 * The character LOD budget (#4527, #4534, AcCharacterLod). Each tick every character with coarser levels draws the
 * level its screen size asks for, and while together they would draw more than the Character Detail tier's triangle
 * budget, the least prominent step down first, never past a remastered creature's measured floors. It places the
 * remastered creature pilots (which register when they bind) and every presented player and NPC whose mesh has
 * coarser levels (a Restored outfit wearing a remastered garment); the local player always keeps full detail. The
 * settings apply pushes the tier (SetCharacterDetail). Registered after the character presentation that binds them;
 * gated on Ctx.bInWorld and ac.CharacterLod.
 */
UCLASS()
class ACBRIDGE_API UAcCharacterLodDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/** Place Pilot under the budget from the next tick on; it leaves when destroyed. */
	void Register(UAcCreaturePilotComponent& Pilot);
	/** The Character Detail tier (#4534) the budget, step-down distances and floors follow from the next tick on. */
	void SetCharacterDetail(EAcCharacterDetail Detail) { CharacterDetail = Detail; }
	EAcCharacterDetail GetCharacterDetail() const { return CharacterDetail; }

private:
	struct FTracked
	{
		TWeakObjectPtr<USkinnedMeshComponent> Component;
		/** The remastered creature it draws, null for a presented player or NPC. */
		TWeakObjectPtr<UAcCreaturePilotComponent> Pilot;
		/** The level it was given last, INDEX_NONE before the first. */
		int32 Level = INDEX_NONE;
		bool bSeen = false;
	};
	/** Hand every tracked character back to the engine's own pick and forget it. */
	void Release();
	FTracked& Track(USkinnedMeshComponent& Component, UAcCreaturePilotComponent* Pilot);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcCharacterPresentationDomain> Characters = nullptr;
	TArray<TWeakObjectPtr<UAcCreaturePilotComponent>> Pilots;
	TArray<FTracked> Tracked;
	EAcCharacterDetail CharacterDetail = EAcCharacterDetail::High;
};
