#include "AcCanyonRelief.h"
#include "GameFramework/Actor.h"

int32 AcCanyonRelief::Vertex(FProcMeshSection& Section, const FVector& Meters, const FLinearColor& Color)
{
	FProcMeshVertex& Result = Section.ProcVertexBuffer.AddDefaulted_GetRef();
	Result.Position = Meters * 100.0;
	Result.UV0 = FVector2D(Meters.X, Meters.Y);
	Result.Color = Color.ToFColor(false);
	Result.Normal = FVector::ZeroVector;
	Section.SectionLocalBox += Result.Position;
	return Section.ProcVertexBuffer.Num() - 1;
}

void AcCanyonRelief::Triangle(FProcMeshSection& Section, int32 A, int32 B, int32 C)
{
	TArray<FProcMeshVertex>& Vertices = Section.ProcVertexBuffer;
	const FVector Normal = FVector::CrossProduct(Vertices[C].Position - Vertices[A].Position,
		Vertices[B].Position - Vertices[A].Position);
	if (!Normal.IsNearlyZero())
	{
		Section.ProcIndexBuffer.Append({uint32(A), uint32(B), uint32(C)});
		for (int32 Index : {A, B, C})
		{
			Vertices[Index].Normal += Normal;
		}
	}
}

void FAcCanyonRelief::Build(uint32 Word, const FAcCanyonGround& Ground, const FAcCanyonTile& Source, const FAcCanyonTile& BorderFields)
{
	AcCanyonRelief::BuildPlates(Ground, Source.Plates, Plates);
	AcCanyonRelief::BuildCliffs(Word, Ground, BorderFields, Cliffs);
	for (FProcMeshSection* Section : {&Plates, &Cliffs})
	{
		for (FProcMeshVertex& Vertex : Section->ProcVertexBuffer)
		{
			Vertex.Normal = Vertex.Normal.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
			const FVector Tangent = FVector::VectorPlaneProject(FVector::ForwardVector, Vertex.Normal).GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);
			Vertex.Tangent = FProcMeshTangent(Tangent, false);
		}
	}
}

void FAcCanyonRelief::Attach(AActor& Actor, UMaterialInterface& PlateMaterial, UMaterialInterface& CliffMaterial) const
{
	UProceduralMeshComponent* Surface = NewObject<UProceduralMeshComponent>(&Actor);
	Surface->SetupAttachment(Actor.GetRootComponent());
	Surface->SetMobility(EComponentMobility::Static);
	Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Surface->SetGenerateOverlapEvents(false);
	Surface->SetCanEverAffectNavigation(false);
	Surface->bVisibleInRayTracing = false;
	if (!Plates.ProcIndexBuffer.IsEmpty())
	{
		Surface->SetProcMeshSection(0, Plates);
		Surface->SetMaterial(0, &PlateMaterial);
	}
	if (!Cliffs.ProcIndexBuffer.IsEmpty())
	{
		Surface->SetProcMeshSection(1, Cliffs);
		Surface->SetMaterial(1, &CliffMaterial);
	}
	Actor.AddInstanceComponent(Surface);
	Surface->RegisterComponent();
}
