#include "AcTombAtmosphere.h"

#include "AcPrimitiveDataSlots.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

UStaticMeshComponent* UAcTombAtmosphere::CreateLens(UStaticMeshComponent& Roof, const FPocket& Pocket, bool bPlume)
{
	UStaticMeshComponent* Lens = NewObject<UStaticMeshComponent>(Roof.GetOwner());
	const float Flatness = bPlume ? Pocket.Flatness / 1.72f : Pocket.Flatness;
	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Haze, Lens);
	Material->SetVectorParameterValue(TEXT("HazeTint"), FLinearColor(.51f, .25f, .105f));
	Material->SetScalarParameterValue(TEXT("HazeStrength"), .10f);
	Material->SetScalarParameterValue(TEXT("HazeDrift"), .42f);
	Material->SetScalarParameterValue(TEXT("HazeFlatness"), Flatness);
	Lens->SetMobility(EComponentMobility::Movable);
	Lens->SetupAttachment(&Roof);
	Lens->SetStaticMesh(Sphere);
	Lens->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Lens->SetGenerateOverlapEvents(false);
	Lens->SetCanEverAffectNavigation(false);
	Lens->SetCastShadow(false);
	Lens->SetVisibleInRayTracing(false);
	Lens->SetMaterial(0, Material);
	Lens->SetRelativeLocation(Pocket.Local);
	Lens->SetRelativeScale3D(FVector(1, 1, Flatness) * (Pocket.Radius / 50));
	Lens->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::ParticleOpacity, 0);
	Lens->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::HazeSeed, bPlume ? FMath::Frac(Pocket.Seed + .37f) : Pocket.Seed);
	Lens->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::HazeRadius, Pocket.Radius);
	Lens->ComponentTags.Add(bPlume ? TEXT("MattekarTombPlume") : TEXT("MattekarTombHaze"));
	Lens->RegisterComponent();
	return Lens;
}

void UAcTombAtmosphere::SelectPockets(const FVector& Eye)
{
	struct FCandidate
	{
		UStaticMeshComponent* Roof;
		FPocket* Pocket;
		double Distance;
	};
	TArray<FCandidate> Nearest;
	for (auto& Entry : Roofs)
	{
		UStaticMeshComponent* Roof = Entry.Key.Get();
		if (!Roof || !Roof->IsVisible() || Roof->bHiddenInGame || Roof->GetOwner()->IsHidden()) { continue; }
		for (FPocket& Pocket : Entry.Value.Pockets)
		{
			const double Distance = FVector::DistSquared(Eye, Roof->GetComponentTransform().TransformPosition(Pocket.Local));
			if (Distance < 1550. * 1550) { Nearest.Add({Roof, &Pocket, Distance}); }
		}
	}
	Nearest.Sort([](const FCandidate& A, const FCandidate& B) { return A.Distance < B.Distance; });
	TSet<const FPocket*> Keep;
	for (int32 Index = 0; Index < FMath::Min(12, Nearest.Num()); ++Index)
	{
		const FCandidate& Candidate = Nearest[Index];
		FPocket& Pocket = *Candidate.Pocket;
		Keep.Add(&Pocket);
		if (!Pocket.Lens.IsValid()) { Pocket.Lens = CreateLens(*Candidate.Roof, Pocket, false); }
	}
	for (auto& Entry : Roofs)
	{
		for (FPocket& Pocket : Entry.Value.Pockets)
		{
			if (!Keep.Contains(&Pocket)) { RemoveLens(Pocket.Lens); RemoveLens(Pocket.Plume); }
		}
	}
}

void UAcTombAtmosphere::FinishPass(double Now)
{
	Completed = Now;
	for (auto& Entry : Roofs)
	{
		const UStaticMeshComponent* Roof = Entry.Key.Get();
		if (!Roof) { continue; }
		const FVector LocalAxis = Roof->GetComponentTransform().InverseTransformVectorNoScale(Axis);
		for (FPocket& Pocket : Entry.Value.Pockets)
		{
			double Nearest = 350. * 350;
			for (const FSite& Hit : Released)
			{
				if (Hit.Roof == Entry.Key) { Nearest = FMath::Min(Nearest, FVector::DistSquaredXY(Hit.Local, Pocket.Local)); }
			}
			Pocket.Weight = 1.15 * (1 - Nearest / (350. * 350));
			if (Pocket.Weight <= 0) { continue; }
			const FVector* Source = &Entry.Value.Sites[0];
			for (const FVector& Site : Entry.Value.Sites)
			{
				if (FVector::DistSquaredXY(Site, Pocket.Local) < FVector::DistSquaredXY(*Source, Pocket.Local)) { Source = &Site; }
			}
			const double Reach = 140 + 65 * Pocket.Seed;
			double BestError = Reach;
			Pocket.Travel = FVector::ZeroVector;
			for (const FVector& Site : Entry.Value.Sites)
			{
				const FVector Delta = Site - *Source;
				const double Along = Delta.X * LocalAxis.X + Delta.Y * LocalAxis.Y;
				const double Across = FMath::Abs(Delta.X * LocalAxis.Y - Delta.Y * LocalAxis.X);
				const double Error = FMath::Abs(Reach - Along) + Across;
				if (Along > 0 && Along <= Reach + 30 && Across < 65 && Error < BestError)
				{
					Pocket.Travel = Delta;
					BestError = Error;
				}
			}
		}
	}
}

void UAcTombAtmosphere::UpdatePockets(double Now)
{
	const double Age = Now - Completed - .45;
	const double Density = FMath::SmoothStep(0., 1.5, Age) * (1 - FMath::SmoothStep(5.5, 11.5, Age));
	for (auto& Entry : Roofs)
	{
		UStaticMeshComponent* Roof = Entry.Key.Get();
		for (FPocket& Pocket : Entry.Value.Pockets)
		{
			UStaticMeshComponent* Lens = Pocket.Lens.Get();
			if (!Lens) { continue; }
			if (!Roof || !Roof->IsVisible() || Roof->bHiddenInGame || Roof->GetOwner()->IsHidden())
			{
				RemoveLens(Pocket.Lens);
				RemoveLens(Pocket.Plume);
				continue;
			}
			Lens->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::ParticleOpacity, .68 + .10 * FMath::Sin(Now * .28 + Pocket.Seed * 18));
			if (Density * Pocket.Weight <= 0) { RemoveLens(Pocket.Plume); continue; }
			if (!Pocket.Plume.IsValid()) { Pocket.Plume = CreateLens(*Roof, Pocket, true); }
			const double Growth = 1 + .72 * (1 - FMath::Exp(-Age / 2.6));
			Pocket.Plume->SetRelativeLocation(Pocket.Local + Pocket.Travel * (1 - FMath::Exp(-Age / 5)));
			Pocket.Plume->SetRelativeScale3D(FVector(1, 1, Pocket.Flatness / 1.72) * (Pocket.Radius * Growth / 50));
			Pocket.Plume->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::HazeRadius, Pocket.Radius * Growth);
			Pocket.Plume->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::ParticleOpacity, 1.30 * Pocket.Weight * Density);
		}
	}
}

