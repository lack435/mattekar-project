#pragma once

#include "AcCanyonGround.h"
#include "ProceduralMeshComponent.h"

class FAcCanyonRelief final
{
public:
	void Build(uint32 Word, const FAcCanyonGround& Ground, const FAcCanyonTile& Source, const FAcCanyonTile& BorderFields);
	void Attach(AActor& Actor, UMaterialInterface& PlateMaterial, UMaterialInterface& CliffMaterial) const;
	bool IsEmpty() const { return Plates.ProcIndexBuffer.IsEmpty() && Cliffs.ProcIndexBuffer.IsEmpty(); }

private:
	FProcMeshSection Plates;
	FProcMeshSection Cliffs;
};

namespace AcCanyonRelief
{
	void BuildPlates(const FAcCanyonGround& Ground, const TArray<FAcCanyonPlate>& Plates, FProcMeshSection& OutSection);
	void BuildCliffs(uint32 Word, const FAcCanyonGround& Ground, const FAcCanyonTile& BorderFields, FProcMeshSection& OutSection);
	int32 Vertex(FProcMeshSection& Section, const FVector& Meters, const FLinearColor& Color);
	void Triangle(FProcMeshSection& Section, int32 A, int32 B, int32 C);
}
