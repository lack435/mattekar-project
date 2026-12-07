#include "AcOlthoiMembraneMotion.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonAmbientChannels.h"
#include "AcFurnishedChamber.h"
#include "AcFurnishedChamberDoorComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMembraneReleaseTest,
	"Mattekar.Rendering.OlthoiMembrane.ReleaseAndRejoin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMembraneReleaseTest::RunTest(const FString& Parameters)
{
	FAcMembraneRelease Clock(0.6f);
	TestEqual(TEXT("closed starts joined"), Clock.Update(0.0f, 0.0).AgeSeconds, -1.0);
	TestEqual(TEXT("stretch remains joined"), Clock.Update(0.59f, 0.4).AgeSeconds, -1.0);
	const FAcMembraneReleaseSample Released = Clock.Update(0.7f, 0.1);
	TestEqual(TEXT("crossing releases once"), Released.AgeSeconds, 0.0);
	TestTrue(TEXT("opening velocity drives the snap"), Released.Strength > 0.0f && Released.Strength <= 3.0f);
	TestEqual(TEXT("wall time continues at low frame rate"), Clock.Update(1.0f, 0.4).AgeSeconds, 0.4);
	TestEqual(TEXT("closing does not retrigger"), Clock.Update(0.2f, 0.6).AgeSeconds, 1.0);
	TestEqual(TEXT("closed rejoins"), Clock.Update(0.0f, 0.1).AgeSeconds, -1.0);
	TestEqual(TEXT("second opening releases again"), Clock.Update(0.7f, 0.1).AgeSeconds, 0.0);
	Clock.Reset();
	TestEqual(TEXT("binding an open door starts settled"), Clock.Update(1.0f, 0.0).AgeSeconds, 4.0);
	FAcMembraneRelease Later(0.86f);
	Later.Update(0.0f, 0.0);
	TestEqual(TEXT("later seam still stretches"), Later.Update(0.7f, 0.5).AgeSeconds, -1.0);
	TestEqual(TEXT("later seam releases independently"), Later.Update(0.9f, 0.2).AgeSeconds, 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiMembraneDoorTest,
	"Mattekar.Rendering.OlthoiMembrane.SavedDoorAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiMembraneDoorTest::RunTest(const FString& Parameters)
{
	const auto Paths = AcFurnishedChamber::DoorPieces(AcFurnishedChamber::MembraneDoorSetupId);
	TestEqual(TEXT("complete membrane fixture"), Paths.Num(), 13);
	for (const TPair<FSoftObjectPath, FName>& Piece : Paths)
	{
		if (!TestNotNull(TEXT("saved membrane mesh"), Piece.Key.TryLoad())) { return false; }
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	USkeletalMesh* Rig = NewObject<USkeletalMesh>(World);
	{
		FReferenceSkeletonModifier Modifier(Rig->GetRefSkeleton(), nullptr);
		Modifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
	}
	TArray<USkeletalMeshSocket*> Sockets;
	const FQuat Closed(0.0, -0.00216671, 0.99999752, 0.00052414);
	for (int32 Index = 0; Index < 12; ++Index)
	{
		USkeletalMeshSocket* Socket = NewObject<USkeletalMeshSocket>(Rig);
		Socket->SocketName = FName(*FString::Printf(TEXT("Part%02d"), Index));
		Socket->BoneName = TEXT("Root");
		if (Index == 3) { Socket->RelativeRotation = Closed.Rotator(); }
		Rig->GetMeshOnlySocketList().Add(Socket);
		Sockets.Add(Socket);
	}
	USkeletalMeshComponent* Native = NewObject<USkeletalMeshComponent>(Actor);
	Actor->SetRootComponent(Native);
	Native->SetSkeletalMesh(Rig);
	Native->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Native->SetRenderInDepthPass(false);
	Native->RegisterComponent();
	Native->SetWorldRotation(FRotator(5.0, 42.0, -7.0));
	UAcFurnishedChamberDoorComponent::AttachIfSupported(*Actor, AcFurnishedChamber::MembraneDoorSetupId);
	UAcFurnishedChamberDoorComponent* Owner = Actor->FindComponentByClass<UAcFurnishedChamberDoorComponent>();
	if (!TestNotNull(TEXT("global setup owner"), Owner)) { World->DestroyWorld(false); return false; }
	TestFalse(TEXT("missing native part keeps fallback"), Owner->CreatePieces());
	TestTrue(TEXT("no partial replacement"), Owner->Pieces.IsEmpty());
	TestTrue(TEXT("fallback keeps native draw"), Native->bRenderInMainPass);
	USkeletalMeshSocket* Last = NewObject<USkeletalMeshSocket>(Rig);
	Last->SocketName = TEXT("Part12");
	Last->BoneName = TEXT("Root");
	Rig->GetMeshOnlySocketList().Add(Last);
	if (!TestTrue(TEXT("complete saved fixture binds"), Owner->CreatePieces()))
	{
		World->DestroyWorld(false);
		return false;
	}
	Owner->SetPresentationVisible(true);
	TestFalse(TEXT("Remastered takes draw ownership"), Native->bRenderInMainPass);
	TestEqual(TEXT("all thirteen native attachments"), Owner->Pieces.Num(), 13);
	for (int32 Index = 0; Index < Owner->Pieces.Num(); ++Index)
	{
		const UStaticMeshComponent& Piece = *Owner->Pieces[Index];
		TestEqual(TEXT("surround and leaves take the authored prop ambient"),
			uint32(GetLightingChannelMaskForStruct(Piece.LightingChannels)), AcDungeonAmbientChannels::PropExact);
		TestTrue(TEXT("native attachment and visibility"), Piece.GetAttachParent() == Native && Piece.IsVisible());
		TestTrue(TEXT("no gameplay collision"), Piece.GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block);
	}
	UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Owner->Pieces[3]->GetMaterial(0));
	if (!TestNotNull(TEXT("per-door motion material"), Material)) { World->DestroyWorld(false); return false; }
	TestTrue(TEXT("closed native pose drives fold"), FMath::IsNearlyZero(Material->K2_GetScalarParameterValue(TEXT("DoorFold")), 0.002f));
	Sockets[3]->RelativeRotation = (Closed * FQuat(FVector::ForwardVector, UE_PI * 0.52)).Rotator();
	Owner->SetPresentationVisible(true);
	TestTrue(TEXT("open native pose drives fold"), FMath::IsNearlyEqual(Material->K2_GetScalarParameterValue(TEXT("DoorFold")), 1.0f, 0.002f));
	TestEqual(TEXT("native opening releases film"), Material->K2_GetScalarParameterValue(TEXT("WebReleaseAge")), 0.0f);
	const FLinearColor BeforeShift = Material->K2_GetVectorParameterValue(TEXT("WebHeldMiddle"));
	const FTransform BeforePart = Native->GetSocketTransform(TEXT("Part03"));
	const FVector HeldBefore = BeforePart.TransformPosition(FVector(BeforeShift.R, BeforeShift.G, BeforeShift.B));
	const FVector WorldShift(10000.0, -20000.0, 300.0);
	Native->AddWorldOffset(WorldShift);
	Owner->SetPresentationVisible(true);
	const FLinearColor AfterShift = Material->K2_GetVectorParameterValue(TEXT("WebHeldMiddle"));
	const FTransform AfterPart = Native->GetSocketTransform(TEXT("Part03"));
	const FVector HeldAfter = AfterPart.TransformPosition(FVector(AfterShift.R, AfterShift.G, AfterShift.B));
	TestTrue(TEXT("fixed fixture anchor follows world shifts"), HeldAfter.Equals(HeldBefore + WorldShift, 0.01));
	const FLinearColor Down = Material->K2_GetVectorParameterValue(TEXT("WebDown"));
	TestTrue(TEXT("gravity remains world down on rotated fixtures"),
		AfterPart.TransformVectorNoScale(FVector(Down.R, Down.G, Down.B)).Equals(-FVector::UpVector, 0.0001));
	Owner->SetPresentationVisible(false);
	TestTrue(TEXT("Classic restores native draw"), Native->bRenderInMainPass);
	TestEqual(TEXT("the native door keeps its ambient receiver"),
		uint32(GetLightingChannelMaskForStruct(Native->LightingChannels)), AcDungeonAmbientChannels::Native);
	TestFalse(TEXT("Classic restores original depth state"), Native->bRenderInDepthPass);
	TestEqual(TEXT("native collision retained"), Native->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	Owner->SetPresentationVisible(true);
	TestEqual(TEXT("switching back while open is settled"), Material->K2_GetScalarParameterValue(TEXT("WebReleaseAge")), 4.0f);
	Owner->DestroyComponent();
	TestTrue(TEXT("teardown restores native draw"), Native->bRenderInMainPass);
	TestTrue(TEXT("teardown restores native shadow"), Native->CastShadow);
	TArray<UStaticMeshComponent*> Remaining;
	Actor->GetComponents(Remaining);
	TestTrue(TEXT("teardown removes replacement"), Remaining.IsEmpty());
	World->DestroyWorld(false);
	return true;
}
#endif
