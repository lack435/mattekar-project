#pragma once

#include "Components/ActorComponent.h"
#include "AcPresentationFrame.h"
#include "AcCreaturePilotOwnedParts.h"
#include "AcCreaturePilotPayloadLoads.h"
#include "AcCreaturePilotRegistration.h"
#include "AcCreatureCoveredBodies.h"
#include "Misc/SecureHash.h"
#include "AcCreaturePilotSetComponent.generated.h"

class UAcCharacterPresentationDomain;
class UAcCreaturePilotComponent;
class UAcObjectMirror;
class UAcPresentationFrameDomain;
class USkeletalMesh;
class USkeletalMeshComponent;
struct FAcCreaturePilotShared;

/**
 * Setup/template mapping, including the template's corpses by appearance; active only in Remastered. A registration's
 * payload loads when a creature it draws first appears and is let go once none has for ReleaseSeconds (#4776).
 */
UCLASS(Transient)
class UAcCreaturePilotSetComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	/** How long a registration keeps its payload after the last creature it draws has gone. */
	static constexpr double ReleaseSeconds = 60.0;
	UAcCreaturePilotSetComponent();
	bool Initialize(uint32 SourceId, const FString& Directory, FString& OutError);
	/** A registration of Directory's payload, which Loads loads on first sight and may share with other rows naming it. */
	bool InitializeSetup(uint32 SetupId, const FString& Directory, const TSharedRef<FAcCreaturePilotPayloadLoads>& Loads,
		FString& OutError, uint32 ClassId = 0, const FSHAHash* CorpseAppearance = nullptr, TOptional<float> CorpseScale = {},
		const TArray<FAcCreaturePilotException>& Exceptions = {});
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	void Serialize(FArchive& Archive) override;
	/** ObjectAppearance is the object's own client appearance when it is a known corpse. */
	static bool Matches(const AcObject& Object, uint32 SetupId, uint32 PlayerId, uint32 ClassId = 0,
		const FSHAHash* CorpseAppearance = nullptr, const FSHAHash* ObjectAppearance = nullptr,
		TOptional<float> CorpseScale = {});
	/** True when an exception row owns the object, or it is a corpse whose identity is not known yet. */
	static bool IsExcluded(const AcObject& Object, const TArray<FAcCreaturePilotException>& Exceptions,
		const FSHAHash* ObjectAppearance);
	/** The authored body with what WornParts' garments and pieces cover cut away (AcWornGarments::CoverBody; BoneParts
	 *  maps the body's bones to Local parts), built once per set of parts; the authored mesh when nothing is worn or the
	 *  cut fails to build. Null with bOutNothingLeft when the worn layers cover the whole body. */
	USkeletalMesh* FindCoveredMesh(uint64 WornParts, TConstArrayView<int32> BoneParts, bool& bOutNothingLeft);
private:
	friend class FAcCreaturePilotRebindTest;
	struct FInstance
	{
		TWeakObjectPtr<UAcCreaturePilotComponent> Pilot;
		TWeakObjectPtr<USkeletalMeshComponent> RejectedDriver;
		TWeakObjectPtr<USkeletalMesh> RejectedMesh;
		FVector RejectedScale = FVector::ZeroVector;
		bool bRejectedTransient = false;
		bool NeedsRebind(const USkeletalMeshComponent* Driver) const;
		void RecordRejection(USkeletalMeshComponent& Driver);
	};
	void ClearInstances();
	bool MatchesTarget(const AcObject& Object, uint32 PlayerId) const;
	/** Whether the object's clothing lets the authored body draw over Driver (ADR 0056 section 4). */
	bool AllowsWornClothing(uint32 ObjectId, const USkeletalMeshComponent* Driver) const;
	TMap<uint32,FInstance> Instances;
	TWeakObjectPtr<UAcObjectMirror> Mirror;
	TWeakObjectPtr<UAcPresentationFrameDomain> Presentation;
	TWeakObjectPtr<UAcCharacterPresentationDomain> Characters;
	FPresentationSourceEpochV1 SourceEpoch;
	uint32 TargetSetupId = 0;
	uint32 TargetClassId = 0;
	TOptional<FSHAHash> TargetCorpseAppearance;
	TOptional<float> TargetCorpseScale;
	TArray<FAcCreaturePilotException> TargetExceptions;
	/** Binds a registered pilot for ObjectId to Driver; on failure the pilot is destroyed and null returned. */
	UAcCreaturePilotComponent* CreatePilot(USkeletalMeshComponent& Driver, uint32 ObjectId, FString& OutError);
	/** True once a registration's payload is loaded at some tier; false while it loads, or for good when both failed. */
	bool EnsurePayload();
	/** Holds the payload at the tier its creatures want (ADR 0057): notes when one is prominent enough for its finer
	 *  levels, and once the wanted tier's load is ready swaps every pilot onto it in place. */
	void UpdateResidency(double NowSeconds);
	/** What every pilot of the current load shares. */
	FAcCreaturePilotShared SharedLoad() const;
	/** Lets the payload go: its mesh and maps are freed once no other registration holds them. */
	void ReleasePayload();
	TSharedPtr<const FAcCreaturePilotAuthored> Authored;
	/** A registration's payload, loaded on first sight through the loader every registration shares. */
	FString PayloadDirectory;
	TSharedPtr<FAcCreaturePilotPayloadLoads> PayloadLoads;
	/** The retail part swaps the payload models itself (parts.json); a look swapping only these stays on it. Read
	 *  with the registration, not the payload: whether a creature draws Remastered decides whether it loads. */
	FAcCreaturePilotOwnedParts OwnedParts;
	bool bPayloadFailed = false;
	/** A tier whose load failed is not asked for again; the other one stands in. */
	bool bFarFailed = false;
	bool bNearFailed = false;
	/** FPlatformTime::Seconds when a creature this registration draws was last in the frame. */
	double LastNeededSeconds = 0.0;
	UPROPERTY(Transient)
	TObjectPtr<USkeletalMesh> AuthoredMesh = nullptr;
	UPROPERTY(Transient)
	FAcCreatureCoveredBodies CoveredBodies;
};
