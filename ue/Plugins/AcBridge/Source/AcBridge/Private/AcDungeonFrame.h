#pragma once

#include "AcDungeonRecipe.h"
#include "Components/ActorComponent.h"
#include "Templates/Function.h"
#include "AcDungeonFrame.generated.h"

class UMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;
namespace AcDungeonFeatures { struct FOpening; struct FShapeFeatures; }

/** A fitted shell supplies its timber to placed supports, including those streamed before the fit. */
UCLASS(Transient)
class UAcDungeonFrameFinish final : public UActorComponent
{
	GENERATED_BODY()

public:
	static void Install(UMeshComponent& Shell, UMaterialInterface& Material, UStaticMesh* PassageMember, UStaticMesh* DoorFrame);
	static void BindSupport(const UMeshComponent& Shell, UMeshComponent& Support, uint32 ModelId);
	static UMaterialInterface* Find(const UMeshComponent& Shell);

private:
	static UAcDungeonFrameFinish& ForShell(const UMeshComponent& Shell);
	void DressSupport(UMeshComponent& Support, uint32 ModelId) const;

	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> Finish = nullptr;
	UPROPERTY(Transient) TObjectPtr<UStaticMesh> Crossbeam = nullptr;
	UPROPERTY(Transient) TObjectPtr<UStaticMesh> Surround = nullptr;
	TMap<TWeakObjectPtr<UMeshComponent>, uint32> PendingSupports;
};

namespace AcDungeonFrame
{
	bool IsTimber(uint32 ModelId);
	const FAcDungeonRecipeKit* FindKit(const TArray<FAcDungeonRecipeKit>& Kits, const FAcEnvCell& Cell);
	bool MatchesStack(const FAcDungeonRecipeKit& Kit, const FAcEnvCell& Cell,
		TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
	double LintelDepth(const FAcEnvCell& Cell, const AcDungeonFeatures::FOpening& Door, double FullDepth);
	/** How far a doorway lintel may project inward without intersecting a retail wall mount or tall hanging (#10303). */
	double DoorwayLintelDepth(const FAcEnvCell& Cell, const FVector& Middle, const FVector& Along,
		const FVector& Inward, double HalfSpan, double HeadZ, double FullDepth);
	TArray<FTransform> PassageCorners(const FAcDungeonRecipeKit& Kit, const FAcEnvCell& Cell,
		const AcDungeonFeatures::FShapeFeatures& Shape, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
	void Attach(const FAcDungeonRecipeKit& Kit, UStaticMeshComponent& Shell, const FAcEnvCell& Cell, uint32 FullCellId,
		const TMap<FName, int32>& Slots, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
}
