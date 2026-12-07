#pragma once

#include "Components/ActorComponent.h"
#include "AcWeaponElement.h"
#include "Math/Color.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcStaticWeaponElementComponent.generated.h"

class UAcStaticParticleComponent;
class UMaterialInstanceDynamic;
class UNiagaraComponent;

/**
 * A weapon's Remastered element effect on a static placement of its Setup (#4566): the flaming arrows and fire staffs
 * dungeons lay out burn as the fire ammo and fire weapons a player carries do, not in retail's sprites. A static
 * already draws its item's Remastered model (#4291); this draws the element the weapon element table gives the Setup's
 * own emitters (FAcWeaponElementTable), placed on the blade as Item Studio places it with no client object: hooks from
 * the Setup's DefaultScript, the Classic mesh (or the drawn payload's) in the Setup's frame. Under Remastered Effects
 * the effect burns while the program's cell is drawn, and the claimed retail emitters give way, still simulating.
 */
UCLASS(Transient)
class UAcStaticWeaponElementComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcStaticWeaponElementComponent();
	/** Called for every static particle program; attaches only where the table claims one of its Setup's emitters. */
	static void Attach(UAcStaticParticleComponent& Program, uint32 SetupId);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	friend class FAcStaticWeaponElementTest;
	bool LoadPresentation();
	bool Place();
	void SetPresenting(bool bPresenting);
	void HandBackEmitters();
	FAcPresentationAssetLoad PresentationLoad;
	UPROPERTY(Transient) TObjectPtr<UAcStaticParticleComponent> Source = nullptr;
	UPROPERTY(Transient) TObjectPtr<UNiagaraComponent> Effect = nullptr;
	UPROPERTY(Transient) TObjectPtr<UNiagaraComponent> WorldEffect = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Overlay = nullptr;
	/** The Setup's hooks for the element, in its own frame (cm, UE axes). */
	TArray<FVector> HooksCm;
	/** The retail emitters the element takes over. */
	TArray<uint32> ClaimedEmitters;
	/** The payload the blade was solved on (empty for the Classic mesh). */
	FString PlacedPayload;
	TArray<FVector4f> OverlayHooks;
	TArray<FVector4f> OverlayProfile;
	FLinearColor Tint = FLinearColor::Transparent;
	float Strength = 0.f;
	float BladeLengthCm = 0.f;
	float Roundness = 0.f;
	EAcWeaponElement Element = EAcWeaponElement::None;
	bool bLoadAttempted = false;
	bool bReady = false;
	bool bPlaced = false;
	bool bPresenting = false;
};
