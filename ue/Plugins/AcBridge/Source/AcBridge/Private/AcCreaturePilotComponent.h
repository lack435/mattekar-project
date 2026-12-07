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
#include "AcCreaturePilotFx.h"
#include "AcCreatureCoveredBodies.h"
#include "ReferenceSkeleton.h"
#include "AcCreaturePilotComponent.generated.h"

class USkeletalMeshComponent;
class USkeletalMesh;
class UMaterialInstanceDynamic;
class UTexture2D;
class UInstancedStaticMeshComponent;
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
	/** Whether it is prominent enough for its payload's finer levels (ADR 0057): past the coarsest level's threshold by
	 *  the hysteresis band (15% above it to go Near, 15% below it to leave), or not measured lately (the crowd LOD is off),
	 *  so it never stays coarse for want of a measure. */
	bool WantsNearPayload(bool bNearNow, double NowSeconds) const;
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
	/** Whether the accepted authored pose uses the current mirrored source bones. */
	bool HasPresentedSourcePose() const;
	bool HasFrozenReviewPose() const { return bReviewFrozen && !ReviewFrozenPose.IsEmpty(); }
	/** The payload's measured level-of-detail rule (#4527): what the crowd budget may draw this body at. */
	const FAcCharacterLodRule& GetLodRule() const { return LodRule; }

private:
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
	/** Calibrate the fit and keep what measuring a fitted pose's bounds needs. */
	bool InitializeFit(TConstArrayView<FAcRuntimeSkeletalBone> AuthoredBones, TConstArrayView<FTransform> LocalBind, FString& OutError,
		const FAcCreaturePilotLayout& Layout, const FAcCreaturePilotBoneMap* BoneMap, const FAcCreaturePilotSplit* Split,
		const FAcCreaturePilotShared& Shared);
	/** As above from a whole authored mesh, measured here (tests). */
	bool InitializeFit(const FAcRuntimeSkeletalMeshData& Mesh, TConstArrayView<FTransform> LocalBind, FString& OutError);
	bool ApplyPose(const TArray<FTransform>& Pose);
	/** Whether this frame re-solves the pose: a creature small on screen (character level 2 or coarser, AcCharacterLod)
	 *  or not drawn lately keeps its last pose for a frame or three, as UE's own update-rate optimisation does; one
	 *  under review, waiting for a pose or newly changed always solves. ac.CreaturePilot.PoseRate 0 solves every frame. */
	bool IsPoseDue() const;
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
	UPROPERTY(Transient)
	TArray<TObjectPtr<UNiagaraComponent>> FlareComponents;
	bool bFxLoaded = false;
	TOptional<FAcCreaturePilotFx> Fx;
	/** Each drool point's bone and its place in that bone's space. */
	TArray<TPair<FName,FVector>> DroolAnchors;
	FAcCreatureDroolSim DroolSim;
	bool bDroolLive = false;
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> DroolMesh = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialParameterCollection> WeatherCollection = nullptr;
};
