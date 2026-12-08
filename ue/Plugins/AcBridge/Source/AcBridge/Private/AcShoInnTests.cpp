#include "AcShoInn.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcHoltburgPresentationComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcShoSmithPropComponent.h"
#include "AcShoTrader.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"
#include "AcSavedMeshSlotTestHelpers.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoInnTest, "Mattekar.Rendering.ShoInn.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoInnTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Exterior preloads outside canonical town"), AcTownDecorationAssets::RequiredSets(
		0xFFFF, AcShoInn::ExteriorId).Contains(AcTownDecorationAssets::ESet::ShoInn));
	TestTrue(TEXT("Room preloads in every town"), AcTownDecorationAssets::RequiredSets(
		0xFFFF, 0x03640005).Contains(AcTownDecorationAssets::ESet::ShoInnInterior));
	TestTrue(TEXT("Stair preloads independently"), AcTownDecorationAssets::RequiredSets(
		0xFFFF, AcShoInn::StairId).Contains(AcTownDecorationAssets::ESet::ShoInnInterior));
	TestTrue(TEXT("First room supported"), AcShoInn::IsRoom(0x03640000));
	TestTrue(TEXT("Last room supported"), AcShoInn::IsRoom(0x03640007));
	TestFalse(TEXT("Adjacent room native"), AcShoInn::IsRoom(0x03640008));
	TestTrue(TEXT("Stair has authored prop route"), AcAuthoredProp::Role(AcShoInn::StairId) == AcAuthoredProp::ERole::ShoInnStair);
	TArray<FSoftObjectPath> Paths = AcShoInn::AssetPaths();
	Paths.Append(AcShoInn::InteriorAssetPaths());
	for (const FSoftObjectPath& Path : Paths)
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset))
		{
			return false;
		}
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render) || !TestTrue(TEXT("Three or four authored LODs, a room two or more (#5005)"), Render->LODResources.Num() >= (Mesh->GetName().StartsWith(TEXT("SM_room_")) ? 2 : 3) && Render->LODResources.Num() <= 4))
			{
				return false;
			}
			for (const FStaticMeshLODResources& Level : Render->LODResources)
			{
				const FStaticMeshVertexBuffer& Frames = Level.VertexBuffers.StaticMeshVertexBuffer;
				int32 InvalidFrames = 0;
				for (uint32 Index = 0; Index < Frames.GetNumVertices(); ++Index)
				{
					const FVector3f Tangent = Frames.VertexTangentX(Index);
					const FVector3f Normal = Frames.VertexTangentZ(Index);
					if (Tangent.ContainsNaN() || Normal.ContainsNaN() || Tangent.SizeSquared() < .5f || Normal.SizeSquared() < .5f)
					{
						++InvalidFrames;
					}
				}
				TestEqual(TEXT("Valid imported frames"), InvalidFrames, 0);
			}
		}
	}
	FAcScenePlacement Placement{};
	Placement.ModelId = AcShoInn::ExteriorId;
	Placement.AcPos = FVector(84, 60, 20);
	Placement.AcRot = FQuat(FVector::UpVector, .7);
	Placement.Scale = 1.2f;
	FAcScenePlacement Corner{};
	Corner.ModelId = AcShoInn::CornerId;
	Corner.AcPos = Placement.AcPos + Placement.AcRot.RotateVector(FVector(-10.5, 10.5, 3.5) * Placement.Scale);
	TestTrue(TEXT("Corner follows rotated scaled inn"), AcShoInn::IsInnCorner(Corner, {Placement}));
	Corner.AcPos.Z += .1;
	TestFalse(TEXT("Nearby unrelated corner retained"), AcShoInn::IsInnCorner(Corner, {Placement}));
	Corner.AcPos.Z -= .1;
	Placement.ModelId++;
	TestFalse(TEXT("Other building retains its corner"), AcShoInn::IsInnCorner(Corner, {Placement}));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->AddInstanceComponent(Source);
	Actor->SetRootComponent(Source);
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Source->SetStaticMesh(Native);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	const FTransform Pose(FRotator(0, 37, 0), FVector(7100, -6500, 1500), FVector(1.2));
	Source->SetWorldTransform(Pose);
	UMaterialInterface* Original = Source->GetMaterial(0);
	UStaticMesh* Saved = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoInn::AssetRoot) + TEXT("SM_exterior"));
	UMaterialInterface* Finish = Saved->GetMaterial(0);
	SetSavedMeshSlot(*Saved, 0, nullptr);
	AcShoInn::AttachExterior(*Source, AcShoInn::ExteriorId);
	TestNull(TEXT("Incomplete bundle leaves native visible"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	SetSavedMeshSlot(*Saved, 0, Finish);
	AcShoInn::AttachExterior(*Source, AcShoInn::ExteriorId);
	AcShoInn::AttachExterior(*Source, AcShoInn::ExteriorId);
	if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		TestEqual(TEXT("One saved exterior replaces preview batches"), Owner->Additions.Num(), 1);
		Owner->Present(true);
		TestTrue(TEXT("Native transform retained"), Owner->Additions[0]->GetComponentTransform().Equals(Pose));
		TestTrue(TEXT("Three or four authored LODs"), Saved->GetNumLODs() >= 3 && Saved->GetNumLODs() <= 4);
		TestEqual(TEXT("Authored mesh does not block pawn"), Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		TestTrue(TEXT("Native paint suppressed"), Source->GetMaterial(0) != Original);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores native paint"), Source->GetMaterial(0) == Original);
		TestFalse(TEXT("Classic hides saved exterior"), Owner->Additions[0]->IsVisible());
		TestTrue(TEXT("Native mesh retained"), Source->GetStaticMesh() == Native);
		TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		UStaticMesh* Trader = LoadObject<UStaticMesh>(nullptr, *(FString(AcShoTrader::AssetRoot) + TEXT("SM_exterior.SM_exterior")));
		if (TestNotNull(TEXT("Trader bundle for independent readiness regression"), Trader))
		{
			UMaterialInterface* TraderFinish = Trader->GetMaterial(0);
			SetSavedMeshSlot(*Trader, 0, nullptr);
			TestFalse(TEXT("Trader bundle is incomplete"), AcShoTrader::IsReady());
			AActor* CornerActor = World->SpawnActor<AActor>();
			UStaticMeshComponent* CornerSource = NewObject<UStaticMeshComponent>(CornerActor);
			CornerActor->AddInstanceComponent(CornerSource);
			CornerActor->SetRootComponent(CornerSource);
			CornerSource->SetStaticMesh(Native);
			CornerSource->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			CornerSource->RegisterComponent();
			CornerSource->SetWorldLocation(Pose.TransformPosition(FVector(-1050, -1050, 350)));
			UMaterialInterface* CornerOriginal = CornerSource->GetMaterial(0);
			UAcShoSmithPropComponent::Attach(*CornerSource, AcShoInn::CornerId);
			if (UAcShoSmithPropComponent* Prop = CornerActor->FindComponentByClass<UAcShoSmithPropComponent>())
			{
				Prop->TickComponent(1.0f, LEVELTICK_All, nullptr);
				TestTrue(TEXT("Inn corner binds without a complete trader bundle"), Prop->bBound);
				if (UAcHoltburgPresentationComponent* CornerOwner = CornerActor->FindComponentByClass<UAcHoltburgPresentationComponent>())
				{
					CornerOwner->Present(true);
					TestTrue(TEXT("Inn corner paint suppressed"), CornerSource->GetMaterial(0) != CornerOriginal);
					CornerOwner->Present(false);
					TestTrue(TEXT("Classic restores inn corner paint"), CornerSource->GetMaterial(0) == CornerOriginal);
					TestEqual(TEXT("Corner collision retained"), CornerSource->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
				}
			}
			else
			{
				AddError(TEXT("Inn corner component was not created"));
			}
			SetSavedMeshSlot(*Trader, 0, TraderFinish);
		}
	}
	else
	{
		AddError(TEXT("Saved inn attachment was not created"));
	}
	// A room can arrive independently of the exterior and must remain reversible.
	AActor* RoomActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Room = NewObject<UStaticMeshComponent>(RoomActor);
	RoomActor->AddInstanceComponent(Room);
	RoomActor->SetRootComponent(Room);
	Room->SetStaticMesh(Native);
	Room->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Room->RegisterComponent();
	Room->SetWorldTransform(Pose);
	UStaticMesh* SavedRoom = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoInn::AssetRoot) + TEXT("SM_room_03640005"));
	UMaterialInterface* RoomFinish = SavedRoom->GetMaterial(0);
	SetSavedMeshSlot(*SavedRoom, 0, nullptr);
	AcShoInn::AttachRoom(*Room, 0x03640005);
	TestNull(TEXT("Incomplete room retains native presentation"), RoomActor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	SetSavedMeshSlot(*SavedRoom, 0, RoomFinish);
	AcShoInn::AttachRoom(*Room, 0x03640008);
	TestNull(TEXT("Unrelated room is not replaced"), RoomActor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	AcShoInn::AttachRoom(*Room, 0x03640005);
	AcShoInn::AttachRoom(*Room, 0x03640005);
	if (UAcHoltburgPresentationComponent* Owner = RoomActor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		TestEqual(TEXT("Duplicate room attaches once"), Owner->Additions.Num(), 1);
		Owner->Present(true);
		TestTrue(TEXT("Room transform retained"), Owner->Additions[0]->GetComponentTransform().Equals(Pose));
		TestTrue(TEXT("Room paint suppressed"), Room->GetMaterial(0) != Original);
		TestEqual(TEXT("Room visual ignores pawn"), Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores room paint"), Room->GetMaterial(0) == Original);
		TestFalse(TEXT("Classic hides room addition"), Owner->Additions[0]->IsVisible());
		TestEqual(TEXT("Room collision retained"), Room->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestTrue(TEXT("Room native mesh retained"), Room->GetStaticMesh() == Native);
	}
	else { AddError(TEXT("Saved room attachment was not created")); }
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
