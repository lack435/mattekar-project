#pragma once

#include "AcBiomeDressingArtifact.h"
#include "AcWorldStreamerTypes.h"
#include "MattekarPlayerSettings.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Color.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "AcBiomeMotionResolver.generated.h"

class FAcBiomeDeformationFieldV1;
class FAcBiomeRestingPressV1;
class UAcWorldStreamer;
class UMaterialParameterCollection;
class UStaticMesh;
class UWorld;
struct FAcBiomeSpeciesBinding;

/**
 * Owned biome-motion output path for UAcBiomeDressingDomain. It translates committed
 * biome-dressing state into renderer drivers: the certified motion-mesh set derived from the
 * artifact, the WorldStreamer-owned original-motion bindings (ADR 0030 authored motion), and the
 * BiomeMotion material parameter collection fed from the bounded deformation field. It owns no
 * mesh instances, committed blocks, or residency state; every input is supplied by the domain.
 */
UCLASS()
class UAcBiomeMotionResolver final : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Rebuilds the certified motion-mesh set (mesh -> strongest non-rigid response class) from the
	 * committed artifact and species bindings, and invalidates the current original-motion binding
	 * revision so the next refresh republishes.
	 */
	void RebuildCertifiedMotionMeshes(
		const FAcBiomeDressingArtifact* Artifact,
		const TArray<FAcBiomeSpeciesBinding>& SpeciesBindings);

	/** Clears the certified motion-mesh set and resets the binding revision. */
	void ResetCertifiedMotion();

	/**
	 * Resets only the binding revision, so the next refresh republishes, and keeps the certified
	 * set: for a teardown that retains the artifact and bindings the set was derived from.
	 */
	void InvalidateOriginalMotionBindings() { OriginalMotionBindingsRevision = 0; }

	int32 GetCertifiedMotionMeshCount() const { return CertifiedMotionMeshes.Num(); }

	/**
	 * Republishes original-motion bindings to the streamer when its lifetime revision advanced,
	 * scaling strength/archetype by the certified response class. A no-op when quality is Off.
	 */
	void RefreshOriginalMotionBindings(
		UAcWorldStreamer* Streamer,
		const FAcBiomeDressingArtifact* Artifact,
		EAcBiomeDressingQuality Quality);

	/** Zeroes and drops every active original-motion binding held on the streamer. */
	void ReleaseOriginalMotionBindings(UAcWorldStreamer* Streamer);

	/**
	 * Pushes wind and bounded contact stamps from the deformation field, and the presses nearest the
	 * view (#2827, #2833), into the BiomeMotion MPC. Without bContactStamps the contact slots stay
	 * inert: the characters' parting presses (#2833) take their place.
	 */
	void WriteBiomeMotionDrivers(
		UWorld* World,
		UMaterialParameterCollection* MotionMPC,
		const FAcBiomeDeformationFieldV1& DeformationField,
		const FAcBiomeRestingPressV1& RestingPress,
		const FVector& ViewAbsoluteCm,
		bool bContactStamps, const class UAcWinterFootprints* WinterFootprints,
		const class UAcSpellGroundDomain* SpellGround = nullptr);

	bool HasActiveOriginalMotionBindings() const { return !ActiveOriginalMotionBindings.IsEmpty(); }

private:
	TMap<TObjectPtr<UStaticMesh>, EAcBiomeResponseClass> CertifiedMotionMeshes;
	TArray<FBiomeOriginalMotionBindingV1> ActiveOriginalMotionBindings;
	uint64 OriginalMotionBindingsRevision = 0;
	/** The bounded slots as WriteBiomeMotionDrivers last wrote them, in its order, and the world's collection they went to. */
	struct FDriverValue
	{
		FName Key;
		FLinearColor Value{ForceInit};
	};
	TArray<FDriverValue> DriverValues;
	TWeakObjectPtr<class UMaterialParameterCollectionInstance> DriverInstance;
};
