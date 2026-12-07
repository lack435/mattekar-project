#include "AcGharundimTerracePropComponent.h"
#include "AcGharundimTerrace.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "UObject/UObjectIterator.h"

UAcGharundimTerracePropComponent::UAcGharundimTerracePropComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UAcGharundimTerracePropComponent::Attach(UMeshComponent& Native, uint32 Identity)
{
	AActor* Actor = Native.GetOwner();
	if (!Actor || (Identity != AcGharundimTerrace::VigaId && Identity != AcGharundimTerrace::DoorId) ||
		Actor->FindComponentByClass<UAcGharundimTerracePropComponent>()) { return; }
	UAcGharundimTerracePropComponent* Component = NewObject<UAcGharundimTerracePropComponent>(Actor);
	Component->Source = &Native;
	Component->bDoor = Identity == AcGharundimTerrace::DoorId;
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(&Native);
}

bool UAcGharundimTerracePropComponent::IsDoor(uint32 Identity)
{
	return Identity == AcGharundimTerrace::DoorId;
}

void UAcGharundimTerracePropComponent::AttachDoor(AActor& Actor, uint32 Identity)
{
	if (!IsDoor(Identity)) { return; }
	if (USkeletalMeshComponent* Native = Actor.FindComponentByClass<USkeletalMeshComponent>())
	{
		Attach(*Native, Identity);
	}
}

int32 UAcGharundimTerracePropComponent::MatchAnchor(const FVector& Position)
{
	// Measured native beam attachment points in 01000E11's local UE frame (centimeters).
	// Do not select nearby beams by town coordinates or proximity alone.
	static const FVector Beams[] = {FVector(-146.899, -309.33, 330.0), FVector(-146.899, -589.33, 330.0),
		FVector(-146.899, -844.33, 330.0), FVector(-146.899, -1069.33, 330.0)};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Beams); ++Index)
	{
		if (Position.Equals(Beams[Index], 3.0)) { return Index; }
	}
	return INDEX_NONE;
}

int32 UAcGharundimTerracePropComponent::FindAnchor() const
{
	if (!IsValid(Source)) { return INDEX_NONE; }
	if (bDoor) { return 0; }
	// The presentation owner exists only after the complete exterior bundle binds.
	// A half-second retry handles either building/beam streaming order, not every frame.
	for (TObjectIterator<UAcHoltburgPresentationComponent> Owner; Owner; ++Owner)
	{
		if (Owner->GetWorld() != GetWorld() || !Owner->GetOwner()) { continue; }
		TInlineComponentArray<UMeshComponent*> Meshes(Owner->GetOwner());
		for (const UMeshComponent* Building : Meshes)
		{
			if (!Building->ComponentHasTag(TEXT("GharundimTerraceBound"))) { continue; }
			const FVector Local = Building->GetComponentTransform().InverseTransformPosition(Source->GetComponentLocation());
			const int32 Anchor = MatchAnchor(Local);
			if (Anchor != INDEX_NONE) { return Anchor; }
		}
	}
	return INDEX_NONE;
}

void UAcGharundimTerracePropComponent::Bind(int32 Anchor)
{
	if (!IsValid(Source) || (!bDoor && !AcGharundimTerrace::IsReady())) { return; }
	if (bDoor && (!Source->DoesSocketExist(TEXT("Part00")) || !Source->DoesSocketExist(TEXT("Part01")))) { return; }
	const int32 Count = bDoor ? 2 : 1;
	TArray<UStaticMesh*> Shapes;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FString Name = bDoor ? FString::Printf(TEXT("SM_Door%02d"), Index) : FString::Printf(TEXT("SM_Viga%d"), Anchor);
		UStaticMesh* Shape = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcGharundimTerrace::AssetRoot) + Name);
		if (!Shape) { return; }
		Shapes.Add(Shape);
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FName Socket = bDoor ? FName(*FString::Printf(TEXT("Part%02d"), Index)) : NAME_None;
		UStaticMeshComponent* Leaf = UAcHoltburgPresentationComponent::AddMesh(*Source, *Source, Shapes[Index], EAcPresentationLighting::RetainSource, Socket);
		if (!Leaf) { return; }
		Leaf->ComponentTags.Add(TEXT("GharundimTerraceProp"));
		Leaves.Add(Leaf);
	}
	bBound = true;
	if (bDoor)
	{
		AddTickPrerequisiteComponent(GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	}
	else
	{
		UAcHoltburgPresentationComponent::ReplaceSource(*Source, nullptr, EAcPresentationLighting::RetainSource);
		SetComponentTickEnabled(false);
	}
}

void UAcGharundimTerracePropComponent::SetDoorRendering(bool bReplaced)
{
	if (!IsValid(Source) || bReplaced == bApplied) { return; }
	if (bReplaced)
	{
		bSourceMainPass = Source->bRenderInMainPass;
		bSourceDepthPass = Source->bRenderInDepthPass;
		bSourceShadow = Source->CastShadow;
	}
	// Leave the native rig visible for pose evaluation, interaction, and dissolve;
	// only its rendering is replaced. AddMesh owns weather, tiers and camera queries.
	Source->SetRenderInMainPass(bReplaced ? false : bSourceMainPass);
	Source->SetRenderInDepthPass(bReplaced ? false : bSourceDepthPass);
	Source->SetCastShadow(bReplaced ? false : bSourceShadow);
	bApplied = bReplaced;
}

void UAcGharundimTerracePropComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (bDoor && !DoorLoad.IsRequested())
	{
		TArray<FSoftObjectPath> Paths;
		for (const TCHAR* Name : {TEXT("SM_Door00"), TEXT("SM_Door01")})
		{
			Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcGharundimTerrace::AssetRoot) + Name));
		}
		DoorLoad.Request(Paths);
	}
	if (!bBound)
	{
		SearchDelay -= DeltaTime;
		if (SearchDelay > 0.0f) { return; }
		SearchDelay = 0.5f;
		const int32 Anchor = FindAnchor();
		if (Anchor != INDEX_NONE) { Bind(Anchor); }
	}
	if (bDoor)
	{
		SetDoorRendering(bBound && Leaves.Num() == 2 && IsValid(Leaves[0]) && IsValid(Leaves[1]) &&
			Leaves[0]->IsVisible() && Leaves[1]->IsVisible());
	}
}

void UAcGharundimTerracePropComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (bDoor) { SetDoorRendering(false); }
	DoorLoad.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
