#pragma once

#include "AcRuntimeSkeletalMesh.h"
#include "AcCreaturePilotSeams.h"
#include "Containers/Set.h"
#include "UObject/ObjectPtr.h"
#include "AcCreatureCoveredBodies.generated.h"

class USkeletalMesh;

/** An authored body cut under sets of worn parts (ADR 0056 section 4), built once per set and shared by every pilot
 *  of its owner: a registration, or a single audition. */
USTRUCT()
struct FAcCreatureCoveredBodies
{
	GENERATED_BODY()

	/** Body (BodyMesh built from it, read from Directory) with what WornParts' garments and pieces cover cut away
	 *  (AcWornGarments::CoverBody, at every level of detail; BoneParts maps the body's bones to Local parts); BodyMesh
	 *  when nothing is worn or the cut fails to build. Null with bOutNothingLeft when the worn layers cover the whole
	 *  body. */
	USkeletalMesh* Find(const FAcCreaturePilotSplit& Body, USkeletalMesh& BodyMesh, const FString& Directory,
		uint64 WornParts, TConstArrayView<int32> BoneParts, bool& bOutNothingLeft);
	void Reset();

private:
	UPROPERTY(Transient)
	TMap<uint64, TObjectPtr<USkeletalMesh>> Meshes;
	/** Sets of worn parts that cover the whole body. */
	TSet<uint64> WhollyCovered;
};
