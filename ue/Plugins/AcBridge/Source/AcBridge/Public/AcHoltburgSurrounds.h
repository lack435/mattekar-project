#pragma once

#include "Engine/DataAsset.h"
#include "AcTavernPresentation.h"
#include "AcHoltburgSurrounds.generated.h"

class UStaticMesh;
class UStaticMeshComponent;

USTRUCT(BlueprintType)
struct FAcHoltburgSurround
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) FVector Center = FVector::ZeroVector;
	UPROPERTY(EditAnywhere) TObjectPtr<UStaticMesh> Mesh = nullptr;
	// Accepted building surfaces and dressing share this placement's lifetime.
	UPROPERTY(EditAnywhere) TArray<FAcTavernSurface> Surfaces;
	UPROPERTY(EditAnywhere) TArray<TObjectPtr<UStaticMesh>> Additions;
};

/** Original surrounds in prefab coordinates, shared by exact exterior identity. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcHoltburgSurrounds final : public UDataAsset
{
	GENERATED_BODY()
public:
	static constexpr uint32 MageExteriorId = 0x0100082E;
	static bool SupportsExterior(uint32 ModelId);
	static void Attach(UStaticMeshComponent& Source, uint32 ModelId);
	const TArray<FAcHoltburgSurround>& GetParts() const { return Parts; }
private:
	UPROPERTY(EditAnywhere) TArray<FAcHoltburgSurround> Parts;
};
