#include "AcFurnishedChamberDoorComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonAmbientChannels.h"
#include "AcEarthTunnel.h"
#include "AcFurnishedChamber.h"
#include "AcHoltburgPresentationComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFurnishedChamberDoorTest,
	"Mattekar.Rendering.FurnishedChamber.DoorRoutingAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFurnishedChamberDoorTest::RunTest(const FString& Parameters)
{
	const auto Timber = AcFurnishedChamber::DoorPieces(AcFurnishedChamber::DoorSetupId);
	const auto Metal = AcFurnishedChamber::DoorPieces(AcFurnishedChamber::MetalDoorSetupId);
	TestEqual(TEXT("timber surround retains its five trim pieces plus leaves"), Timber.Num(), 7);
	TestEqual(TEXT("metal setup has three surround pieces and two leaves"), Metal.Num(), 5);
	TestTrue(TEXT("unrelated setups stay native"), AcFurnishedChamber::DoorPieces(0x02000001).IsEmpty());
	if (Timber.Num() != 7 || Metal.Num() != 5) { return false; }
	for (int32 Index = 0; Index < 5; ++Index)
	{
		TestFalse(TEXT("timber setup keeps its existing timber and stone trim"),
			Timber[Index].Key.ToString().Contains(TEXT("RivetedDoor/")));
		if (!TestNotNull(TEXT("saved metal piece"), Metal[Index].Key.TryLoad())) { return false; }
	}
	for (int32 Index = 0; Index < 2; ++Index)
	{
		TestTrue(TEXT("both setups share the accepted leaves"), Timber[Index + 5] == Metal[Index + 3]);
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	USkeletalMesh* Rig = NewObject<USkeletalMesh>(World);
	{
		FReferenceSkeletonModifier Modifier(Rig->GetRefSkeleton(), nullptr);
		Modifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
	}
	for (int32 Index = 0; Index < 4; ++Index)
	{
		USkeletalMeshSocket* Socket = NewObject<USkeletalMeshSocket>(Rig);
		Socket->SocketName = FName(*FString::Printf(TEXT("Part%02d"), Index));
		Socket->BoneName = TEXT("Root");
		Rig->GetMeshOnlySocketList().Add(Socket);
	}
	USkeletalMeshComponent* Native = NewObject<USkeletalMeshComponent>(Actor);
	Actor->SetRootComponent(Native);
	Native->SetSkeletalMesh(Rig);
	Native->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Native->SetRenderInDepthPass(false);
	Native->RegisterComponent();
	Native->SetCustomPrimitiveDataFloat(0, 0.35f);
	UAcFurnishedChamberDoorComponent::AttachIfSupported(*Actor, 0x02000001);
	TestNull(TEXT("unrelated actor gets no owner"), Actor->FindComponentByClass<UAcFurnishedChamberDoorComponent>());
	UAcFurnishedChamberDoorComponent::AttachIfSupported(*Actor, AcFurnishedChamber::MetalDoorSetupId);
	UAcFurnishedChamberDoorComponent* Owner = Actor->FindComponentByClass<UAcFurnishedChamberDoorComponent>();
	if (!TestNotNull(TEXT("metal setup owner attaches without a room"), Owner))
	{
		World->DestroyWorld(false);
		return false;
	}
	UAcFurnishedChamberDoorComponent::AttachIfSupported(*Actor, AcFurnishedChamber::MetalDoorSetupId);
	TArray<UAcFurnishedChamberDoorComponent*> Owners;
	Actor->GetComponents(Owners);
	TestEqual(TEXT("attachment is idempotent"), Owners.Num(), 1);
	TestFalse(TEXT("missing last native part rejects the complete bundle"), Owner->CreatePieces());
	TestTrue(TEXT("no partial surround is created"), Owner->Pieces.IsEmpty());
	USkeletalMeshSocket* LastSocket = NewObject<USkeletalMeshSocket>(Rig);
	LastSocket->SocketName = TEXT("Part04");
	LastSocket->BoneName = TEXT("Root");
	Rig->GetMeshOnlySocketList().Add(LastSocket);
	if (!TestTrue(TEXT("complete saved bundle creates"), Owner->CreatePieces()))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestEqual(TEXT("five pieces attach"), Owner->Pieces.Num(), 5);
	Owner->SetPresentationVisible(true);
	TestFalse(TEXT("native drawing handed over"), Native->bRenderInMainPass);
	for (UStaticMeshComponent* Piece : Owner->Pieces)
	{
		TestTrue(TEXT("piece follows a native part"), Piece->GetAttachParent() == Native &&
			Native->DoesSocketExist(Piece->GetAttachSocketName()));
		TestTrue(TEXT("piece is drawn"), Piece->IsVisible());
		TestEqual(TEXT("metal surround and leaves take the authored prop ambient"),
			uint32(GetLightingChannelMaskForStruct(Piece->LightingChannels)), AcDungeonAmbientChannels::PropExact);
		TestTrue(TEXT("dissolve primitive data follows source"), Piece->GetCustomPrimitiveData().Data.IsValidIndex(0) &&
			FMath::IsNearlyEqual(Piece->GetCustomPrimitiveData().Data[0], 0.35f));
		TestTrue(TEXT("piece never blocks gameplay"), Piece->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block);
	}
	TestEqual(TEXT("native metal door keeps its native ambient receiver"),
		uint32(GetLightingChannelMaskForStruct(Native->LightingChannels)), AcDungeonAmbientChannels::Native);
	Native->SetVisibility(false);
	Owner->SetPresentationVisible(true);
	TestFalse(TEXT("source visibility hides replacement"), Owner->Pieces[0]->IsVisible());
	Native->SetVisibility(true);
	Owner->SetPresentationVisible(false);
	TestTrue(TEXT("Classic restores main pass"), Native->bRenderInMainPass);
	TestFalse(TEXT("Classic preserves original disabled depth pass"), Native->bRenderInDepthPass);
	TestEqual(TEXT("native collision unchanged"), Native->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	Owner->SetPresentationVisible(true);
	Owner->DestroyComponent();
	TestTrue(TEXT("owner teardown restores native drawing"), Native->bRenderInMainPass);
	TArray<UStaticMeshComponent*> Remaining;
	Actor->GetComponents(Remaining);
	TestTrue(TEXT("owner teardown removes its pieces"), Remaining.IsEmpty());
	for (const TPair<FSoftObjectPath, FName>& Piece : Timber)
	{
		if (!TestNotNull(TEXT("saved timber piece"), Piece.Key.TryLoad()))
		{
			World->DestroyWorld(false);
			return false;
		}
	}
	AActor* CorridorActor = World->SpawnActor<AActor>();
	USkeletalMeshComponent* Corridor = NewObject<USkeletalMeshComponent>(CorridorActor);
	CorridorActor->SetRootComponent(Corridor);
	Corridor->SetSkeletalMesh(Rig);
	Corridor->RegisterComponent();
	UAcFurnishedChamberDoorComponent::AttachIfSupported(*CorridorActor, AcFurnishedChamber::DoorSetupId);
	UAcFurnishedChamberDoorComponent* TimberOwner =
		CorridorActor->FindComponentByClass<UAcFurnishedChamberDoorComponent>();
	if (!TestNotNull(TEXT("timber setup owner"), TimberOwner))
	{
		World->DestroyWorld(false);
		return false;
	}
	Rig->GetMeshOnlySocketList().Remove(LastSocket);
	TestFalse(TEXT("incomplete timber bundle keeps the complete native door"), TimberOwner->CreatePieces());
	TestTrue(TEXT("missing timber part creates no partial replacement"), TimberOwner->Pieces.IsEmpty());
	TestTrue(TEXT("fallback retains native corridor drawing"), Corridor->bRenderInMainPass);
	Rig->GetMeshOnlySocketList().Add(LastSocket);
	if (!TestTrue(TEXT("timber bundle loads without a dressed room"), TimberOwner->CreatePieces()))
	{
		World->DestroyWorld(false);
		return false;
	}
	TimberOwner->SetPresentationVisible(true);
	TestFalse(TEXT("corridor hands over the complete native fixture"), Corridor->bRenderInMainPass);
	int32 VisiblePieces = 0;
	for (UStaticMeshComponent* Piece : TimberOwner->Pieces)
	{
		VisiblePieces += Piece->IsVisible() ? 1 : 0;
		TestTrue(TEXT("corridor trim and leaves follow native parts"), Piece->GetAttachParent() == Corridor &&
			Corridor->DoesSocketExist(Piece->GetAttachSocketName()));
		TestEqual(TEXT("timber surround and leaves take the authored prop ambient"),
			uint32(GetLightingChannelMaskForStruct(Piece->LightingChannels)), AcDungeonAmbientChannels::PropExact);
	}
	TestEqual(TEXT("native timber door keeps its native ambient receiver"),
		uint32(GetLightingChannelMaskForStruct(Corridor->LightingChannels)), AcDungeonAmbientChannels::Native);
	TestEqual(TEXT("all seven pieces draw without a dressed room"), VisiblePieces, 7);
	Corridor->SetVisibility(false);
	TimberOwner->SetPresentationVisible(true);
	for (UStaticMeshComponent* Piece : TimberOwner->Pieces)
	{
		TestFalse(TEXT("source visibility hides every timber piece"), Piece->IsVisible());
	}
	Corridor->SetVisibility(true);
	TimberOwner->SetPresentationVisible(true);
	TestTrue(TEXT("source visibility restores authored timber frame"), TimberOwner->Pieces[0]->IsVisible());
	TimberOwner->SetPresentationVisible(false);
	TestTrue(TEXT("Classic restores the complete native corridor fixture"), Corridor->bRenderInMainPass);
	TestTrue(TEXT("Classic restores native corridor shadows"), Corridor->CastShadow);
	for (UStaticMeshComponent* Piece : TimberOwner->Pieces)
	{
		TestFalse(TEXT("Classic hides every authored timber piece"), Piece->IsVisible());
	}

	// A crossing's plaster mouth the door stands in gives way to the door's own surround (#4252),
	// whichever of the two streams in first: its stone collar and the body seated behind it hide and
	// the body that meets the retained wall cut draws instead, so no strip of the room shows through.
	UStaticMesh* CollarShape = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/PlasterTransition/SM_Collar.SM_Collar"));
	UStaticMesh* ClosedShape = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/LowerCrossing/SM_NativeMouth.SM_NativeMouth"));
	UStaticMesh* CellShape = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("saved collar"), CollarShape) || !TestNotNull(TEXT("saved native-cut mouth"), ClosedShape) ||
		!TestNotNull(TEXT("native cell stand-in"), CellShape))
	{
		World->DestroyWorld(false);
		return false;
	}
	struct FDoorway
	{
		UStaticMeshComponent* Collar = nullptr;
		UStaticMeshComponent* Closed = nullptr;
		UAcHoltburgPresentationComponent* Owner = nullptr;
	};
	// As AcEarthCrossing places a plaster mouth: the collar's mouth (Y=0) runs through the door's origin.
	auto PlaceDoorway = [World, CollarShape, ClosedShape, CellShape](const FVector& Location)
	{
		AActor* Cell = World->SpawnActor<AActor>();
		UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Cell);
		Cell->SetRootComponent(Shell);
		Shell->SetStaticMesh(CellShape);
		Shell->RegisterComponent();
		Shell->SetWorldLocation(Location);
		FDoorway Doorway;
		Doorway.Collar = AcEarthTunnel::AddPlasterCollar(*Shell, *CollarShape, FTransform::Identity);
		Doorway.Closed = UAcHoltburgPresentationComponent::AddMesh(*Shell, *Shell, ClosedShape,
			EAcPresentationLighting::AuthoredArchitecture, NAME_None, FTransform(FVector(0, -500, 0)));
		Doorway.Owner = Cell->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (Doorway.Collar && Doorway.Closed)
		{
			UAcHoltburgPresentationComponent::MarkDoorway(*Doorway.Collar, false);
			UAcHoltburgPresentationComponent::MarkDoorway(*Doorway.Closed, true);
			UAcFurnishedChamberDoorComponent::GiveWayToDoor(*Doorway.Collar);
		}
		return Doorway;
	};
	auto Shows = [](const FDoorway& Doorway, bool bOpen)
	{
		Doorway.Owner->Present(true);
		return Doorway.Collar->IsVisible() == bOpen && Doorway.Closed->IsVisible() == !bOpen;
	};
	const FDoorway Before = PlaceDoorway(FVector::ZeroVector);
	const FDoorway Elsewhere = PlaceDoorway(FVector(2000, 0, 0));
	if (!TestTrue(TEXT("doorways placed"), Before.Collar && Before.Closed && Before.Owner &&
		Elsewhere.Collar && Elsewhere.Closed && Elsewhere.Owner))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestTrue(TEXT("an unclaimed doorway draws its collar"), Shows(Before, true));
	TimberOwner->SetPresentationVisible(true);
	TestTrue(TEXT("the drawn door claims the doorway it stands in at once"),
		!Before.Collar->IsVisible() && Before.Closed->IsVisible());
	TestTrue(TEXT("the doorway's presentation keeps the closed variant"), Shows(Before, false));
	TestTrue(TEXT("a doorway the door does not stand in keeps its collar"), Shows(Elsewhere, true));
	TimberOwner->SetPresentationVisible(false);
	TestTrue(TEXT("a Classic door hands the doorway back"), Shows(Before, true));
	Before.Owner->Present(false);
	TestTrue(TEXT("Classic hides both variants"), !Before.Collar->IsVisible() && !Before.Closed->IsVisible());
	TimberOwner->SetPresentationVisible(true);
	Before.Collar->GetOwner()->Destroy(); // the passage cell streams out and back in under the drawn door
	const FDoorway After = PlaceDoorway(FVector::ZeroVector);
	if (!TestTrue(TEXT("doorway placed again"), After.Collar && After.Closed && After.Owner))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestTrue(TEXT("a doorway placed under a drawn door is claimed at once"), Shows(After, false));
	TimberOwner->DestroyComponent();
	TestTrue(TEXT("door teardown hands the doorway back"), Shows(After, true));
	TestTrue(TEXT("teardown restores native corridor drawing"), Corridor->bRenderInMainPass);
	CorridorActor->GetComponents(Remaining);
	TestTrue(TEXT("teardown removes every corridor replacement piece"), Remaining.IsEmpty());
	World->DestroyWorld(false);
	return true;
}
#endif
