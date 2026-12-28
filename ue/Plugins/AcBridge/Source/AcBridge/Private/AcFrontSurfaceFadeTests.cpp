#include "AcEffectsDomain.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcRuntimeSkeletalMesh.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFrontSurfaceFadeTest,
	"Mattekar.Rendering.FrontSurfaceFade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static float FadeParameter(const UMaterialInterface* Material, const TCHAR* Name)
{
	float Value = -1.0f;
	if (Material)
	{
		Material->GetScalarParameterValue(FMaterialParameterInfo(Name), Value);
	}
	return Value;
}

static const UMaterial* BoundBase(UStaticMeshComponent& Mesh)
{
	UMaterialInterface* Bound = Mesh.GetMaterial(0);
	return Bound ? Bound->GetBaseMaterial() : nullptr;
}

// A camera fade and a steady translucency draw the runtime-content slot through its front-surface twin
// with the object's custom-depth stencil; a portal ramp starting on top goes back to the dither; the end of
// the fade restores the material and the component's custom depth.
bool FAcFrontSurfaceFadeTest::RunTest(const FString&)
{
	UMaterialInterface* Opaque = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentOpaque.M_RuntimeContentOpaque"));
	UMaterialInterface* Dither = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentSurfaceDissolve.M_RuntimeContentSurfaceDissolve"));
	UMaterialInterface* Front = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentSurfaceDissolveFront.M_RuntimeContentSurfaceDissolveFront"));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Runtime opaque master"), Opaque) || !TestNotNull(TEXT("Dither twin"), Dither) ||
		!TestNotNull(TEXT("Front-surface twin"), Front) || !TestNotNull(TEXT("Cube"), Cube))
	{
		return false;
	}
	TestEqual(TEXT("The twin is translucent"), Front->GetBlendMode(), BLEND_Translucent);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World))
	{
		return false;
	}
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
	Actor->AddInstanceComponent(Mesh);
	Actor->SetRootComponent(Mesh);
	Mesh->SetStaticMesh(Cube);
	Mesh->RegisterComponent();
	UMaterialInstanceDynamic* Original = UMaterialInstanceDynamic::Create(Opaque, Actor);
	Mesh->SetMaterial(0, Original);

	constexpr uint32 ObjectId = 42;
	UAcEffectsDomain* Effects = NewObject<UAcEffectsDomain>();

	// Another object already fading, whose id shares 42's remainder: the two must not share a stencil.
	constexpr uint32 OtherId = 42 + 254 * 3;
	AActor* Other = World->SpawnActor<AActor>();
	UStaticMeshComponent* OtherMesh = NewObject<UStaticMeshComponent>(Other);
	Other->AddInstanceComponent(OtherMesh);
	Other->SetRootComponent(OtherMesh);
	OtherMesh->SetStaticMesh(Cube);
	OtherMesh->RegisterComponent();
	OtherMesh->SetMaterial(0, UMaterialInstanceDynamic::Create(Opaque, Other));
	Effects->CameraDissolveHold.Add(OtherId, 0.5f);
	Effects->ApplyMeshDissolve(OtherId, Other, 0.5f);

	Effects->CameraDissolveHold.Add(ObjectId, 0.5f);
	Effects->ApplyMeshDissolve(ObjectId, Actor, 0.5f);
	const int32 Stencil = Mesh->CustomDepthStencilValue;
	TestTrue(TEXT("A camera fade draws the front-surface twin"), BoundBase(*Mesh) == Front->GetBaseMaterial());
	TestEqual(TEXT("It fades by the hold"), FadeParameter(Mesh->GetMaterial(0), TEXT("AcDissolve")), 0.5f);
	TestTrue(TEXT("The component writes custom depth"), Mesh->bRenderCustomDepth);
	TestTrue(TEXT("With a stencil of its own"), Stencil > 0 && Stencil != OtherMesh->CustomDepthStencilValue);
	TestEqual(TEXT("The twin tests against it"), FadeParameter(Mesh->GetMaterial(0), TEXT("FadeStencil")),
		static_cast<float>(Stencil));
	TestEqual(TEXT("A camera fade keeps the full shadow"), FadeParameter(Mesh->GetMaterial(0), TEXT("ShadowDissolve")), 0.0f);

	Effects->TranslucencyHold.Add(ObjectId, 0.7f);
	Effects->ApplyMeshDissolve(ObjectId, Actor, 0.7f);
	TestTrue(TEXT("A steady translucency draws the front-surface twin"), BoundBase(*Mesh) == Front->GetBaseMaterial());
	TestEqual(TEXT("Its shadow follows its own translucency"),
		FadeParameter(Mesh->GetMaterial(0), TEXT("ShadowDissolve")), 0.7f);

	// A mesh kept out of the main pass (a Remastered creature's hidden Local driver) takes the fade but writes no
	// custom depth: its surface in front of the drawn replacement would cut holes in a see-through body.
	constexpr uint32 HiddenId = 7;
	AActor* Hidden = World->SpawnActor<AActor>();
	UStaticMeshComponent* HiddenMesh = NewObject<UStaticMeshComponent>(Hidden);
	Hidden->AddInstanceComponent(HiddenMesh);
	Hidden->SetRootComponent(HiddenMesh);
	HiddenMesh->SetStaticMesh(Cube);
	HiddenMesh->RegisterComponent();
	HiddenMesh->SetMaterial(0, UMaterialInstanceDynamic::Create(Opaque, Hidden));
	HiddenMesh->SetRenderInMainPass(false);
	Effects->TranslucencyHold.Add(HiddenId, 0.25f);
	Effects->ApplyMeshDissolve(HiddenId, Hidden, 0.25f);
	TestFalse(TEXT("A mesh out of the main pass writes no custom depth"), HiddenMesh->bRenderCustomDepth);
	HiddenMesh->SetRenderInMainPass(true);
	Effects->ApplyMeshDissolve(HiddenId, Hidden, 0.25f);
	TestTrue(TEXT("Back in the main pass it does"), HiddenMesh->bRenderCustomDepth);

	Effects->ActorDissolveHold.Add(ObjectId, 0.8f);
	Effects->ApplyMeshDissolve(ObjectId, Actor, 0.8f);
	TestTrue(TEXT("A portal ramp draws the dither"), BoundBase(*Mesh) == Dither->GetBaseMaterial());
	TestFalse(TEXT("The dither leaves custom depth as it was"), Mesh->bRenderCustomDepth);
	TestEqual(TEXT("And the stencil"), Mesh->CustomDepthStencilValue, 0);

	Effects->ActorDissolveHold.Remove(ObjectId);
	Effects->ApplyMeshDissolve(ObjectId, Actor, 0.7f);
	TestTrue(TEXT("The ramp ends on the front surface again"), BoundBase(*Mesh) == Front->GetBaseMaterial());

	constexpr uint32 BodyScript = 0x33000001, CastScript = 0x33000002;
	TestEqual(TEXT("the body's own effect fades with it"),
		Effects->BodyEffectOpacity(ObjectId, BodyScript, BodyScript), 0.5f);
	TestEqual(TEXT("a cast on a faded body stays"), Effects->BodyEffectOpacity(ObjectId, CastScript, BodyScript), 1.0f);
	Effects->CameraDissolveHold.Remove(ObjectId);
	TestEqual(TEXT("the effect comes back with the body"),
		Effects->BodyEffectOpacity(ObjectId, BodyScript, BodyScript), 1.0f);
	Effects->TranslucencyHold.Remove(ObjectId);
	Effects->ApplyMeshDissolve(ObjectId, Actor, 0.0f);
	TestTrue(TEXT("The end of the fade restores the material"), Mesh->GetMaterial(0) == Original);
	TestFalse(TEXT("And the component's custom depth"), Mesh->bRenderCustomDepth);
	TestEqual(TEXT("And its stencil"), Mesh->CustomDepthStencilValue, 0);
	TestFalse(TEXT("Its stencil value is free again"), Effects->FrontSurfaceStencils.Contains(ObjectId));
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPartDissolveTest,
	"Mattekar.Rendering.PartDissolve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPartDissolveTest::RunTest(const FString&)
{
	UMaterialInterface* Original = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentOpaque.M_RuntimeContentOpaque"));
	if (!TestNotNull(TEXT("Runtime opaque master"), Original))
	{
		return false;
	}
	FAcRuntimeSkeletalMeshData Data;
	Data.Bones.Add({TEXT("Root"), INDEX_NONE, FTransform::Identity});
	for (int32 Part = 0; Part < 3; ++Part)
	{
		Data.Bones.Add({FName(*FString::Printf(TEXT("Part%02d"), Part)), 0, FTransform::Identity});
		const uint32 Start = static_cast<uint32>(Data.Indices.Num());
		for (const FVector3f& Position : {FVector3f(0, 0, 0), FVector3f(10, 0, 0), FVector3f(0, 10, 0)})
		{
			FAcRuntimeSkinnedVertex Vertex;
			Vertex.Position = Position + FVector3f(0.0f, 0.0f, 20.0f * Part);
			Vertex.BoneIndex = static_cast<uint16>(Part + 1);
			Data.Indices.Add(static_cast<uint32>(Data.Vertices.Add(Vertex)));
		}
		// The same surface appears on several parts, as on the core and shards of a Bind Stone.
		Data.Sections.Add({0x08000010u, Start, 3u, Part, Part});
	}
	const TArray<UMaterialInterface*> Materials{Original, Original, Original};
	USkeleton* Skeleton = nullptr;
	FString Error;
	USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::Build(Data, Materials, Skeleton, Error);
	if (!TestNotNull(*Error, Mesh))
	{
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ASkeletalMeshActor* Actor = World->SpawnActor<ASkeletalMeshActor>();
	USkeletalMeshComponent* Component = Actor->GetSkeletalMeshComponent();
	Component->SetSkeletalMesh(Mesh);
	Component->ShowMaterialSection(2, INDEX_NONE, false, 0);

	constexpr uint32 ObjectId = 42;
	UAcEffectsDomain* Effects = NewObject<UAcEffectsDomain>();
	UAcEffectsDomain::FAcPartDissolve& Parts = Effects->PartDissolveHold.Add(ObjectId);
	Parts.Component = Component;
	Parts.Slots.Add(1, 1.0f);
	Parts.Slots.Add(2, 1.0f);
	Effects->ApplyMeshDissolve(ObjectId, Actor, 0.0f);
	TestTrue(TEXT("The base section still draws"), Component->IsMaterialSectionShown(0, 0));
	TestFalse(TEXT("A fully transparent shard has no draw"), Component->IsMaterialSectionShown(1, 0));

	Parts.Slots[1] = 0.5f;
	Effects->ApplyMeshDissolve(ObjectId, Actor, 0.0f);
	TestTrue(TEXT("The shard draws again during its fade"), Component->IsMaterialSectionShown(1, 0));
	TestEqual(TEXT("The fade follows the part sample"), FadeParameter(Component->GetMaterial(1), TEXT("AcDissolve")), 0.5f);
	TestTrue(TEXT("The base keeps its material"), Component->GetMaterial(0) == Original);

	Effects->ApplyMeshDissolve(ObjectId, Actor, 0.25f);
	TestEqual(TEXT("A whole-object fade still reaches the base"), FadeParameter(Component->GetMaterial(0), TEXT("AcDissolve")), 0.25f);
	TestEqual(TEXT("The stronger part fade still wins"), FadeParameter(Component->GetMaterial(1), TEXT("AcDissolve")), 0.5f);
	Parts.Slots.Remove(1);
	Effects->ApplyMeshDissolve(ObjectId, Actor, 0.0f);
	TestTrue(TEXT("An opaque shard gets its material back"), Component->GetMaterial(1) == Original);
	Effects->PartDissolveHold.Reset();
	Effects->ApplyMeshDissolve(ObjectId, Actor, 0.0f);
	TestFalse(TEXT("A section already hidden by its owner stays hidden"), Component->IsMaterialSectionShown(2, 0));
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
