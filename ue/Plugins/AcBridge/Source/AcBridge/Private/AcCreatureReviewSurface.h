#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"

class USkinnedMeshComponent;
class USkinnedAsset;

/** A disposable point on the displayed independent mesh; never part of authored edits. */
struct FAcCreatureReviewSurfacePoint
{
	TWeakObjectPtr<USkinnedAsset> Mesh;
	int32 Triangle = INDEX_NONE;
	FIntVector Vertices = FIntVector::ZeroValue;
	FVector Barycentric = FVector::ZeroVector;
	FVector2D UV = FVector2D::ZeroVector;
};

bool AcPickCreatureReviewSurface(USkinnedMeshComponent& Component, const FVector& RayOrigin,
	const FVector& RayDirection, FAcCreatureReviewSurfacePoint& OutPoint);
bool AcCreatureReviewSurfacePosition(USkinnedMeshComponent& Component,
	const FAcCreatureReviewSurfacePoint& Point, FVector& OutWorldPosition);
