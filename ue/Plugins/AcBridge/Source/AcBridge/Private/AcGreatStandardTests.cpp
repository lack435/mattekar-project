#include "AcAuthoredPropPolicy.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "AcDungeonAmbientChannels.h"
#include "AcPrimitiveDataSlots.h"
#include "AcSetupLightService.h"
#include "AcWallArtAmbient.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGreatStandardTest,
	"Mattekar.Rendering.AuthoredProps.GreatStandard", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGreatStandardTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	const auto Channels = [](const UPrimitiveComponent& Piece) { return uint32(GetLightingChannelMaskForStruct(Piece.LightingChannels)); };
	UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	for (const uint32 Setup : {0x020017F1u, 0x020017F2u, 0x020017F3u, 0x020017F4u})
	{
		const FString Name = FString::Printf(TEXT("%08X"), Setup);
		TestTrue(*(Name + TEXT(" is a great standard")), AcAuthoredProp::IsGreatStandard(AcAuthoredProp::Role(Setup)));
		// The Creeping Blight standard is a creature, so the mirror spawns it on a skeletal rig.
		TestTrue(*(Name + TEXT(" takes the kit on a rig")), AcAuthoredProp::HasSkeletalSource(Setup));
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Original);
		Source->RegisterComponent();
		UAcAuthoredPropComponent::Attach(*Source, Setup);
		UAcAuthoredPropComponent* Owner = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
		if (!TestNotNull(*(Name + TEXT(" owner")), Owner)) { continue; }
		Owner->PrepareAssets();
		FlushAsyncLoading();
		if (TestTrue(*(Name + TEXT(" bundle loads")), Owner->PrepareAssets() && Owner->LoadParts()) &&
			TestEqual(*(Name + TEXT(" is one piece")), Owner->Parts.Num(), 1))
		{
			TestEqual(*(Name + TEXT(" has four LODs")), Owner->Parts[0]->GetStaticMesh()->GetNumLODs(), 4);
			// Loaded before the object's place is known, then planted in the open, then brought inside: each time the
			// banner is lit as one that loaded there.
			const UStaticMeshComponent& Part = *Owner->Parts[0];
			TestFalse(*(Name + TEXT(" loads as a prop with no known place")), AcWallArtAmbient::IsOutdoorBanner(Part));
			for (const bool bOutdoors : {true, false})
			{
				const FString Place = Name + (bOutdoors ? TEXT(" moved outdoors") : TEXT(" moved indoors"));
				UAcSetupLightService::SetOutdoorPlacement(*Actor, bOutdoors);
				UStaticMeshComponent* Fresh = NewObject<UStaticMeshComponent>();
				AcWallArtAmbient::Select(*Fresh, Setup, bOutdoors);
				TestEqual(*(Place + TEXT(" is marked for it")), AcWallArtAmbient::IsOutdoorBanner(Part), bOutdoors);
				TestEqual(*(Place + TEXT(" has its channels")), Channels(Part), Channels(*Fresh));
				TestEqual(*(Place + TEXT(" has its share")), Part.GetCustomPrimitiveData().Data.IsValidIndex(AcPrimitiveDataSlots::OutdoorSkyShare)
					? Part.GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::OutdoorSkyShare] : 0.0f, bOutdoors ? AcWallArtAmbient::OutdoorBannerShare() : 0.0f);
			}
		}
		Owner->DestroyComponent();
	}
	World->DestroyWorld(false);

	// The server plants the same banner as an item and as a creature. Both take the banner's share of the sky: the
	// per-frame occupant swap must not put the character share on top of it.
	for (const uint32 Setup : {0x020017F1u, 0x020017F2u, 0x020017F3u, 0x020017F4u})
	{
		const FString Name = FString::Printf(TEXT("%08X"), Setup);
		UStaticMeshComponent* Item = NewObject<UStaticMeshComponent>();
		UStaticMeshComponent* Creature = NewObject<UStaticMeshComponent>();
		AcWallArtAmbient::Select(*Item, Setup, true);
		AcWallArtAmbient::Select(*Creature, Setup, true);
		AcWallArtAmbient::SelectOccupant(*Item, false);
		AcWallArtAmbient::SelectOccupant(*Creature, true);
		TestEqual(*(Name + TEXT(" as a creature has the item's channels")), Channels(*Creature), Channels(*Item));
		TestTrue(*(Name + TEXT(" as a creature has the item's share")),
			Creature->GetCustomPrimitiveData().Data == Item->GetCustomPrimitiveData().Data);
	}
	UStaticMeshComponent* Body = NewObject<UStaticMeshComponent>();
	AcWallArtAmbient::SelectOccupant(*Body, true);
	TestEqual(TEXT("An ordinary creature still joins the occupants"), Channels(*Body), AcDungeonAmbientChannels::OccupantExact);
	AcWallArtAmbient::SelectOccupant(*Body, false);
	TestEqual(TEXT("and leaves them again"), Channels(*Body), AcDungeonAmbientChannels::Native);
	return !HasAnyErrors();
}
#endif
