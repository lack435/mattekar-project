#include "AcTombChandelierComponent.h"

#include "AcAuthoredPropComponent.h"
#include "AcChandelierChain.h"
#include "AcFixtureLight.h"
#include "AcHoltburgPresentationComponent.h"
#include "Components/MeshComponent.h"
#include "GameFramework/Actor.h"

UAcTombChandelierComponent::UAcTombChandelierComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = .2f;
}

void UAcTombChandelierComponent::Attach(UMeshComponent& Source, const UMeshComponent& Shell)
{
	AActor* Owner = Source.GetOwner();
	if (!Owner || Owner->FindComponentByClass<UAcTombChandelierComponent>()) { return; }
	UAcTombChandelierComponent* Drop = NewObject<UAcTombChandelierComponent>(Owner);
	Drop->Fixture = &Source;
	Drop->Room = &Shell;
	Drop->OriginalMobility = Owner->GetRootComponent()->GetMobility();
	Owner->AddInstanceComponent(Drop);
	Drop->RegisterComponent();
}

void UAcTombChandelierComponent::SetLowered(bool bEnabled)
{
	if (bEnabled == bLowered || !Fixture.IsValid()) { return; }
	const int32 Sections = AcChandelierChain::Sections(EAcChandelierChain::Story);
	AActor* Actor = GetOwner();
	UAcAuthoredPropComponent::SetChainSections(*Fixture, bEnabled ? Sections : 0);
	// All six cups, the original point light and the retail particle program follow the same root.
	Actor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
	Actor->AddActorWorldOffset(FVector(0, 0, Sections * AcChandelierChain::SectionCm * (bEnabled ? -1 : 1)));
	if (bEnabled) { Actor->Tags.AddUnique(AcFixtureLight::WarmChandelierTag); }
	else
	{
		Actor->Tags.Remove(AcFixtureLight::WarmChandelierTag);
		Actor->GetRootComponent()->SetMobility(OriginalMobility);
	}
	bLowered = bEnabled;
}

void UAcTombChandelierComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(DeltaTime, TickType, Tick);
	SetLowered(Room.IsValid() && Fixture.IsValid() && UAcHoltburgPresentationComponent::IsPresented(*Room) &&
		UAcAuthoredPropComponent::HasVisibleReplacement(*GetOwner(), 0x02000081, Fixture->GetComponentLocation()));
}

void UAcTombChandelierComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (!bDestroyingHierarchy) { SetLowered(false); }
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
