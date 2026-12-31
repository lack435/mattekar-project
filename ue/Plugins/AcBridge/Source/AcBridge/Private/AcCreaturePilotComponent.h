#pragma once

#include "Components/PoseableMeshComponent.h"
#include "AcCreaturePilotBoneMap.h"
#include "AcCreaturePilotFit.h"
#include "AcCreaturePilotSeams.h"
#include "AcRuntimeSkeletalMesh.h"
#include "AcCreaturePilotGrip.h"
#include "AcPresentationFrame.h"
#include "AcCreatureReviewPlayback.h"
#include "AcCreatureVariantTint.h"
#include "AcCreaturePilotFaces.h"
#include "AcCreatureDrool.h"
#include "AcCreatureBindings.h"
#include "AcCreatureWaterBasin.h"
#include "AcCreatureWaterPose.h"
#include "Templates/UniquePtr.h"
#include "AcCreaturePilotFx.h"
#include "AcCreatureCoveredBodies.h"
#include "ReferenceSkeleton.h"
#include "AcCreaturePilotComponent.generated.h"

class USkeletalMeshComponent;
class USkeletalMesh;
class UMaterialInstanceDynamic;
class UTexture2D;
class UInstancedStaticMeshComponent;
class UProceduralMeshComponent;
class UDecalComponent;
class UNiagaraComponent;
class UMaterialParameterCollection;
class UAcObjectMirror;
class UAcPresentationFrameDomain;
class UAcCharacterPresentationDomain;
class UAcCreaturePilotSetComponent;
struct FAcCreaturePilotAuthored;
struct FAcCreaturePilotMarkingsCache;

/**
 * What every pilot of one payload load shares rather than builds again (each binding copied and walked the authored
 * body's tens of thousands of vertices, a crowd's streaming hitch). Empty: the pilot builds its own.
 */
struct FAcCreaturePilotShared
{
	/** What the fit reads from the authored surface, held by the load (ADR 0057). */
	TSharedPtr<const FAcCreaturePilotSurface> Surface;
	/** The drawn body (the seam split's Render), held by the load: the markings' correspondence is built from it. */
	TSharedPtr<const FAcRuntimeSkeletalMeshData> Render;
	/** The drawn mesh's per-bone vertex boxes (FAcRuntimeSkeletalMesh::MakeBoundsBasis of the seam split's Render). */
	const FAcRuntimeSkeletalBoundsBasis* BoundsBasis = nullptr;
	/** The markings built from Render, held by the load (FAcCreaturePilotAuthored::Markings). */
	TSharedPtr<FAcCreaturePilotMarkingsCache> Markings;
	/** The load is Far (ADR 0057): its body is the payload's coarsest level. */
	bool bFar = false;
};

/** Disposable single-instance fit test. No retail pose may become a package export. */
UCLASS(Transient)
class UAcCreaturePilotComponent final : public UPoseableMeshComponent
{
	GENERATED_BODY()
public:
	UAcCreaturePilotComponent();
	bool InitializePilot(USkeletalMeshComponent& SourceComponent, uint32 ObjectId, const FString& Directory, FString& OutError);
	/** BoneMap selects rigid binding for a non-humanoid creature; null binds a 17-part humanoid. Split is the seam split
	 *  AuthoredMesh was built from (null: AuthoredMesh is the authored mesh itself, whose parts never open apart).
	 *  AuthoredBones is the authored skeleton; Shared must hold its measured surface. */
	bool InitializePilot(USkeletalMeshComponent& SourceComponent, uint32 ObjectId,
		TConstArrayView<FAcRuntimeSkeletalBone> AuthoredBones, const FAcCreaturePilotGrips& Grips, USkeletalMesh* AuthoredMesh,
		FString& OutError, const FAcCreaturePilotFitSettings& AuthoredFit, const FAcCreaturePilotBoneMap* BoneMap,
		const FAcCreaturePilotSplit* Split, const FAcCreaturePilotShared& Shared);
	/** As above from a whole authored mesh: its surface is measured here, and it is the drawn body without a Split. */
	bool InitializePilot(USkeletalMeshComponent& SourceComponent, uint32 ObjectId,
		const FAcRuntimeSkeletalMeshData& Mesh, const FAcCreaturePilotGrips& Grips, USkeletalMesh* AuthoredMesh,
		FString& OutError, const FAcCreaturePilotFitSettings& AuthoredFit = {}, const FAcCreaturePilotBoneMap* BoneMap = nullptr,
		const FAcCreaturePilotSplit* Split = nullptr, const FAcCreaturePilotShared& Shared = {});
	/** Loads a payload directory's mesh/materials and optional authored grip/fit constants and bone map. The returned mesh
	 *  is built from OutAuthored.Split, its seam split (#4491). */
	static USkeletalMesh* LoadAuthored(const FString& Directory, FAcCreaturePilotAuthored& OutAuthored, FString& OutError);
	void Serialize(FArchive& Archive) override;
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	bool HasFailed() const { return bFailed; }
	/** The crowd LOD domain's measure of this creature (AcCharacterLodDomain): its screen size and the size below which it
	 *  draws its payload's coarsest level, at NowSeconds (FPlatformTime::Seconds). */
	void NoteDetailScreenSize(double ScreenSize, double CoarsestBelow, double NowSeconds);
	/** The crowd LOD domain's comfort level for this creature's screen size, which its pose rate follows: a payload with
	 *  fewer levels than the comfort table still poses at the rate of its distance (#10480). */
	void NotePoseLevel(int32 Level) { PoseLevel = Level; }
	/** Whether it is prominent enough for its payload's finer levels (ADR 0057): past the coarsest level's threshold by
	 *  the hysteresis band (15% above it to go Near, 15% below it to leave), or not measured lately (the crowd LOD is off),
	 *  so it never stays coarse for want of a measure. */
	bool WantsNearPayload(bool bNearNow, double NowSeconds) const;
	/** Hold its payload Near until UntilSeconds (FPlatformTime::Seconds), whatever its size on screen: a review capture
	 *  frames it closer than play does (#10272). */
	void HoldNearPayload(double UntilSeconds) { NearHeldUntilSeconds = UntilSeconds; }
	double GetNearPayloadHeldUntil() const { return NearHeldUntilSeconds; }
	/** Whether it draws its payload's Far load now: only the coarsest level, with small maps (ADR 0057). */
	bool IsFarPayload() const { return bFarPayload; }
	/** Its last measured screen size (0 when not drawn lately or never measured): how its payload ranks for the Near
	 *  budget (ADR 0057 phase 3). */
	double GetDetailScreenSize() const { return DetailScreenSize; }
	/** Draw Mesh, its payload loaded at another tier and built from Split, Shared being that load's (ADR 0057): the fit,
	 *  pose, tint, face, markings and worn layers carry over, and what was built from the drawn level is built again. */
	void SwapPayload(USkeletalMesh& Mesh, const FAcCreaturePilotSplit& Split, const FAcCreaturePilotShared& Shared);
	/** The authored mesh's per-bone vertex boxes once fitted: the pose drawn now, unlike the mesh's grow-only bounds. */
	const FAcRuntimeSkeletalBoundsBasis* GetBoundsBasis() const
	{
		return BoundsBasis.BoneBoxes.IsEmpty() ? nullptr : &BoundsBasis;
	}
	/**
	 * The pilot currently drawn in place of ObjectId's mirrored source, if any. A pilot lives on
	 * its own transient host actor (an ac.CreaturePilot audition or a persistent registration),
	 * so a view of the mirrored actor alone misses it (#3180).
	 */
	static UAcCreaturePilotComponent* FindPresenting(const UWorld& World, uint32 ObjectId);
	/** Every pilot FindPresenting would find in World, by object: one walk for a caller that asks about many. */
	static void GetPresenting(const UWorld& World, TMap<uint32, const UAcCreaturePilotComponent*>& OutByObject);
	/** Whether the accepted authored pose uses the current mirrored source bones. */
	bool HasPresentedSourcePose() const;
	bool HasFrozenReviewPose() const { return bReviewFrozen && !ReviewFrozenPose.IsEmpty(); }
	/** The payload's measured level-of-detail rule (#4527): what the crowd budget may draw this body at. */
	const FAcCharacterLodRule& GetLodRule() const { return LodRule; }
	/** Payload directory leaf name (e.g. "golem-diamond"), empty when not loaded from a named payload directory. */
	FString GetPayloadName() const;
	/** Feed the active water crests to this creature's Niagara aura. */
	void BindWaterAuraComponent(UNiagaraComponent& Component);

private:
	/** Drawn in World in place of its source: AdoptDriver shows the pilot only then. */
	bool IsPresentingIn(const UWorld& World) const;
	friend class FAcCreatureReviewSession;
	friend class UAcCreaturePilotSetComponent;
	FString AuthoredDirectory;
	friend class FAcCreatureReviewEditsTest;
	friend class FAcCreatureReviewPlaybackTest;
	friend class FAcCreatureReviewRebindTest;
	friend class FAcCreatureReviewFacingTest;
	friend class FAcCreaturePilotSourceSwapTest;
	friend class FAcCreaturePilotHostSwapTest;
	friend class FAcCreaturePilotPresentingTest;
	friend class FAcCreaturePilotFitTest;
	friend class FAcCreaturePilotRebindTest;
	friend class FAcCreaturePilotAttachmentTest;
	friend class FAcCreaturePilotAttachmentLifecycleTest;
	friend class FAcCreaturePilotTierSwapReleaseTest;
	friend class FAcCharacterLodPoseRateTest;
	/** Calibrate the fit and keep what measuring a fitted pose's bounds needs. */
	bool InitializeFit(TConstArrayView<FAcRuntimeSkeletalBone> AuthoredBones, TConstArrayView<FTransform> LocalBind, FString& OutError,
		const FAcCreaturePilotLayout& Layout, const FAcCreaturePilotBoneMap* BoneMap, const FAcCreaturePilotSplit* Split,
		const FAcCreaturePilotShared& Shared);
	/** As above from a whole authored mesh, measured here (tests). */
	bool InitializeFit(const FAcRuntimeSkeletalMeshData& Mesh, TConstArrayView<FTransform> LocalBind, FString& OutError);
	bool ApplyPose(const TArray<FTransform>& Pose);
	/** Whether this frame re-solves the pose: a creature small on screen (comfort level 3, AcCharacterLod::PoseInterval)
	 *  or not drawn lately keeps its last pose for a frame or three, as UE's own update-rate optimisation does; one
	 *  under review, waiting for a pose or newly changed always solves. ac.CreaturePilot.PoseRate 0 solves every frame. */
	bool IsPoseDue() const;
	/** The level its pose rate goes by: by its size on screen, not by how many levels its payload has (#10480).
	 *  INDEX_NONE while the crowd budget does not place it. */
	int32 GetPoseLevel() const;
	/** #7283: log the feet of the drawn body and its driving retail rig (ac.CreaturePilot.FootProbe). */
	void LogFootProbe(const USkeletalMeshComponent& Driver) const;
	/**
	 * Re-seat the client's wielded children of the target on the fitted independent hands
	 * (issue #1504) through the mirror's presentation transform override, and release any
	 * child this frame no longer attaches. Children on non-hand parts are left to the client, as
	 * are those in a hand SeatsHand refuses.
	 */
	void SeatAttachments(const FAcCoherentPresentationFrameV1& Frame);
	/** Whether what hand Side (0 left, 1 right) holds rides the fitted hand: always on a humanoid; on a rigid creature
	 *  only where its grips.json names that hand, so until then the item keeps the client's placement on the retail
	 *  hand part, as it did before rigid hands were seated. */
	bool SeatsHand(int32 Side) const { return !Fit.IsRigid() || (Side >= 0 && Side < 2 && Grips.bHandAuthored[Side]); }
	/** Hand every seated child back to normal mirroring. */
	void ReleaseAttachments();
	void HoldPose(const FString& Error);
	/**
	 * Remastered garments and pieces on the driver's Restored outfit (ADR 0056 section 4) stay drawn by the driver over
	 * this body: the driver keeps only their material slots, and this body draws without what they cover (its set
	 * component's covered mesh). Otherwise the driver is hidden whole, as before.
	 */
	void PresentWornLayers(USkeletalMeshComponent& Driver);
	/** Show every driver section again after PresentWornLayers hid some. */
	void ShowDriverSections(USkeletalMeshComponent& Driver);
	bool HasCurrentTarget(const FAcCoherentPresentationFrameV1& Frame) const;
	bool AdoptDriver(USkeletalMeshComponent* Driver, FString& OutError);
	bool RefreshSourceBinding(USkeletalMeshComponent& Driver, FString& OutError);
	void RestoreSource();
	void Fail(const FString& Error);
	TWeakObjectPtr<USkeletalMeshComponent> Source;
	TWeakObjectPtr<USkeletalMesh> SourceMesh;
	TWeakObjectPtr<UAcObjectMirror> Mirror;
	TWeakObjectPtr<UAcPresentationFrameDomain> Presentation;
	TWeakObjectPtr<UAcCharacterPresentationDomain> CharacterPresentation;
	/** The registration drawing this pilot, which shares covered bodies between its pilots; unset for an audition. */
	TWeakObjectPtr<UAcCreaturePilotSetComponent> SetOwner;
	/** An audition's own authored body (its data and mesh) and the bodies cut from it under worn layers. */
	TSharedPtr<const FAcCreaturePilotSplit> AuditionBody;
	UPROPERTY(Transient)
	TObjectPtr<USkeletalMesh> AuditionMesh = nullptr;
	UPROPERTY(Transient)
	FAcCreatureCoveredBodies AuditionBodies;
	/** The body to draw under WornParts (null with bOutNothingLeft when they cover it all): the registration's, or this
	 *  audition's own; null otherwise. */
	USkeletalMesh* FindCoveredBody(uint64 WornParts, bool& bOutNothingLeft);
	/** The worn parts the drawn body was cut for, and the driver mesh whose non-worn slots were hidden. */
	uint64 AppliedWornParts = 0;
	TWeakObjectPtr<USkeletalMesh> WornDriverMesh;
	bool bDriverSectionsHidden = false;
	/** The worn layers cover the whole body: it draws nothing, while still posing the hands that hold items. */
	bool bBodyWhollyCovered = false;
	/** The body draws see-through (fx.json translucency): it writes custom depth while drawn. */
	bool bSeeThroughBody = false;
	uint32 TargetObjectId = 0;
	uint32 TargetSetupId = 0;
	uint32 TargetClassId = 0;
	FPresentationSourceEpochV1 TargetSourceEpoch;
	FReferenceSkeleton SourceReference;
	FAcCreaturePilotFit Fit;
	/** The drawn mesh's per-bone vertex boxes; each fitted pose widens the mesh bounds (#2458). */
	FAcRuntimeSkeletalBoundsBasis BoundsBasis;
	/** The drawn mesh's seam ghosts (FAcCreaturePilotSplit::Ghosts) and the Local part of each of its bones. */
	TArray<FIntPoint> SeamGhosts;
	TArray<int32> RenderBoneParts;
	/** The drawn body's data, which the markings' correspondence is built from, and its first cap vertex
	 *  (FAcCreaturePilotSplit::CapStarts): triangles using a cap vertex are not authored surface. */
	TSharedPtr<const FAcRuntimeSkeletalMeshData> RenderData;
	int32 RenderCapStart = MAX_int32;
	/** Its payload's load is Far (ADR 0057). */
	bool bFarPayload = false;
	/** NoteDetailScreenSize's last measure. */
	double DetailScreenSize = 0.0;
	double DetailCoarsestBelow = 0.0;
	double DetailMeasuredSeconds = -1.0e9;
	/** NotePoseLevel's last level. */
	int32 PoseLevel = 0;
	/** HoldNearPayload's end. */
	double NearHeldUntilSeconds = 0.0;
	FAcCharacterLodRule LodRule;
	FAcCreaturePilotGrips Grips;
	TSet<uint32> SeatedChildren;
	TArray<int32> PartBones;
	TArray<FTransform> LastPose;
	/** The fitted component-space pose last drawn for LastPose; the review measures it (#4386). */
	TArray<FTransform> LastFitted;
	bool bSourceMainPass = true;
	bool bSourceDepthPass = true;
	bool bSourceShadow = true;
	bool bSourceRayTracing = true;
	bool bFailed = false;
	bool bWaitingForSource = false;
	bool bWaitingForPose = false;
	FAcCreaturePilotFitSettings FitSettings;
	/** The left hand holds a launcher this frame (the client's LeftHand wield location). */
	bool bLauncherInLeftHand = false;
	bool bReviewDirty = false;
	bool bReviewFrozen = false;
	bool bReviewRecording = false;
	FAcCreatureReviewPlayback ReviewPlayback;
	TArray<FAcObjectAttachmentV1> ReviewFrozenAttachments;
	TArray<FAcObjectAttachmentV1> ReviewLastAttachments;
	bool bReviewEquipmentChanged = false;
	TArray<FTransform> ReviewFrozenPose;
	FTransform ReviewFrozenWorld = FTransform::Identity;
	double SourceScale = 1;
	/** Follow the live retail variant's colour through the payload's optional palette.json (#3192). */
	void UpdateVariantTint();
	bool bPaletteLoaded = false;
	TOptional<FAcCreaturePilotPalette> Palette;
	/** The Local parts the payload models itself (parts.json): a tint range only they paint reads their live palette. */
	TArray<int32> OwnedPartIndices;
	/** Draw the face of the live look's clothing through the payload's optional faces.json: the faces.png tile that
	 *  stands for the texture the look draws on its face (AcCreaturePilotFaces.h), else the authored face. */
	void UpdateFace();
	bool bFacesLoaded = false;
	TOptional<FAcCreaturePilotFaces> Faces;
	/** The tile drawn (INDEX_NONE: the authored face) and whether one has been chosen since the material last changed. */
	int32 AppliedFaceTile = INDEX_NONE;
	bool bFaceResolved = false;
	/** This pilot's copy of the authored material, which carries its tint, markings and face. */
	UMaterialInstanceDynamic* FindOrCreateTintMaterial();
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> TintMaterial = nullptr;
	FLinearColor AppliedTints[FAcCreaturePilotPalette::RegionCount] =
		{FLinearColor::White,FLinearColor::White,FLinearColor::White,FLinearColor::White};
	/** Alpha is how far the eyes' tint reaches; 0 while no live look colours them. */
	FLinearColor AppliedEyeTint = FLinearColor(1.0f,1.0f,1.0f,0.0f);
	FLinearColor AppliedLiveClothColor = FLinearColor(0.0f,0.0f,0.0f,0.0f);
	/** The live colour measure (UAcCharacterPresentationDomain::GetRuntimeColorRevision) and tint switch the tints were
	 *  last worked out from: the measure moves only when the creature's composition does, so the tint is not redone
	 *  every frame. */
	uint32 AppliedColorRevision = 0;
	bool bAppliedVariantTint = false;
	/** Paint the live retail variant's markings (tattoos, limb wraps) over the authored skin through
	 *  palette.json's marks (#3240; AcCreaturePilotMarkings.cpp). */
	void UpdateMarkings();
	/** The paint signature the markings were last resolved for, and whether they were. */
	uint32 MarkingSignature = 0;
	bool bMarkingsResolved = false;
	float AppliedMarkingStrength = -1.0f;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> MarkingTexture = nullptr;
	/** The markings of the load it draws (FAcCreaturePilotShared::Markings), or its own when it has no shared load. */
	TSharedPtr<FAcCreaturePilotMarkingsCache> MarkingsCache;
	/** Push ac.CreatureEmissiveStrength onto the drawn material's emissive.png glow (its eyes). */
	void UpdateEmissiveStrength();
	/** The strength last pushed and the material it went to; a swapped-in material (a tint copy, or the
	 *  authored one restored after a review contrast material) is pushed again. */
	float AppliedEmissiveStrength = 1.0f;
	TWeakObjectPtr<UMaterialInstanceDynamic> EmissiveMaterial;
	/** Read fx.json once the authored mesh is set (its bones name the drool points and flares). */
	void LoadFx();
	/** Saliva hanging from fx.json's drool points while the pilot is drawn (AcCreaturePilotDrool.cpp). */
	void UpdateDrool(float DeltaTime);
	void DestroyDrool();
	/** fx.json's flares riding their bones while the pilot is drawn (AcCreaturePilotFlares.cpp). */
	void UpdateFlares();
	void DestroyFlares();
	/** fx-7 floating-construct bindings, orbiting pebbles and falling dust (AcCreaturePilotBindings.cpp). */
	void UpdateBindings(float DeltaTime);
	void UpdateCrystalBindings(float DeltaTime, const FAcCreaturePilotBindings& Config,
		TConstArrayView<FAcCreatureBindingsSim::FLinkPose> LinkPoses, UObject* Outer,
		double Scale, double GroundZCm, bool bAlive);
	void UpdateWaterBindings(float DeltaTime, const FAcCreaturePilotBindings& Config, UObject* Outer,
		double Scale, double GroundZCm, bool bAlive);
	void PushWaterAuraSources(double GroundZCm, bool bAlive);
	void DestroyBindings();
	UPROPERTY(Transient)
	TArray<TObjectPtr<UNiagaraComponent>> FlareComponents;
	bool bFxLoaded = false;
	TOptional<FAcCreaturePilotFx> Fx;
	/** Each drool point's bone, bone-local position and liquid style. */
	TArray<FAcCreaturePilotDroolPoint> DroolAnchors;
	FAcCreatureDroolSim DroolSim;
	bool bDroolLive = false;
	/** One instanced mesh per active drool style (indexed by EAcCreatureDroolStyle; null when unused). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> DroolMeshes;
	TArray<FAcCreaturePilotBindingLink> BindingLinks;
	TArray<FAcCreaturePilotDustPoint> BindingDustPoints;
	TArray<FAcWaterBasinPose> BindingWaterRims;
	TUniquePtr<FAcCreatureWaterPose> WaterPose;
	FAcCreatureBindingsSim BindingsSim;
	FAcCreatureWaterBasinSim WaterBasinSim;
	FAcWaterBasinMeshBuffers WaterBasinBuffers;
	int32 WaterBasinBuiltSignature = 0;
	bool bWaterBasinShadersRequested = false;
	TWeakObjectPtr<UNiagaraComponent> CachedWaterAura;
	bool bBindingsLive = false;
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> BindingWaterBasinMesh = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BindingWaterBasinMaterial = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> BindingFilamentMesh = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> BindingMoteMesh = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> BindingPebbleMesh = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> BindingDustMesh = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> BindingMagmaMesh = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UDecalComponent> BindingCausticDecal = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BindingFilamentMaterial = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BindingMoteMaterial = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BindingPebbleMaterial = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BindingDustMaterial = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BindingMagmaMaterial = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BindingCausticMaterial = nullptr;
	int32 MagmaBuiltStrandCount = 0;
	float CrystalMotionPhase = 0.0f;
	FVector CrystalLastLocation = FVector::ZeroVector;
	FVector CrystalPrevArmL = FVector::ZeroVector;
	FVector CrystalPrevArmR = FVector::ZeroVector;
	FVector CrystalPrevTorso = FVector::ZeroVector;
	FVector2D CrystalSmoothLegL = FVector2D::ZeroVector;
	FVector2D CrystalSmoothLegR = FVector2D::ZeroVector;
	FVector2D CrystalSmoothArmL = FVector2D::ZeroVector;
	FVector2D CrystalSmoothArmR = FVector2D::ZeroVector;
	FVector2D CrystalSmoothTorso = FVector2D::ZeroVector;
	float CrystalArmLEnergy = 0.0f;
	float CrystalArmREnergy = 0.0f;
	float CrystalTorsoEnergy = 0.0f;
	float CrystalArmLAngle = 0.7f;
	float CrystalArmRAngle = -0.7f;
	float CrystalTorsoAngle = 0.0f;
	bool bHasCrystalLastLocation = false;
	bool bHasCrystalSmoothState = false;
	bool bCausticShadersRequested = false;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialParameterCollection> WeatherCollection = nullptr;
};
