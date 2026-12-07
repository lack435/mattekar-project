#include "AcTombAtmosphere.h"

#include "AcAssetLibrary.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialParameterCollection.h"
#include "NiagaraSystem.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"

static bool IsRoofVisible(const UStaticMeshComponent* Roof)
{
	return Roof && Roof->IsRegistered() && Roof->IsVisible() && !Roof->bHiddenInGame &&
		Roof->GetOwner() && !Roof->GetOwner()->IsHidden();
}

void UAcTombAtmosphere::RemoveLens(TWeakObjectPtr<UStaticMeshComponent>& Lens)
{
	if (UStaticMeshComponent* Component = Lens.Get()) { Component->DestroyComponent(); }
	Lens.Reset();
}

void UAcTombAtmosphere::AddRoof(UStaticMeshComponent& Roof, const TArray<FVector>& Sites, uint32 CellId,
	FName Role, UNiagaraSystem& DustSystem, UMaterialInterface& HazeMaterial, UStaticMesh& SphereMesh,
	UMaterialParameterCollection& WeatherCollection, UAcAssetLibrary& Library)
{
	if (Sites.IsEmpty() || Roofs.Contains(&Roof) || !GetWorld()->IsGameWorld()) { return; }
	Assets = &Library;
	Dust = &DustSystem;
	Haze = &HazeMaterial;
	Sphere = &SphereMesh;
	Weather = &WeatherCollection;
	FRoof& Record = Roofs.Add(&Roof);
	Record.Sites = Sites;
	FBox Bounds(ForceInit);
	for (const FVector& Point : Sites) { Bounds += Point; }
	const FVector Span = Bounds.GetSize();
	const bool bAlongX = Span.X > Span.Y;
	const int32 Count = FMath::Max(1, FMath::RoundToInt(FMath::Max(Span.X, Span.Y) / 330));
	FRandomStream Pattern(CellId);
	const int32 First = Pattern.RandRange(0, 2);
	const int32 Order = Pattern.RandRange(0, 1) ? 1 : -1;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const double Along = (Index + .5) / Count;
		const double Across = Index % 2 ? .35 : .65;
		const FVector Target = Bounds.Min + Span * FVector(bAlongX ? Along : Across, bAlongX ? Across : Along, 0);
		FVector Center = Sites[0];
		for (const FVector& Site : Sites)
		{
			if (FVector::DistSquaredXY(Site, Target) < FVector::DistSquaredXY(Center, Target)) { Center = Site; }
		}
		constexpr double Fractions[] = {.16, .50, .83};
		constexpr float Flatness[] = {.23f, .45f, .30f};
		const int32 Layer = ((First + Order * Index) % 3 + 3) % 3;
		const double Clearance = Role == TEXT("Crown") ? Center.Z - 6 : 290;
		if (Clearance <= 12) { continue; }
		FPocket& Pocket = Record.Pockets.AddDefaulted_GetRef();
		Pocket.Seed = Pattern.FRand();
		Pocket.Flatness = Flatness[Layer];
		const double Grade = Role == TEXT("LowerRamp") || Role == TEXT("UpperRamp") ? .9 : 0;
		const double Extent = FMath::Sqrt(Grade * Grade + FMath::Square(Pocket.Flatness));
		Pocket.Radius = FMath::Min(150. + 50 * Pocket.Seed, .38 * Clearance / Extent);
		const double Inset = Pocket.Radius * Extent + 5;
		const double Height = FMath::Clamp(Clearance * (Fractions[Layer] + .12 * (Pocket.Seed - .5)), Inset, Clearance - Inset);
		Pocket.Local = Center - FVector(0, 0, Clearance - Height);
	}
	if (!GetWorld()->GetTimerManager().IsTimerActive(Timer))
	{
		NextPass = GetWorld()->GetTimeSeconds() + 1;
		GetWorld()->GetTimerManager().SetTimer(Timer, this, &UAcTombAtmosphere::Update, .05f, true);
	}
}

TArray<UAcTombAtmosphere::FSite> UAcTombAtmosphere::Route(const TArray<FSite>& Sites, const FVector& Anchor,
	const FVector& Direction) const
{
	const FSite* Bins[9]{};
	double Errors[9]{};
	for (const FSite& Site : Sites)
	{
		const FVector Offset = Site.World - Anchor;
		const double Along = FVector::DotProduct(Offset, Direction);
		const double Across = FMath::Abs(Offset.X * Direction.Y - Offset.Y * Direction.X);
		if (Across > 88 || FMath::Abs(Along) > 710) { continue; }
		const int32 Step = FMath::RoundToInt(Along / 170);
		const int32 Bin = 4 + Step;
		const double Error = FMath::Abs(Along - 170 * Step) + .5 * Across;
		if (!Bins[Bin] || Error < Errors[Bin]) { Bins[Bin] = &Site; Errors[Bin] = Error; }
	}
	TArray<FSite> Result;
	if (!Bins[4]) { return Result; }
	Result.Add(*Bins[4]);
	const FVector Below(0, 0, 75);
	for (const int32 Step : {-1, 1})
	{
		for (int32 Index = 4 + Step; Index >= 0 && Index < 9 && Bins[Index]; Index += Step)
		{
			const FVector& Previous = Bins[Index - Step]->World;
			const FSite& Next = *Bins[Index];
			const double Gap = FVector::Distance(Previous, Next.World);
			if (Gap <= 95 || Gap >= 265 || FMath::Abs(Previous.Z - Next.World.Z) > 175 ||
				GetWorld()->LineTraceTestByChannel(Previous - Below, Next.World - Below, ECC_Visibility, FCollisionQueryParams::DefaultQueryParam))
			{
				break;
			}
			if (Step < 0) { Result.Insert(Next, 0); }
			else { Result.Add(Next); }
		}
	}
	return Result;
}

bool UAcTombAtmosphere::SchedulePass(const FVector& Eye, double Now)
{
	FLinearColor Air = FLinearColor::Black;
	UMaterialParameterCollectionInstance* Collection = GetWorld()->GetParameterCollectionInstance(Weather);
	if (!Collection || !Collection->GetVectorParameterValue(TEXT("Wind"), Air)) { return false; }
	Wind = FVector(Air.R, Air.G, 0);
	if (Wind.SizeSquared() < .025 * .025) { return false; }
	TArray<FSite> Sites;
	TArray<int32> Anchors;
	for (const auto& Entry : Roofs)
	{
		const UStaticMeshComponent* Roof = Entry.Key.Get();
		if (!IsRoofVisible(Roof) || Roof->Bounds.GetBox().ComputeSquaredDistanceToPoint(Eye) > 1650. * 1650) { continue; }
		for (const FVector& Local : Entry.Value.Sites)
		{
			const FVector Position = Roof->GetComponentTransform().TransformPosition(Local);
			const double Distance = FVector::DistSquared(Eye, Position);
			if (Position.Z - Eye.Z <= -50 || Position.Z - Eye.Z >= 620 || Distance >= 1650. * 1650) { continue; }
			const int32 Index = Sites.Add({Entry.Key, Local, Position});
			if (Distance < 680. * 680) { Anchors.Add(Index); }
		}
	}
	TArray<FSite> Best;
	double BestScore = 0;
	for (int32 Attempt = 0; Attempt < 6 && !Anchors.IsEmpty(); ++Attempt)
	{
		const int32 Pick = FMath::RandRange(0, Anchors.Num() - 1);
		const FSite& Anchor = Sites[Anchors[Pick]];
		Anchors.RemoveAtSwap(Pick);
		if (GetWorld()->LineTraceTestByChannel(Eye, Anchor.World - FVector(0, 0, 35), ECC_Visibility)) { continue; }
		for (FVector Direction : {Anchor.Roof->GetForwardVector(), Anchor.Roof->GetRightVector()})
		{
			Direction = Direction.GetSafeNormal2D();
			const double Projection = FVector::DotProduct(Direction, Wind.GetSafeNormal());
			if (FMath::Abs(Projection) < .035) { continue; }
			if (Projection < 0) { Direction *= -1; }
			TArray<FSite> Path = Route(Sites, Anchor.World, Direction);
			const double Score = Path.Num() * (1 + .5 * FMath::Abs(Projection));
			if (Path.Num() >= 4 && Score > BestScore) { Best = MoveTemp(Path); BestScore = Score; Axis = Direction; }
		}
	}
	if (Best.IsEmpty()) { return false; }
	Released.Reset();
	const float Speed = FMath::FRandRange(365.f, 465.f);
	double Due = Now;
	for (int32 Index = 0; Index < Best.Num(); ++Index)
	{
		if (Index) { Due += FVector::Distance(Best[Index - 1].World, Best[Index].World) / Speed; }
		Pending.Add({Best[Index], Due, .80f + .48f * FMath::Sin(PI * Index / (Best.Num() - 1))});
	}
	NextPass = Due + FMath::FRandRange(16.f, 30.f);
	return true;
}

void UAcTombAtmosphere::Release(const FRelease& Event, double Now)
{
	const UStaticMeshComponent* Roof = Event.Site.Roof.Get();
	if (!IsRoofVisible(Roof) || Now - Event.Due >= .35) { return; }
	const FVector Start = Roof->GetComponentTransform().TransformPosition(Event.Site.Local) - FVector(0, 0, 5);
	if (UNiagaraComponent* Effect = UNiagaraFunctionLibrary::SpawnSystemAtLocation(GetWorld(), Dust, Start,
		FRotator(0, FMath::FRandRange(-180.f, 180.f), 180), FVector(Event.Scale), true, false))
	{
		Effect->SetVariableLinearColor(TEXT("User.ContactTint"), FLinearColor(.32f, .23f, .15f));
		Effect->SetVariableVec3(TEXT("User.ContactWind"), Wind * 80 - FVector(0, 0, 145));
		Effect->ComponentTags.Add(TEXT("MattekarTombDust"));
		Effect->Activate(true);
		ActiveDust.Add(Effect, Now + .20);
		Released.Add(Event.Site);
	}
}

void UAcTombAtmosphere::Update()
{
	const double Now = GetWorld()->GetTimeSeconds();
	const bool bEnabled = Assets.IsValid() && Assets->GetRequestedEffectsRendition() == 2;
	for (auto It = ActiveDust.CreateIterator(); It; ++It)
	{
		if (Now >= It.Value() || !bEnabled)
		{
			if (UNiagaraComponent* Effect = It.Key().Get()) { Effect->Deactivate(); }
			It.RemoveCurrent();
		}
	}
	for (auto It = Roofs.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			for (FPocket& Pocket : It.Value().Pockets) { RemoveLens(Pocket.Lens); RemoveLens(Pocket.Plume); }
			It.RemoveCurrent();
		}
	}
	if (Roofs.IsEmpty() && ActiveDust.IsEmpty())
	{
		GetWorld()->GetTimerManager().ClearTimer(Timer);
		Pending.Reset();
		Released.Reset();
		return;
	}
	const APlayerCameraManager* Camera = UGameplayStatics::GetPlayerCameraManager(GetWorld(), 0);
	if (!bEnabled || !Camera)
	{
		Pending.Reset();
		Released.Reset();
		Completed = -100;
		for (auto& Entry : Roofs)
		{
			for (FPocket& Pocket : Entry.Value.Pockets) { RemoveLens(Pocket.Lens); RemoveLens(Pocket.Plume); }
		}
		return;
	}
	const FVector Eye = Camera->GetCameraLocation();
	if (Now >= NextScan) { SelectPockets(Eye); NextScan = Now + 2; }
	if (Now >= NextPass && Pending.IsEmpty() && !SchedulePass(Eye, Now)) { NextPass = Now + 3; }
	while (!Pending.IsEmpty() && Pending[0].Due <= Now)
	{
		Release(Pending[0], Now);
		Pending.RemoveAt(0);
		if (Pending.IsEmpty() && Released.Num() >= 2) { FinishPass(Now); }
	}
	UpdatePockets(Now);
}

void UAcTombAtmosphere::Deinitialize()
{
	GetWorld()->GetTimerManager().ClearTimer(Timer);
	for (const auto& Entry : ActiveDust)
	{
		if (UNiagaraComponent* Effect = Entry.Key.Get()) { Effect->Deactivate(); }
	}
	for (auto& Entry : Roofs)
	{
		for (FPocket& Pocket : Entry.Value.Pockets) { RemoveLens(Pocket.Lens); RemoveLens(Pocket.Plume); }
	}
	Roofs.Reset();
	Super::Deinitialize();
}

