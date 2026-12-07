#include "AcOlthoiMembraneMotion.h"

#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

FAcMembraneRelease::FAcMembraneRelease(float Threshold)
	: ReleaseThreshold(Threshold)
{
}

void FAcMembraneRelease::Reset()
{
	PreviousOpening = 0.0f;
	OpeningSpeed = 0.0f;
	bInitialized = false;
	Sample = FAcMembraneReleaseSample{};
}

FAcMembraneReleaseSample FAcMembraneRelease::Update(float Opening, double DeltaSeconds)
{
	Opening = FMath::Clamp(Opening, 0.0f, 1.0f);
	DeltaSeconds = FMath::Max(0.0, DeltaSeconds);
	if (!bInitialized)
	{
		Sample.AgeSeconds = Opening >= ReleaseThreshold ? 4.0 : -1.0;
		bInitialized = true;
	}
	else
	{
		const double Rate = (Opening - PreviousOpening) / FMath::Max(0.001, DeltaSeconds);
		OpeningSpeed += (Rate - OpeningSpeed) * (1.0 - FMath::Exp(-DeltaSeconds * 14.0));
		if (Opening < 0.035f)
		{
			Sample.AgeSeconds = -1.0;
			Sample.Strength = 0.0f;
		}
		else if (Sample.AgeSeconds < 0.0 && Opening >= ReleaseThreshold)
		{
			Sample.AgeSeconds = 0.0;
			Sample.Strength = FMath::Clamp(OpeningSpeed, 0.0f, 3.0f);
		}
		else if (Sample.AgeSeconds >= 0.0)
		{
			Sample.AgeSeconds += DeltaSeconds;
		}
	}
	PreviousOpening = Opening;
	return Sample;
}

static FName PartName(int32 Index)
{
	return FName(*FString::Printf(TEXT("Part%02d"), Index));
}

static bool ReadVector(const UMaterialInterface& Material, FName Name, FVector& OutValue)
{
	FLinearColor Value = FLinearColor::Black;
	if (!Material.GetVectorParameterValue(FMaterialParameterInfo(Name), Value))
	{
		return false;
	}
	OutValue = FVector(Value.R, Value.G, Value.B);
	return !OutValue.ContainsNaN();
}

static void WriteVector(UMaterialInstanceDynamic& Material, FName Name, const FVector& Value)
{
	Material.SetVectorParameterValue(Name, FLinearColor(Value.X, Value.Y, Value.Z, 0.0f));
}

static FVector Curled(const FVector& Point, float Weight, float Opening, float Side)
{
	const double Amount = Opening * Weight;
	return FVector(Point.X * (1.0 - Amount * 0.16),
		Point.Y + Side * Amount * 18.0 * FMath::Sin(Weight * 1.5707963),
		Point.Z * (1.0 - Amount * 0.16));
}

bool UAcOlthoiMembraneMotion::Initialize(USkeletalMeshComponent& NativeSource,
	const TArray<TObjectPtr<UStaticMeshComponent>>& Pieces)
{
	if (Pieces.Num() != 13)
	{
		return false;
	}
	Source = &NativeSource;
	for (int32 Index = 3; Index < 13; ++Index)
	{
		if (!Pieces[Index])
		{
			return false;
		}
		UMaterialInstanceDynamic* Material = Pieces[Index]->CreateDynamicMaterialInstance(0);
		if (!Material)
		{
			return false;
		}
		Material->SetScalarParameterValue(TEXT("LeafSide"), Index < 8 ? 1.0f : -1.0f);
		Materials.Add(Material);
	}
	const int32 Owners[] = {3, 5, 9};
	const float Thresholds[] = {0.60f, 0.77f, 0.86f};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Owners); ++Index)
	{
		FWeb Web;
		Web.OwnerPart = Owners[Index];
		Web.NeighborPart = Owners[Index] + 1;
		Web.MaterialIndex = Web.OwnerPart - 3;
		Web.Release = FAcMembraneRelease(Thresholds[Index]);
		UMaterialInstanceDynamic& Material = *Materials[Web.MaterialIndex];
		if (!ReadVector(Material, TEXT("WebRootA"), Web.RootA) ||
			!ReadVector(Material, TEXT("WebRootB"), Web.RootB) ||
			!ReadVector(Material, TEXT("WebRestPosition"), Web.RestPosition) ||
			!Material.GetScalarParameterValue(FMaterialParameterInfo(TEXT("WebMiddleWeight")), Web.MiddleWeight) ||
			Web.MiddleWeight <= 0.0f || Web.MiddleWeight >= 1.0f ||
			FVector::DistSquared(Web.RootA, Web.RootB) < 0.01)
		{
			return false;
		}
		for (int32 Row = 0; Row < 3; ++Row)
		{
			if (!ReadVector(Material, FName(*FString::Printf(TEXT("WebRest%d"), Row)), Web.RestRows[Row]))
			{
				return false;
			}
		}
		Webs.Add(MoveTemp(Web));
	}
	Update();
	return true;
}

void UAcOlthoiMembraneMotion::Reset()
{
	PreviousSeconds = 0.0;
	for (FWeb& Web : Webs)
	{
		Web.Release.Reset();
		Web.bHasHeldMiddle = false;
	}
}

void UAcOlthoiMembraneMotion::Update()
{
	if (!Source)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	const double DeltaSeconds = PreviousSeconds > 0.0 ? Now - PreviousSeconds : 0.0;
	PreviousSeconds = Now;
	const FQuat Rotation = Source->GetSocketTransform(TEXT("Part03"), RTS_Component).GetRotation();
	const double Dot = FMath::Abs(Rotation.Y * -0.00216671 + Rotation.Z * 0.99999752 + Rotation.W * 0.00052414);
	const float Opening = FMath::Min(1.0, 2.0 * FMath::Acos(FMath::Min(1.0, Dot)) / (UE_PI * 0.52));
	for (UMaterialInstanceDynamic* Material : Materials)
	{
		Material->SetScalarParameterValue(TEXT("DoorFold"), Opening);
	}
	for (FWeb& Web : Webs)
	{
		UMaterialInstanceDynamic& Material = *Materials[Web.MaterialIndex];
		const FAcMembraneReleaseSample Sample = Web.Release.Update(Opening, DeltaSeconds);
		Material.SetScalarParameterValue(TEXT("WebReleaseAge"), Sample.AgeSeconds);
		Material.SetScalarParameterValue(TEXT("WebSnapStrength"), Sample.Strength);
		const FTransform Owner = Source->GetSocketTransform(PartName(Web.OwnerPart));
		const FTransform Neighbor = Source->GetSocketTransform(PartName(Web.NeighborPart));
		const FVector NeighborRoot = FVector(FVector::DotProduct(Web.RestRows[0], Web.RootB),
			FVector::DotProduct(Web.RestRows[1], Web.RootB), FVector::DotProduct(Web.RestRows[2], Web.RootB)) + Web.RestPosition;
		const FVector A = Owner.TransformPosition(Curled(Web.RootA, Web.MiddleWeight, Opening,
			Web.OwnerPart < 8 ? 1.0f : -1.0f));
		const FVector B = Neighbor.TransformPosition(Curled(NeighborRoot, Web.MiddleWeight, Opening,
			Web.NeighborPart < 8 ? 1.0f : -1.0f));
		if (!Web.bHasHeldMiddle || Opening < 0.035f)
		{
			// Keep the lag anchor in the fixed fixture frame, including world-origin shifts.
			Web.HeldMiddleInSource = Source->GetComponentTransform().InverseTransformPosition((A + B) * 0.5);
			Web.bHasHeldMiddle = true;
		}
		const FVector HeldMiddle = Source->GetComponentTransform().TransformPosition(Web.HeldMiddleInSource);
		WriteVector(Material, TEXT("WebHeldMiddle"), Owner.InverseTransformPosition(HeldMiddle));
		const FVector Origin = Owner.InverseTransformPosition(Neighbor.TransformPosition(FVector::ZeroVector));
		const FVector X = Owner.InverseTransformPosition(Neighbor.TransformPosition(FVector::ForwardVector)) - Origin;
		const FVector Y = Owner.InverseTransformPosition(Neighbor.TransformPosition(FVector::RightVector)) - Origin;
		const FVector Z = Owner.InverseTransformPosition(Neighbor.TransformPosition(FVector::UpVector)) - Origin;
		WriteVector(Material, TEXT("WebOther0"), FVector(X.X, Y.X, Z.X));
		WriteVector(Material, TEXT("WebOther1"), FVector(X.Y, Y.Y, Z.Y));
		WriteVector(Material, TEXT("WebOther2"), FVector(X.Z, Y.Z, Z.Z));
		WriteVector(Material, TEXT("WebOtherPosition"), Origin);
		WriteVector(Material, TEXT("WebDown"), Owner.InverseTransformVectorNoScale(-FVector::UpVector));
		const FVector Center = Source->GetComponentTransform().TransformPosition(FVector(0.0, 0.0, 169.0));
		WriteVector(Material, TEXT("WebCenter"), Owner.InverseTransformPosition(Center));
	}
}
