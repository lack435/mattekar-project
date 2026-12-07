#include "AcFireplaceFireComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "AcFireComponent.h"
#include "AcFireKitTestFixture.h"
#include "AcFireProfiles.h"
#include "AcParticles.h"
#include "AcStaticParticles.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCoalBrazierGameFireTest,
	"Mattekar.Rendering.AuthoredProps.CoalBrazierGameFires",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCoalBrazierGameFireTest::RunTest(const FString& Parameters)
{
	// #4898: retail draws no flame on the coal braziers; where it lit one, it set the game's fire on each bowl (the Tomb's
	// tall brazier 0x02000356, 0x02000347 and 0x0200034A, three apiece, 11-30 cm over the bowls). The kit burns its own fire
	// in each bowl, so the game's sprite there gives way to it, and the kit's fire burns while the game's does.
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	for (const FSoftObjectPath& Path : UAcFireComponent::AssetPaths()) { Path.TryLoad(); }
	auto SpriteOf = [](const UAcFireplaceFireComponent& Fire) { return Fire.Source->Emitters[1].Component.Get(); };
	auto SeatOf = [](const UAcAuthoredPropComponent& Kit, int32 Index)
	{
		const FTransform Mount = Kit.PartMount() * Kit.Source->GetComponentTransform();
		return Mount.TransformPosition(AcFire::CoalBrazierBowls[Index] + AcFire::CoalBrazier().Base);
	};
	struct FCase
	{
		uint32 Setup;
		FVector Where;
		double Yaw;
	};
	for (const FCase& Case : {FCase{0x02000356, FVector(0, 12000, 500), 30.}, FCase{0x0200034A, FVector(4000, 12000, 500), -75.}})
	{
		UAcAuthoredPropComponent* Kit = FAcFireKitTestFixture::SpawnKit(*World, Case.Setup, Case.Where, FRotator(0, Case.Yaw, 0));
		if (!TestNotNull(FString::Printf(TEXT("0x%08X loads"), Case.Setup), Kit))
		{
			continue;
		}
		Kit->bApplied = true;
		for (UStaticMeshComponent* Part : Kit->Parts) { Part->SetVisibility(true); }
		TArray<UAcFireplaceFireComponent*> BowlFires;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			UAcFireplaceFireComponent* Fire = FAcFireKitTestFixture::SpawnGameFire(*World, SeatOf(*Kit, Index) + FVector(0, 0, 20));
			if (TestNotNull(TEXT("A bowl's game fire attaches"), Fire) &&
				TestTrue(TEXT("The brazier holds the fire set on its bowl"), Fire->LoadPresentation()))
			{
				TestTrue(TEXT("In that brazier"), Fire->Fireplace.Get() == Kit->Source && Fire->HostIdentity == Case.Setup);
				TestNull(TEXT("Standing no fire of its own"), Fire->StandIn.Get());
				TestTrue(TEXT("Yet presenting there, as a brazier's"), Fire->HasPresentation() && Fire->IsBrazierKit());
				BowlFires.Add(Fire);
			}
		}
		// Another fixture's fire as far from the brazier's origin as its bowls, but on none of them, is not the brazier's.
		const FVector Off = Kit->Source->GetComponentTransform().TransformPosition(FVector(0, 0, 230));
		UAcFireplaceFireComponent* Other = FAcFireKitTestFixture::SpawnGameFire(*World, Off);
		uint32 Identity = 0;
		TestNull(TEXT("A fire on no bowl is not the brazier's"),
			Other ? UAcAuthoredPropComponent::FindFireHostNear(*Other->GetFireAnchor(), Identity) : nullptr);
		if (!TestEqual(TEXT("All three bowls' fires are held"), BowlFires.Num(), 3))
		{
			continue;
		}

		// Remastered and lit by the game: each sprite gives way, and the kit burns one fire per bowl, with no light of its own.
		for (UAcFireplaceFireComponent* Fire : BowlFires) { Fire->ApplyPresentation(true, true); }
		Kit->UpdatePropFire(true);
		for (const UAcFireplaceFireComponent* Fire : BowlFires)
		{
			TestTrue(TEXT("The bowl's sprite gives way"), SpriteOf(*Fire)->bPresentationReplaced);
		}
		if (TestEqual(TEXT("The kit burns a fire in each bowl"), Kit->Fires.Num(), 3))
		{
			for (int32 Index = 0; Index < 3; ++Index)
			{
				TestTrue(TEXT("Each burns while the game's fire does"), Kit->Fires[Index]->IsLit());
				TestTrue(TEXT("On its bowl, under the game's fire there"),
					Kit->Fires[Index]->GetComponentLocation().Equals(SeatOf(*Kit, Index), 1.));
			}
		}
		// One bowl's game fire goes out, the others' still burn (each speaks for itself): the kit's fire burns on, and the
		// one that went out hands its sprite back. Its sprite's fire streaming out leaves the others' burning too.
		BowlFires[0]->ApplyPresentation(true, false);
		BowlFires[1]->ApplyPresentation(true, true);
		BowlFires[2]->ApplyPresentation(true, true);
		Kit->UpdatePropFire(true);
		TestFalse(TEXT("The bowl whose fire went out hands its sprite back"), SpriteOf(*BowlFires[0])->bPresentationReplaced);
		TestTrue(TEXT("While its siblings burn, the kit's fire burns on"), Kit->Fires.Num() == 3 && Kit->Fires[0]->IsLit());
		BowlFires[1]->DropHost();
		Kit->UpdatePropFire(true);
		TestTrue(TEXT("A sibling let go leaves the last burning one lighting the kit"), Kit->Fires.Num() == 3 && Kit->Fires[0]->IsLit());
		TestTrue(TEXT("The sibling let go picks its brazier up again"), BowlFires[1]->LoadPresentation());
		// The game's fires all go out: their sprites come back and the kit's fire goes out with them.
		for (UAcFireplaceFireComponent* Fire : BowlFires) { Fire->ApplyPresentation(true, false); }
		Kit->UpdatePropFire(true);
		TestFalse(TEXT("Out, the sprite comes back"), SpriteOf(*BowlFires[0])->bPresentationReplaced);
		TestTrue(TEXT("And the kit's fires go out"), Kit->Fires.Num() == 3 && !Kit->Fires[0]->IsLit());
		// Classic Effects: retail's sprites burn and the kit's fire does not.
		for (UAcFireplaceFireComponent* Fire : BowlFires) { Fire->ApplyPresentation(false, true); }
		Kit->UpdatePropFire(false);
		TestFalse(TEXT("Classic keeps retail's sprite"), SpriteOf(*BowlFires[0])->bPresentationReplaced);
		TestTrue(TEXT("And burns no kit fire"), Kit->Fires.IsEmpty() || !Kit->Fires[0]->IsLit());
	}
	return true;
}
#endif
