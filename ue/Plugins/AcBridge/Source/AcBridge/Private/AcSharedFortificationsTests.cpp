#include "AcSharedFortifications.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "AcCameraBodyTestHelpers.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcTownDecorationLoadTestHelpers.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSharedFortificationsTest, "Mattekar.Rendering.SharedFortifications",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static double StoneSurfaceArea(const FStaticMeshLODResources& Level, int32 MaterialIndex)
{
	double Area = 0.;
	for (const FStaticMeshSection& Section : Level.Sections)
	{
		if (Section.MaterialIndex != MaterialIndex) { continue; }
		for (uint32 Triangle = 0; Triangle < Section.NumTriangles; ++Triangle)
		{
			const uint32 Start = Section.FirstIndex + Triangle * 3;
			const FVector3f First = Level.VertexBuffers.PositionVertexBuffer.VertexPosition(Level.IndexBuffer.GetIndex(Start));
			const FVector3f Second = Level.VertexBuffers.PositionVertexBuffer.VertexPosition(Level.IndexBuffer.GetIndex(Start + 1));
			const FVector3f Third = Level.VertexBuffers.PositionVertexBuffer.VertexPosition(Level.IndexBuffer.GetIndex(Start + 2));
			Area += FVector3f::CrossProduct(Second - First, Third - First).Size() * .5;
		}
	}
	return Area;
}

bool FAcSharedFortificationsTest::RunTest(const FString&)
{
	using AcTownDecorationAssets::ESet;
	TestTrue(TEXT("Remote gate admits shared family"),
		AcTownDecorationAssets::RequiredSets(0xE43D, 0x01001130).Contains(ESet::SharedFortifications));
	TestTrue(TEXT("Remote tower room admits shared family"),
		AcTownDecorationAssets::RequiredSets(0xC88C, 0x03EB0000).Contains(ESet::SharedFortifications));
	TestTrue(TEXT("Remote reverse corner admits shared family"),
		AcTownDecorationAssets::RequiredSets(0x1746, 0x01001201).Contains(ESet::SharedFortifications));
	TestFalse(TEXT("Unreviewed castle wall stays native"), AcSharedFortifications::IsSupported(0x01002CDE));
	TestFalse(TEXT("Common floor panels do not preload towers"),
		AcTownDecorationAssets::RequiredSets(0xC88C, 0x01000E2A).Contains(ESet::SharedFortifications));
	TestTrue(TEXT("Common floor panel prepares its small bundle"),
		AcTownDecorationAssets::RequiredSets(0xC88C, 0x01000E2A).Contains(ESet::FortDetails));
	const TArray<FSoftObjectPath> Paths = AcSharedFortifications::AssetPaths(false);
	const TSharedPtr<FStreamableHandle> Prepared = LoadTownDecorationForTest(*this,
		Paths, TEXT("Fortification assets"));
	if (!Prepared) { return false; }
	UStaticMesh* Gate = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcSharedFortifications::AssetRoot) + TEXT("SM_01001130"));
	if (!TestNotNull(TEXT("Gate saved asset"), Gate)) { return false; }
	UStaticMesh* ReverseCorner = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcSharedFortifications::AssetRoot) + TEXT("SM_01001201"));
	if (!TestNotNull(TEXT("Reverse corner saved asset"), ReverseCorner)) { return false; }
	TestTrue(TEXT("Reverse corner has camera triangles"), ReverseCorner->GetBodySetup() &&
		ReverseCorner->GetBodySetup()->CollisionTraceFlag == CTF_UseComplexAsSimple);
	const FStaticMeshRenderData* CornerRender = ReverseCorner->GetRenderData();
	if (!TestNotNull(TEXT("Reverse corner render data"), CornerRender)) { return false; }
	if (!TestTrue(TEXT("Reverse corner has distance levels"), CornerRender->LODResources.Num() >= 3 && CornerRender->LODResources.Num() <= 4)) { return false; }
	TestEqual(TEXT("Reverse corner has six shared finishes"), ReverseCorner->GetStaticMaterials().Num(), 6);
	TestTrue(TEXT("Distant reverse corner is cheaper"),
		CornerRender->LODResources.Last().GetNumTriangles() < CornerRender->LODResources[0].GetNumTriangles() * .55);
	TestTrue(TEXT("Gate has camera triangles"), Gate->GetBodySetup() &&
		Gate->GetBodySetup()->CollisionTraceFlag == CTF_UseComplexAsSimple);
	const FStaticMeshRenderData* Render = Gate->GetRenderData();
	if (!TestNotNull(TEXT("Gate render data"), Render)) { return false; }
	if (!TestTrue(TEXT("Gate has distance levels"), Render->LODResources.Num() >= 3 && Render->LODResources.Num() <= 4)) { return false; }
	TestTrue(TEXT("Distant gate is cheaper"), Render->LODResources.Last().GetNumTriangles() < Render->LODResources[0].GetNumTriangles() * .55);
	int32 StoneMaterial = INDEX_NONE;
	for (int32 Index = 0; Index < Gate->GetStaticMaterials().Num(); ++Index)
	{
		const UMaterialInterface* Material = Gate->GetStaticMaterials()[Index].MaterialInterface;
		if (Material && Material->GetName() == TEXT("M_fort_0")) { StoneMaterial = Index; break; }
	}
	if (TestTrue(TEXT("Gate has primary masonry"), StoneMaterial != INDEX_NONE))
	{
		const double OriginalArea = StoneSurfaceArea(Render->LODResources[0], StoneMaterial);
		for (int32 Level = 1; Level < Render->LODResources.Num(); ++Level)
		{
			// Aggressive reduction once deleted complete stones, exposing the mortar.
			const double Retained = StoneSurfaceArea(Render->LODResources[Level], StoneMaterial) / OriginalArea;
			TestTrue(FString::Printf(TEXT("LOD%d retains stone coverage (%.3f)"), Level, Retained), Retained > .85);
		}
	}
	UStaticMesh* Cloth = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcSharedFortifications::AssetRoot) + TEXT("SM_banner_cloth"));
	if (!TestNotNull(TEXT("Saved cloth"), Cloth) || !Cloth->GetRenderData()) { return false; }
	const FStaticMeshLODResources& ClothRender = Cloth->GetRenderData()->LODResources[0];
	bool bCheckedClothTransfer = false;
	for (int32 Index = 0; Index < ClothRender.GetNumVertices(); ++Index)
	{
		const FVector3f Position = ClothRender.VertexBuffers.PositionVertexBuffer.VertexPosition(Index);
		// First free cloth row below the sleeve: FBX's V flip must be compensated,
		// and the shader's sRGB decode must recover the authored linear wind mask.
		if (FMath::Abs(Position.Z - 1464.375f) > .01f || FMath::Abs(Position.Y) < 535.f) { continue; }
		const FVector2f UV = ClothRender.VertexBuffers.StaticMeshVertexBuffer.GetVertexUV(Index, 0);
		TestTrue(TEXT("Cloth UV direction retained through FBX"), FMath::Abs(UV.Y - 1.f / 64.f) < .0001f);
		const float Packed = ClothRender.VertexBuffers.ColorVertexBuffer.VertexColor(Index).R / 255.f;
		const float Linear = FMath::Pow((Packed + .055f) / 1.055f, 2.4f);
		TestTrue(TEXT("Cloth motion weight survives transfer"), FMath::Abs(Linear - FMath::Pow(1.f / 64.f, .85f)) < .004f);
		bCheckedClothTransfer = true;
		break;
	}
	TestTrue(TEXT("Checked an imported cloth attachment row"), bCheckedClothTransfer);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Test world"), World)) { return false; }
	UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	const auto Spawn = [&]()
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Original);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->RegisterComponent();
		Source->SetWorldTransform(FTransform(FRotator(0, 90, 0), FVector(7200, -3800, 2200), FVector(1.2)));
		return Source;
	};
	UMaterialInterface* Finish = Gate->GetStaticMaterials()[0].MaterialInterface;
	Gate->GetStaticMaterials()[0].MaterialInterface = nullptr;
	UStaticMeshComponent* Incomplete = Spawn();
	AcSharedFortifications::Attach(*Incomplete, 0x01001117);
	TestNull(TEXT("Incomplete family leaves tower native"), Incomplete->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	Gate->GetStaticMaterials()[0].MaterialInterface = Finish;
	for (uint32 Identity : {0x01001117u, 0x01001130u, 0x03EB0000u, 0x01001201u})
	{
		UStaticMeshComponent* Source = Spawn();
		AcSharedFortifications::Attach(*Source, Identity);
		AcSharedFortifications::Attach(*Source, Identity);
		UAcHoltburgPresentationComponent* Owner = Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Replacement owner"), Owner)) { continue; }
		TestEqual(TEXT("Repeated attachment is idempotent"), Owner->Additions.Num(), Identity == 0x01001117 ? 3 : 1);
		Owner->UpdateAdditions(true);
		UStaticMeshComponent* Shell = Owner->Additions[0];
		TestTrue(TEXT("Native transform retained"), Shell->GetComponentTransform().Equals(Source->GetComponentTransform()));
		TestEqual(TEXT("Camera query enabled"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestEqual(TEXT("Player ignores authored geometry"), Shell->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		TestTrue(TEXT("Native collision mesh retained"), Source->GetStaticMesh() == Original);
		Owner->Present(true);
		ExpectCameraBodies(*this, *Source->GetOwner());
		// A light slot anchored on the replaced shell shows with its replacement (#3640).
		TestFalse(TEXT("Replaced shell hidden"), Source->IsVisible());
		TestTrue(TEXT("Replaced shell drawn by its replacement"), UAcHoltburgPresentationComponent::IsDrawn(*Source));
		Owner->UpdateAdditions(false);
		TestFalse(TEXT("Hidden replacement draws nothing"), UAcHoltburgPresentationComponent::IsDrawn(*Source));
		TestEqual(TEXT("Classic disables authored collision"), Shell->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		Owner->DestroyComponent();
		TestFalse(TEXT("Stream-out retires additions"), Shell->IsRegistered());
	}
	// Fixture housing/flame follow the existing light without adding a light.
	UStaticMeshComponent* TorchSource = Spawn();
	UAcAuthoredPropComponent::Attach(*TorchSource, 0x020001E5);
	UAcAuthoredPropComponent* Torch = TorchSource->GetOwner()->FindComponentByClass<UAcAuthoredPropComponent>();
	if (TestNotNull(TEXT("Torch owner"), Torch))
	{
		for (const TCHAR* Name : {TEXT("wood"), TEXT("iron"), TEXT("twine"), TEXT("flame")})
		{
			LoadObject<UStaticMesh>(nullptr, *(FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_")) + Name));
		}
		if (TestTrue(TEXT("Torch bundle loads"), Torch->LoadParts()))
		{
			TestTrue(TEXT("Torch mounting offset retained"), Torch->Parts[0]->GetRelativeLocation().Equals(FVector(0, -18.4, -35.5)));
			UPointLightComponent* Light = NewObject<UPointLightComponent>(TorchSource->GetOwner());
			TorchSource->GetOwner()->AddInstanceComponent(Light);
			Light->RegisterComponent();
			Light->SetIntensity(100.f);
			Torch->UpdateFortFixture(true, true);
			TestTrue(TEXT("Lit authored flame visible"), Torch->Parts[3]->IsVisible());
			Light->SetVisibility(false);
			Torch->UpdateFortFixture(true, true);
			TestFalse(TEXT("Unlit authored flame hidden"), Torch->Parts[3]->IsVisible());
			Light->SetVisibility(true);
			Torch->UpdateFortFixture(true, false);
			TestFalse(TEXT("Classic Effects hides authored flame"), Torch->Parts[3]->IsVisible());
			Torch->Restore();
			TestEqual(TEXT("Restored housing cannot block camera"), Torch->Parts[0]->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		}
	}
	// Fort brazier keeps glowing coals under Effects Original while hiding its authored flame (#10587).
	UStaticMeshComponent* BrazierSource = Spawn();
	UAcAuthoredPropComponent::Attach(*BrazierSource, 0x0200034C);
	UAcAuthoredPropComponent* Brazier = BrazierSource->GetOwner()->FindComponentByClass<UAcAuthoredPropComponent>();
	if (TestNotNull(TEXT("Brazier owner"), Brazier))
	{
		Brazier->PrepareAssets();
		FlushAsyncLoading();
		if (TestTrue(TEXT("Fort brazier bundle loads"), Brazier->PrepareAssets() && Brazier->LoadParts()))
		{
			UPointLightComponent* Light = NewObject<UPointLightComponent>(BrazierSource->GetOwner());
			BrazierSource->GetOwner()->AddInstanceComponent(Light);
			Light->RegisterComponent();
			Light->SetIntensity(100.f);
			auto CheckHeat = [&](float Expected, const TCHAR* Label)
			{
				TestTrue(TEXT("Fort brazier creates heat materials"), !Brazier->HeatMaterials.IsEmpty());
				for (UMaterialInstanceDynamic* Material : Brazier->HeatMaterials)
				{
					float Heat = -1.f;
					Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("HeatEnabled")), Heat);
					TestEqual(Label, Heat, Expected);
				}
			};
			Brazier->UpdateFortFixture(true, true);
			TestTrue(TEXT("Fort brazier flame visible with Effects Remastered"), Brazier->Parts[3]->IsVisible());
			CheckHeat(1.f, TEXT("Fort brazier coals glow with Effects Remastered"));
			Brazier->UpdateFortFixture(true, false);
			TestFalse(TEXT("Fort brazier flame hidden with Effects Original"), Brazier->Parts[3]->IsVisible());
			CheckHeat(1.f, TEXT("Fort brazier coals keep glowing with Effects Original"));
			Light->SetIntensity(0.f);
			Brazier->UpdateFortFixture(true, false);
			TestFalse(TEXT("Unlit fort brazier hides flame"), Brazier->Parts[3]->IsVisible());
			CheckHeat(0.f, TEXT("Unlit fort brazier stays dark"));
			Light->SetIntensity(100.f);
			Brazier->Restore();
			CheckHeat(0.f, TEXT("Classic restores fort brazier coals to dark"));
		}
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
