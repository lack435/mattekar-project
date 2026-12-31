#include "AcHoltburgPresentationComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcCameraDomain.h"
#include "AcCragstoneStructures.h"
#include "AcRuntimeStaticMesh.h"
#include "AcTownDecorationLoadTestHelpers.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "PhysicsEngine/BodySetup.h"
#include "Util/AcMeshCollision.h"

// The camera's own walk (AcCameraDomain, AcBridgeSubsystemPicking): trace ECC_Camera against render
// triangles and step past every hit IsOpaqueCameraBlocker rejects. Null when nothing stops the ray.
static const UPrimitiveComponent* PresentationCameraFirstBlocker(const UWorld& World, const FVector& Start, const FVector& End)
{
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcPresentationCameraCollisionTest), true);
	Query.bReturnFaceIndex = true;
	const FVector Direction = (End - Start).GetSafeNormal();
	FVector From = Start;
	for (int32 Step = 0; Step < 16; ++Step)
	{
		FHitResult Hit;
		if (!World.LineTraceSingleByChannel(Hit, From, End, ECC_Camera, Query))
		{
			return nullptr;
		}
		if (AcUtil::IsOpaqueCameraBlocker(Hit))
		{
			return Hit.GetComponent();
		}
		From = Hit.Location + Direction;
	}
	return nullptr;
}

// One-sided 200 cm square in the YZ plane facing -X, so a ray from +X reaches its back face.
static UStaticMesh* CreatePresentationCameraWall()
{
	FAcRuntimeStaticMeshData Data;
	FAcRuntimeStaticMeshSection& Section = Data.Sections.AddDefaulted_GetRef();
	Section.SurfaceId = 0x08000001u;
	Section.IndexCount = 6;
	for (const FVector2f& Corner : {FVector2f(-100, -100), FVector2f(100, -100), FVector2f(100, 100), FVector2f(-100, 100)})
	{
		FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
		Vertex.Position = FVector3f(0.0f, Corner.X, Corner.Y);
		Vertex.Normal = FVector3f(-1.0f, 0.0f, 0.0f);
		Vertex.Uv = FVector2f(0.0f, 0.0f);
	}
	Data.Indices = {0, 2, 1, 0, 3, 2};
	FString Error;
	return FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, UMaterial::GetDefaultMaterial(MD_Surface), Error);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPresentationCameraCollisionTest,
	"Mattekar.Rendering.Presentation.CameraCollision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPresentationCameraCollisionTest::RunTest(const FString& Parameters)
{
	UStaticMesh* Wall = CreatePresentationCameraWall();
	if (!TestNotNull(TEXT("Transient wall mesh builds"), Wall)) { return false; }
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(Wall);
	AcUtil::EnableCameraCollision(Source);
	Source->RegisterComponent();
	// Along the ray from +X: an opted-out piece at 200, the native source at 0, the replacement half a
	// centimetre behind it (an authored surface laid on the native one, like the Cragstone hall's
	// ceiling: the camera's walk steps a centimetre past each rejected hit), and a piece whose owner
	// cleared the default body without opting out at -600.
	UStaticMeshComponent* OptedOut = UAcHoltburgPresentationComponent::AddMesh(*Source, *Source, Wall, EAcPresentationLighting::RetainSource, NAME_None,
		FTransform(FVector(200, 0, 0)));
	UStaticMeshComponent* Replacement = UAcHoltburgPresentationComponent::AddMesh(*Source, *Source, Wall, EAcPresentationLighting::RetainSource, NAME_None,
		FTransform(FVector(-0.5, 0, 0)));
	UStaticMeshComponent* Forgotten = UAcHoltburgPresentationComponent::AddMesh(*Source, *Source, Wall, EAcPresentationLighting::RetainSource, NAME_None,
		FTransform(FVector(-600, 0, 0)));
	if (!TestNotNull(TEXT("Additions created"), OptedOut) || !Replacement || !Forgotten) { World->DestroyWorld(false); return false; }
	TestEqual(TEXT("An addition answers the camera by default"), Replacement->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
	TestEqual(TEXT("An addition adds no gameplay collision"), Replacement->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
	TestEqual(TEXT("An undrawn addition has no query body"), Replacement->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	AcUtil::OptOutOfCameraCollision(*OptedOut);
	Forgotten->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
	UAcHoltburgPresentationComponent::ReplaceSource(*Source, nullptr, EAcPresentationLighting::RetainSource);
	UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Presentation owner"), Owner)) { World->DestroyWorld(false); return false; }
	const FVector RayStart(500, 0, 0);
	const FVector RayEnd(-1000, 0, 0);

	// Remastered, as the owner's tick applies it: the source hides and leaves camera queries, and
	// the additions draw.
	AddExpectedMessagePlain(TEXT("has no camera body and no opt-out"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	Source->SetVisibility(false, false);
	AcUtil::ReleaseSourceCamera(*Source, Owner->bSourceBlockedCamera);
	Owner->bApplied = true;
	Source->SetCustomPrimitiveDataFloat(3, 0.75f);
	Owner->UpdateAdditions(true);
	TestEqual(TEXT("A drawn addition enables its camera query"), Replacement->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	TestEqual(TEXT("The hidden source leaves camera queries"), Source->GetCollisionResponseToChannel(ECC_Camera), ECR_Ignore);
	TestEqual(TEXT("The hidden source keeps weather shelter"), Source->GetCollisionResponseToChannel(ECC_GameTraceChannel1), ECR_Block);
	TestTrue(TEXT("The camera stops at the replacement laid on the hidden source, past the opt-out"),
		PresentationCameraFirstBlocker(*World, RayStart, RayEnd) == Replacement);
	TestFalse(TEXT("A drawn addition owns a camera body"), AcUtil::LacksCameraBody(*Replacement));
	TestFalse(TEXT("An explicit opt-out is not a gap"), AcUtil::LacksCameraBody(*OptedOut));
	TestFalse(TEXT("A hidden source is not a gap"), AcUtil::LacksCameraBody(*Source));
	TestTrue(TEXT("A cleared body without an opt-out is a gap"), AcUtil::LacksCameraBody(*Forgotten));


	// The wall finish can start presenting before an asynchronous foundation mesh arrives.
	// Both its drawing and unchanged source CPD must catch up on the next presentation pass.
	UStaticMeshComponent* Late = UAcHoltburgPresentationComponent::AddMesh(*Source, *Source, Wall, EAcPresentationLighting::RetainSource, NAME_None,
		FTransform(FVector(-800, 0, 0)));
	UPointLightComponent* LateLight = Owner->AddFixtureLight(*Source, FVector(0, 0, 100), FLinearColor::White);
	if (!TestNotNull(TEXT("Late mesh"), Late) || !TestNotNull(TEXT("Late light"), LateLight))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestFalse(TEXT("Late mesh starts hidden"), Late->IsVisible());
	TestFalse(TEXT("Late fixture starts hidden"), LateLight->IsVisible());
	Owner->UpdateAdditions(true);
	TestTrue(TEXT("Late mesh draws without a rendition transition"), Late->IsVisible());
	TestTrue(TEXT("Late fixture draws without a rendition transition"), LateLight->IsVisible());
	TestEqual(TEXT("Late mesh enables its camera query"), Late->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	TestTrue(TEXT("Late mesh receives unchanged source primitive data"),
		Late->GetCustomPrimitiveData().Data.IsValidIndex(3) && Late->GetCustomPrimitiveData().Data[3] == 0.75f);

	// Classic: the additions stop drawing and stop answering the camera; the source is native again.
	Owner->Restore();
	Owner->UpdateAdditions(false);
	TestTrue(TEXT("Classic redraws the source"), Source->IsVisible());
	TestFalse(TEXT("Classic hides the late mesh"), Late->IsVisible());
	TestFalse(TEXT("Classic hides the late light"), LateLight->IsVisible());
	TestEqual(TEXT("Classic disables the late camera query"), Late->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	TestEqual(TEXT("Classic restores the source's camera response"), Source->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
	TestEqual(TEXT("An undrawn addition drops its query"), Replacement->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	TestTrue(TEXT("Classic hands the camera back to the native source"),
		PresentationCameraFirstBlocker(*World, RayStart, RayEnd) == Source);

	// A camera proxy keeps blocking while hidden; that is the one way a hidden mesh stops the camera.
	Source->ComponentTags.Add(AcUtil::CameraProxyTag);
	Source->SetVisibility(false, false);
	bool bProxyReleased = false;
	AcUtil::ReleaseSourceCamera(*Source, bProxyReleased);
	TestFalse(TEXT("A camera proxy is never released"), bProxyReleased);
	TestTrue(TEXT("A tagged camera proxy blocks while hidden"), PresentationCameraFirstBlocker(*World, RayStart, RayEnd) == Source);
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcThinDressingCameraTest,
	"Mattekar.Rendering.Presentation.CameraThinDressing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcThinDressingCameraTest::RunTest(const FString& Parameters)
{
	const FSoftObjectPath Roots(TEXT("/Game/Mattekar/Rendition/WorldArt/HangingRoots/vault-roots/StaticMeshes/vault-roots.vault-roots"));
	const FSoftObjectPath Fin(TEXT("/Game/Mattekar/Rendition/WorldArt/SpottedFans/Plants/SM_JadeFin.SM_JadeFin"));
	const TSharedPtr<FStreamableHandle> Prepared = LoadTownDecorationForTest(*this, {Roots, Fin}, TEXT("Thin dressing"));
	if (!Prepared)
	{
		return false;
	}
	UStaticMeshComponent* Cell = NewObject<UStaticMeshComponent>();
	UHierarchicalInstancedStaticMeshComponent* Scenery = NewObject<UHierarchicalInstancedStaticMeshComponent>();
	Cell->SetStaticMesh(Cast<UStaticMesh>(Roots.ResolveObject()));
	Scenery->SetStaticMesh(Cast<UStaticMesh>(Fin.ResolveObject()));
	UStaticMeshComponent* const Components[] = {Cell, Scenery};
	for (UStaticMeshComponent* Mesh : Components)
	{
		AcUtil::EnableCameraCollision(Mesh);
		TestEqual(TEXT("The camera passes the dressing"), Mesh->GetCollisionResponseToChannel(ECC_Camera), ECR_Ignore);
		TestFalse(TEXT("The opt-out is intentional"), AcUtil::LacksCameraBody(*Mesh));
		TestEqual(TEXT("Weather keeps its body"), Mesh->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestEqual(TEXT("Weather still queries the mesh"), Mesh->GetCollisionResponseToChannel(ECC_GameTraceChannel1), ECR_Block);
		TestEqual(TEXT("No player collision"), Mesh->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
	}
	Cell->SetStaticMesh(CreatePresentationCameraWall());
	AcUtil::EnableCameraCollision(Cell);
	TestEqual(TEXT("A wall still blocks"), Cell->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
	TestFalse(TEXT("No stale opt-out"), Cell->ComponentHasTag(AcUtil::NoCameraCollisionTag));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPassablePlacementCameraTest,
	"Mattekar.Rendering.Presentation.PassablePlacementCamera",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPassablePlacementCameraTest::RunTest(const FString& Parameters)
{
	UStaticMesh* Mesh = CreatePresentationCameraWall();
	if (!TestNotNull(TEXT("Test surface"), Mesh)) { return false; }
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UInstancedStaticMeshComponent* Plant = NewObject<UInstancedStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Plant);
	Plant->SetStaticMesh(Mesh);
	Plant->ComponentTags.Add(AcUtil::PassablePlacementTag);
	AcUtil::EnableCameraCollision(Plant);
	Plant->RegisterComponent();
	for (int32 Layer = 0; Layer < 20; ++Layer)
	{
		Plant->AddInstance(FTransform(FVector(390 - 10 * Layer, 0, 0)));
		// Separate placements outnumber the ray's 16 rejected-face retries.
		UStaticMeshComponent* Shrub = NewObject<UStaticMeshComponent>(Actor);
		Shrub->SetStaticMesh(Mesh);
		Shrub->SetWorldLocation(FVector(190 - 8 * Layer, 0, 0));
		Shrub->ComponentTags.Add(AcUtil::PassablePlacementTag);
		AcUtil::EnableCameraCollision(Shrub);
		Shrub->RegisterComponent();
	}
	UAcCameraDomain* Camera = NewObject<UAcCameraDomain>();
	const FVector Pivot(400, 0, 0);
	const FVector Desired(-200, 0, 0);
	FVector Rest = Desired;
	TestTrue(TEXT("The plant still answers shared sight queries"),
		PresentationCameraFirstBlocker(*World, Pivot, Desired) == Plant);
	TestFalse(TEXT("No ray hit or initial overlap pulls in the camera"),
		Camera->ResolveCollision(World, Pivot, Desired, nullptr, Rest, 25.0f, 15.0f, 0.0f));
	TestEqual(TEXT("Full arm"), Rest, Desired);

	AActor* Solid = World->SpawnActor<AActor>();
	UStaticMeshComponent* Wall = NewObject<UStaticMeshComponent>(Solid);
	Solid->SetRootComponent(Wall);
	Wall->SetStaticMesh(Mesh);
	AcUtil::EnableCameraCollision(Wall);
	Wall->RegisterComponent();
	TestTrue(TEXT("A wall behind a batch and 20 individual plants stops the ray without a sweep"),
		Camera->ResolveCollision(World, Pivot, Desired, nullptr, Rest, 0.0f, 15.0f, 0.0f));
	TestEqual(TEXT("Ray reaches the wall"), Rest.X, 15.0, 1.0);
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWallClothCameraTest,
	"Mattekar.Rendering.Presentation.CameraWallCloth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWallClothCameraTest::RunTest(const FString& Parameters)
{
	// #9780: a camera the wall stops must not come to rest behind the cloth hung on that wall.
	const FSoftObjectPath Path(TEXT("/Game/Mattekar/Rendition/WorldArt/AcademyBanner/academy-hanging-banner/StaticMeshes/academy-hanging-banner.academy-hanging-banner"));
	const TSharedPtr<FStreamableHandle> Prepared = LoadTownDecorationForTest(*this, {Path}, TEXT("Wall cloth"));
	UStaticMesh* WallMesh = CreatePresentationCameraWall();
	if (!Prepared || !TestNotNull(TEXT("Wall mesh"), WallMesh)) { return false; }
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	const auto Place = [World](UStaticMesh* Mesh, const FTransform& Transform)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Component);
		Component->SetStaticMesh(Mesh);
		Component->SetWorldTransform(Transform);
		AcUtil::EnableCameraCollision(Component);
		Component->RegisterComponent();
		return Component;
	};
	UStaticMeshComponent* Wall = Place(WallMesh, FTransform::Identity);
	// The cloth faces +X with its pivot 12 cm off the wall, as the academy's rooms place it.
	UStaticMesh* ClothMesh = Cast<UStaticMesh>(Path.ResolveObject());
	const FBox Shape = ClothMesh->GetBoundingBox();
	const FRotator Facing(0.0, Shape.GetSize().Y < Shape.GetSize().X ? -90.0 : 0.0, 0.0);
	const FVector Middle = Facing.RotateVector(Shape.GetCenter());
	UStaticMeshComponent* Cloth = Place(ClothMesh, FTransform(Facing, FVector(12.0, -Middle.Y, -Middle.Z)));
	const double ClothFront = Cloth->Bounds.GetBox().Max.X;

	UAcCameraDomain* Camera = NewObject<UAcCameraDomain>();
	const FVector Pivot(400, 0, 0);
	const FVector Desired(-200, 0, 0);
	constexpr float Radius = 25.0f;
	constexpr float Skin = 15.0f;
	FVector Rest = Desired;
	TestTrue(TEXT("The wall stops the camera"), Camera->ResolveCollision(World, Pivot, Desired, nullptr, Rest, Radius, Skin, 0.0f));
	TestTrue(*FString::Printf(TEXT("It rests in front of the cloth (%.1f, cloth reaches %.1f)"), Rest.X, ClothFront),
		Rest.X > ClothFront && Rest.X < ClothFront + 40.0);

	// Hidden, as Original View leaves it, the cloth stands in nobody's view.
	Cloth->SetVisibility(false);
	Camera->ResolveCollision(World, Pivot, Desired, nullptr, Rest, Radius, Skin, 0.0f);
	TestEqual(TEXT("With no cloth drawn it rests at the wall"), Rest.X, static_cast<double>(Radius), 1.0);
	Cloth->SetVisibility(true);

	// Coming onto the cloth's edge the camera moves in over several frames, not in one.
	Camera->ResolveCollision(World, Pivot, Desired, nullptr, Rest, Radius, Skin, 1.0f / 60.0f);
	TestTrue(TEXT("The first frame covers part of the way"), Rest.X > Radius + 1.0 && Rest.X < ClothFront);
	for (int32 Frame = 0; Frame < 60; ++Frame)
	{
		Camera->ResolveCollision(World, Pivot, Desired, nullptr, Rest, Radius, Skin, 1.0f / 60.0f);
	}
	TestTrue(TEXT("Within a second it is in front of the cloth"), Rest.X > ClothFront);

	// The character's back to the cloth leaves less room than the pull asks for: the arm stays open.
	const FVector Close(ClothFront + 5.0, 0, 0);
	Camera->ResolveCollision(World, Close, Desired, nullptr, Rest, 10.0f, Skin, 0.0f);
	TestTrue(*FString::Printf(TEXT("The camera never reaches its pivot (%.1f of %.1f)"), Rest.X, Close.X),
		Rest.X <= Close.X - 9.9);

	Wall->SetWorldLocation(FVector(-150, 0, 0));
	Camera->ResolveCollision(World, Pivot, Desired, nullptr, Rest, Radius, Skin, 0.0f);
	TestEqual(TEXT("A cloth well in front of the wall lets it through"), Rest.X, -150.0 + Radius, 1.0);

	Wall->GetOwner()->Destroy();
	TestFalse(TEXT("A cloth alone never stops it"), Camera->ResolveCollision(World, Pivot, Desired, nullptr, Rest, Radius, Skin, 0.0f));
	TestEqual(TEXT("It takes its whole arm"), Rest, Desired);
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCragstoneHallCameraTest,
	"Mattekar.Rendering.Presentation.CragstoneHallCamera",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCragstoneHallCameraTest::RunTest(const FString& Parameters)
{
	// #2804: the hilltop hall's remastered pillars, ceiling and walls must stop the camera.
	const TSharedPtr<FStreamableHandle> Prepared = LoadTownDecorationForTest(*this,
		AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Hilltop), TEXT("Hilltop assets"));
	if (!Prepared) { return false; }
	UStaticMesh* Wall = CreatePresentationCameraWall();
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Transient wall mesh builds"), Wall) || !TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(Wall);
	AcUtil::EnableCameraCollision(Source);
	Source->RegisterComponent();
	const TArray<UStaticMeshComponent*> Parts = AcCragstoneStructures::Attach(*Source, 0x03F40000);
	UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestEqual(TEXT("The hall attaches one authored mesh"), Parts.Num(), 1) ||
		!TestNotNull(TEXT("Presentation owner"), Owner))
	{
		World->DestroyWorld(false);
		return false;
	}
	Source->SetVisibility(false, false);
	Owner->UpdateAdditions(true);
	UStaticMeshComponent* Hall = Parts[0];
	ExpectCameraBodies(*this, *Actor);
	// From inside the hall: up through the ceiling, and out through the walls and pillars. A doorway
	// may open on one side, so three of the four horizontal rays must stop at the hall.
	const FBox Bounds = Hall->Bounds.GetBox();
	const FVector Inside = Bounds.GetCenter();
	const double Reach = Bounds.GetExtent().GetMax() * 3.0;
	TestTrue(TEXT("The hall's ceiling stops the camera"),
		PresentationCameraFirstBlocker(*World, Inside, Inside + FVector::UpVector * Reach) == Hall);
	int32 Stopped = 0;
	for (const FVector& Direction : {FVector::ForwardVector, -FVector::ForwardVector, FVector::RightVector, -FVector::RightVector})
	{
		Stopped += PresentationCameraFirstBlocker(*World, Inside, Inside + Direction * Reach) == Hall ? 1 : 0;
	}
	TestTrue(*FString::Printf(TEXT("The hall's walls stop the camera (%d of 4 sides)"), Stopped), Stopped >= 3);
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPresentationCameraCoreTest,
	"Mattekar.Rendering.Presentation.CameraCore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPresentationCameraCoreTest::RunTest(const FString& Parameters)
{
	UStaticMesh* Mesh = CreatePresentationCameraWall();
	if (!TestNotNull(TEXT("Core probe mesh"), Mesh)) { return false; }
	UBodySetup* Body = Mesh->GetBodySetup();
	if (!TestNotNull(TEXT("Core body"), Body)) { return false; }
	Body->AggGeom.EmptyElements();
	FKSphylElem& Core = Body->AggGeom.SphylElems.AddDefaulted_GetRef();
	Core.Radius = 25.0f;
	Core.Length = 100.0f;
	Body->CollisionTraceFlag = CTF_UseSimpleAsComplex;
	Body->InvalidatePhysicsData();
	Body->CreatePhysicsMeshes();
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Core preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Component);
	Component->SetStaticMesh(Mesh);
	AcUtil::EnableCameraCollision(Component);
	Component->RegisterComponent();
	// Reconciliation must preserve the saved core even on an already registered component.
	AcUtil::EnableCameraCollision(Component);
	TestEqual(TEXT("Saved core mode survives reconciliation"), Body->CollisionTraceFlag.GetValue(), CTF_UseSimpleAsComplex);
	TestEqual(TEXT("Core adds no gameplay body"), Component->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
	TestTrue(TEXT("Complex camera ray stops at core"),
		PresentationCameraFirstBlocker(*World, FVector(200, 0, 0), FVector(-200, 0, 0)) == Component);
	TestNull(TEXT("Camera passes through outer render branches"),
		PresentationCameraFirstBlocker(*World, FVector(200, 50, 0), FVector(-200, 50, 0)));
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcPresentationCameraCoreTest), true);
	FHitResult Hit;
	TestTrue(TEXT("Camera sphere contacts rounded core"), World->SweepSingleByChannel(Hit,
		FVector(200, 30, 0), FVector(-200, 30, 0), FQuat::Identity, ECC_Camera,
		FCollisionShape::MakeSphere(10.0f), Query));
	TestFalse(TEXT("Camera sphere passes through outer render branches"), World->SweepSingleByChannel(Hit,
		FVector(200, 50, 0), FVector(-200, 50, 0), FQuat::Identity, ECC_Camera,
		FCollisionShape::MakeSphere(10.0f), Query));
	// A plant with no trunk saves an empty core (AcFoliageCameraCore): it stays empty, and the camera passes.
	Body->AggGeom.EmptyElements();
	Body->InvalidatePhysicsData();
	Body->CreatePhysicsMeshes();
	AcUtil::EnableCameraCollision(Component);
	TestEqual(TEXT("An empty saved core survives reconciliation"), Body->CollisionTraceFlag.GetValue(), CTF_UseSimpleAsComplex);
	TestNull(TEXT("Camera passes through a plant with an empty core"),
		PresentationCameraFirstBlocker(*World, FVector(200, 0, 0), FVector(-200, 0, 0)));
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
// A 200 cm sheet at z = 30 and a 20 cm beam at z = 0, either one ceiling or two hide assembly slots.
static UStaticMesh* CreatePresentationBeamedCeiling(uint32 PaintedSheet = 0)
{
	FAcRuntimeStaticMeshData Data;
	const auto AddQuad = [&Data](float HalfX, float HalfY, float Z)
	{
		const uint32 First = Data.Vertices.Num();
		for (const FVector2f& Corner : {FVector2f(-HalfX, -HalfY), FVector2f(HalfX, -HalfY), FVector2f(HalfX, HalfY), FVector2f(-HalfX, HalfY)})
		{
			FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
			Vertex.Position = FVector3f(Corner.X, Corner.Y, Z);
			Vertex.Normal = FVector3f(0.0f, 0.0f, -1.0f);
			Vertex.Uv = FVector2f(0.0f, 0.0f);
		}
		Data.Indices.Append({First, First + 1, First + 2, First, First + 2, First + 3});
	};
	AddQuad(10.0f, 100.0f, 0.0f);
	AddQuad(100.0f, 100.0f, 30.0f);
	if (PaintedSheet)
	{
		Data.Sections.Add(FAcRuntimeStaticMeshSection{0x08000568u, 0, 6});
		Data.Sections.Add(FAcRuntimeStaticMeshSection{PaintedSheet, 6, 6});
	}
	else
	{
		Data.Sections.Add(FAcRuntimeStaticMeshSection{0x08000001u, 0, 12});
	}
	FString Error;
	return FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, UMaterial::GetDefaultMaterial(MD_Surface), Error);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPaintedHideCameraTest,
	"Mattekar.Rendering.Presentation.CameraPaintedHide",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPaintedHideCameraTest::RunTest(const FString& Parameters)
{
	// The main hide and the banded awning hang open. The big tent's wall encloses the player.
	for (const uint32 PaintedSheet : {0x080005D5u, 0x0800070Au, 0x08001414u})
	{
		UStaticMesh* Assembly = CreatePresentationBeamedCeiling(PaintedSheet);
		if (!TestNotNull(TEXT("Two-section hide assembly"), Assembly))
		{
			return false;
		}
		UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
		if (!TestNotNull(TEXT("Preview world"), World))
		{
			return false;
		}
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Assembly);
		AcUtil::EnableCameraCollision(Source);
		Source->RegisterComponent();
		const FVector Above(60, 0, 100);
		const FVector Below(60, 0, -100);
		TestTrue(TEXT("The sheet initially blocks"), PresentationCameraFirstBlocker(*World, Above, Below) == Source);
		Source->ComponentTags.Add(TEXT("StretchedHideBound"));
		const bool bWall = PaintedSheet == 0x08001414u;
		TestEqual(TEXT("Only a wall stops the camera once bound"),
			PresentationCameraFirstBlocker(*World, Above, Below) == Source, bWall);
		TestTrue(TEXT("The beam still stops the camera behind the sheet"),
			PresentationCameraFirstBlocker(*World, FVector(0, 0, 100), FVector(0, 0, -100)) == Source);
		TestTrue(TEXT("The sheet still shelters from weather"), World->LineTraceTestByChannel(Above, Below,
			ECC_GameTraceChannel1, FCollisionQueryParams(SCENE_QUERY_STAT(AcPaintedHideCamera), true)));
		World->DestroyWorld(false);
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBeamedCeilingCameraCoreTest,
	"Mattekar.Rendering.Presentation.BeamedCeilingCameraCore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBeamedCeilingCameraCoreTest::RunTest(const FString& Parameters)
{
	// #4401: a camera rising under a beamed ceiling met each beam, then the boards between them, and
	// popped at every beam it passed. With its bounds as camera core the ceiling is one flat soffit.
	UStaticMesh* Ceiling = CreatePresentationBeamedCeiling();
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Beamed ceiling builds"), Ceiling) || !TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Roof = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Roof);
	Roof->SetStaticMesh(Ceiling);
	AcUtil::PrepareCameraBody(*Roof);
	Roof->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Roof->RegisterComponent();
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcBeamedCeilingCameraCoreTest), true);
	const auto CeilingHeight = [World, &Query](double X)
	{
		FHitResult Hit;
		return World->LineTraceSingleByChannel(Hit, FVector(X, 0, -100), FVector(X, 0, 100), ECC_Camera, Query)
			? Hit.Location.Z : TNumericLimits<double>::Max();
	};
	TestEqual(TEXT("Without a core the camera meets the beam"), CeilingHeight(0.0), 0.0, 0.5);
	TestEqual(TEXT("Without a core the camera meets the boards beside it"), CeilingHeight(50.0), 30.0, 0.5);
	AcUtil::UseBoundsAsCameraCore(*Roof);
	TestEqual(TEXT("The core is the saved simple body"), Ceiling->GetBodySetup()->CollisionTraceFlag.GetValue(), CTF_UseSimpleAsComplex);
	TestEqual(TEXT("Under the beam the camera meets the soffit"), CeilingHeight(0.0), 0.0, 0.5);
	TestEqual(TEXT("Beside the beam the camera meets the same soffit"), CeilingHeight(50.0), 0.0, 0.5);
	// The roof's own camera preparation, on a later attach, keeps the core.
	AcUtil::PrepareCameraBody(*Roof);
	TestEqual(TEXT("Preparing the roof again keeps the core"), CeilingHeight(50.0), 0.0, 0.5);
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcArtPreviewCameraBodyTest,
	"Mattekar.Rendering.Presentation.ArtPreviewCameraBody",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcArtPreviewCameraBodyTest::RunTest(const FString& Parameters)
{
	// #4009: an art audition hides a native room's cells under collision-free copies; the hidden cells
	// must still keep the camera inside, whatever another owner does with CameraProxyTag.
	UStaticMesh* Wall = CreatePresentationCameraWall();
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Transient wall mesh builds"), Wall) || !TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Cell = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Cell);
	Cell->SetStaticMesh(Wall);
	AcUtil::EnableCameraCollision(Cell);
	Cell->RegisterComponent();
	const FVector RayStart(500, 0, 0);
	const FVector RayEnd(-500, 0, 0);
	Cell->SetHiddenInGame(true);
	TestNull(TEXT("An untagged hidden cell lets the camera through"), PresentationCameraFirstBlocker(*World, RayStart, RayEnd));
	Cell->ComponentTags.Add(AcUtil::ArtPreviewCameraBodyTag);
	TestTrue(TEXT("An auditioned hidden cell stops the camera"), PresentationCameraFirstBlocker(*World, RayStart, RayEnd) == Cell);
	bool bBlockedCamera = false;
	AcUtil::ReleaseSourceCamera(*Cell, bBlockedCamera);
	TestEqual(TEXT("A remaster's release leaves the audition's camera body"), Cell->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
	Cell->ComponentTags.Remove(AcUtil::CameraProxyTag);
	TestTrue(TEXT("An owner clearing its proxy leaves the audition's body"), PresentationCameraFirstBlocker(*World, RayStart, RayEnd) == Cell);
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
