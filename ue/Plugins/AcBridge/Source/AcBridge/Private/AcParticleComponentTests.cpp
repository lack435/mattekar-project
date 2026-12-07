#include "AcParticles.h"
#include "AcAssetLibrary.h"
#include "AcParticleMaterials.h"
#include "AcRuntimeStaticMesh.h"
#include "AcEffectsDomain.h"
#include "AcStaticParticles.h"
#include "AcParticleTestWorld.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SceneComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleComponentIndependentBirthTest,
	"Mattekar.Particles.Component.IndependentBirthRandomness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleComponentIndependentBirthTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	FAcEmitterSpec Spec = AcParticleComponentTestPrivate::MakeSingleParticleSpec();
	Spec.InitialParticles = 4;
	Spec.TotalParticles = 4;
	Spec.MinOffset = 1.0f;
	Spec.MaxOffset = 2.0f;
	Spec.ScaleRand = 0.25f;
	UAcParticleComponent* First = Fixture.CreateEmitter(Spec);
	UAcParticleComponent* Second = Fixture.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("First registered test emitter"), First) ||
		!TestNotNull(TEXT("Second registered test emitter"), Second))
	{
		return false;
	}
	TestEqual(TEXT("Local component names intentionally match"), First->GetFName(), Second->GetFName());
	TestTrue(TEXT("Emitters belong to different outers"), First->GetOuter() != Second->GetOuter());
	TestEqual(TEXT("First burst has four live slots"),
		AcParticleComponentTestPrivate::CountVisibleParticleSlots(*First), 4);
	TestEqual(TEXT("Second burst has four live slots"),
		AcParticleComponentTestPrivate::CountVisibleParticleSlots(*Second), 4);
	bool bDifferentBirths = false;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		FTransform FirstBirth = FTransform::Identity;
		FTransform SecondBirth = FTransform::Identity;
		TestTrue(TEXT("Read first birth"), First->GetParticleTransform(Index, FirstBirth));
		TestTrue(TEXT("Read second birth"), Second->GetParticleTransform(Index, SecondBirth));
		bDifferentBirths |= !FirstBirth.GetLocation().Equals(SecondBirth.GetLocation(), 0.001) ||
			!FirstBirth.GetScale3D().Equals(SecondBirth.GetScale3D(), 0.0001);
	}
	TestTrue(TEXT("Same local name under different owners does not restart the same random stream"),
		bDifferentBirths);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleComponentParentLocalBirthTest,
	"Mattekar.Particles.Component.ParentLocalBirthVectors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleComponentParentLocalBirthTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	FAcEmitterSpec Spec = AcParticleComponentTestPrivate::MakeSingleParticleSpec();
	Spec.bParentLocal = true;
	Spec.ParticleType = static_cast<int32>(EAcParticleType::LocalVelocity);
	Spec.A = FVector(1.0, 0.0, 0.0);
	UAcParticleComponent* Emitter = Fixture.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("Registered parent-local emitter"), Emitter))
	{
		return false;
	}
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.25f);
	FTransform Instance = FTransform::Identity;
	TestTrue(TEXT("Read particle before parent turn"), Emitter->GetParticleTransform(0, Instance));
	TestTrue(TEXT("Initial local velocity travels along birth +X"),
		Instance.GetLocation().Equals(FVector(25.0, 0.0, 0.0), 0.01));
	Emitter->GetOwner()->SetActorLocationAndRotation(FVector(200.0, 100.0, 50.0), FRotator(0.0, 90.0, 0.0));
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.25f);
	TestTrue(TEXT("Read particle after parent turn"), Emitter->GetParticleTransform(0, Instance));
	TestTrue(TEXT("Parent translation follows but already-born velocity does not swivel"),
		Instance.GetLocation().Equals(FVector(250.0, 100.0, 50.0), 0.01));
	TestTrue(TEXT("Fixed-facing nonrotating particle does not inherit the parent's later turn"),
		Instance.GetRotation().Equals(FQuat::Identity, 0.0001));
	Emitter->GetOwner()->SetActorLocation(FVector(400.0, 100.0, 50.0));
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.25f);
	TestTrue(TEXT("Read continuing particle"), Emitter->GetParticleTransform(0, Instance));
	TestTrue(TEXT("Birth velocity remains frozen on later frames"),
		Instance.GetLocation().Equals(FVector(475.0, 100.0, 50.0), 0.01));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleComponentWorldOffsetTest,
	"Mattekar.Particles.Component.WorldOffsetAndTravelGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleComponentWorldOffsetTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	FAcEmitterSpec Spec = AcParticleComponentTestPrivate::MakeSingleParticleSpec();
	Spec.EmitterType = 2;
	Spec.Birthrate = 1.0;
	Spec.TotalParticles = 0;
	const FVector BirthLocation(25.0, -40.0, 10.0);
	UAcParticleComponent* Emitter = Fixture.CreateEmitter(Spec, FTransform(BirthLocation));
	if (!TestNotNull(TEXT("Registered world-frozen PerMeter emitter"), Emitter))
	{
		return false;
	}
	AActor* Owner = Emitter->GetOwner();
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.1f);
	Owner->AddActorWorldOffset(FVector(60.0, 0.0, 0.0));
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.1f);
	TestEqual(TEXT("Sub-threshold travel does not emit"),
		AcParticleComponentTestPrivate::CountVisibleParticleSlots(*Emitter), 1);
	const FVector RebaseOffset(-100000.0, 200000.0, -30000.0);
	// Actor propagation invokes ApplyWorldOffset once on the root and attached emitter, as
	// a real rebase does, without moving or rebasing the editor's current world.
	Owner->ApplyWorldOffset(RebaseOffset, true);
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.1f);
	FTransform Instance = FTransform::Identity;
	TestTrue(TEXT("Read rebased world-frozen particle"), Emitter->GetParticleTransform(0, Instance));
	TestTrue(TEXT("Alive particle preserves camera-relative position across rebase"),
		Instance.GetLocation().Equals(BirthLocation + RebaseOffset, 0.02));
	TestEqual(TEXT("Rebase itself is not PerMeter travel"),
		AcParticleComponentTestPrivate::CountVisibleParticleSlots(*Emitter), 1);
	Owner->AddActorWorldOffset(FVector(50.0, 0.0, 0.0));
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.1f);
	TestEqual(TEXT("Pre-rebase travel remains accumulated: 60cm plus 50cm emits once"),
		AcParticleComponentTestPrivate::CountVisibleParticleSlots(*Emitter), 2);
	TestTrue(TEXT("Read first post-rebase birth"), Emitter->GetParticleTransform(1, Instance));
	TestTrue(TEXT("New particle starts at the rebased current parent"),
		Instance.GetLocation().Equals(BirthLocation + RebaseOffset + FVector(110.0, 0.0, 0.0), 0.02));
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.1f);
	TestEqual(TEXT("Stationary post-rebase emitter does not add a spurious burst"),
		AcParticleComponentTestPrivate::CountVisibleParticleSlots(*Emitter), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleComponentScaleAndHookTest,
	"Mattekar.Particles.Component.OwnerScaleAndRawHook",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleComponentScaleAndHookTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	FAcEmitterSpec Spec = AcParticleComponentTestPrivate::MakeSingleParticleSpec();
	Spec.bParentLocal = true;
	Spec.AcOffset = FVector(0.5, 0.25, 0.75);
	Spec.StartScale = 1.25f;
	Spec.FinalScale = 1.25f;
	const FTransform ParentTransform(FRotator(0.0, 90.0, 0.0), FVector(20.0, 30.0, 40.0), FVector(2.0));
	const FTransform PartPlacement(FVector(100.0, 0.0, 0.0));
	UAcParticleComponent* Emitter = Fixture.CreateEmitter(Spec, ParentTransform, PartPlacement);
	if (!TestNotNull(TEXT("Registered scaled-parent emitter"), Emitter))
	{
		return false;
	}
	TestTrue(TEXT("Absolute component scale is refreshed immediately, before any parent update"),
		Emitter->GetComponentScale().Equals(FVector::OneVector, 0.0001));
	FTransform Instance = FTransform::Identity;
	TestTrue(TEXT("Read scaled-parent birth"), Emitter->GetParticleTransform(0, Instance));
	// Part placement: (20,30,40) + yaw90 * (200,0,0). Raw hook: yaw90 *
	// AC-to-UE (50,-25,75), without multiplying by the owner's scale.
	TestTrue(TEXT("Owner scales part placement but not raw hook translation"),
		Instance.GetLocation().Equals(FVector(45.0, 280.0, 115.0), 0.01));
	TestTrue(TEXT("Particle geometry uses only authored particle scale"),
		Instance.GetScale3D().Equals(FVector(1.25), 0.0001));
	TestTrue(TEXT("Fixed Still particle starts at world identity under a rotated parent"),
		Instance.GetRotation().Equals(FQuat::Identity, 0.0001));
	Emitter->GetOwner()->SetActorScale3D(FVector(3.0));
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.1f);
	TestTrue(TEXT("Read particle after owner rescale"), Emitter->GetParticleTransform(0, Instance));
	TestTrue(TEXT("Updated part origin follows owner scale without inflating the birth offset"),
		Instance.GetLocation().Equals(FVector(45.0, 380.0, 115.0), 0.01));
	TestTrue(TEXT("Owner rescale does not inflate live particle geometry"),
		Instance.GetScale3D().Equals(FVector(1.25), 0.0001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticlePrimitiveMaterialsTest,
	"Mattekar.Particles.Presentation.SurfaceSlotsAndGlobalSort",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticlePrimitiveMaterialsTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	FAcParticleVisual Visual;
	FAcRuntimeStaticMeshData Data;
	TArray<UMaterialInterface*> Materials;
	for (int32 Slot = 0; Slot < 4; ++Slot)
	{
		FAcParticleSurfaceMaterials& Surface = Visual.Surfaces.AddDefaulted_GetRef();
		Surface.FullOpacity = UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), GetTransientPackage());
		Surface.Fading = UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), GetTransientPackage());
		Materials.Add(Surface.FullOpacity);
		FAcRuntimeStaticMeshSection& Section = Data.Sections.AddDefaulted_GetRef();
		Section.SurfaceId = 0x08000001u + Slot;
		Section.FirstIndex = Data.Indices.Num();
		Section.IndexCount = 3;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
			Vertex.Position = FVector3f(Corner == 1 ? 10.0f : 0.0f, Slot * 20.0f, Corner == 2 ? 10.0f : 0.0f);
			Vertex.Normal = FVector3f(0.0f, -1.0f, 0.0f);
			Vertex.Uv = FVector2f(0.0f, 0.0f);
			Data.Indices.Add(Data.Vertices.Num() - 1);
		}
	}
	FString Error;
	// Editor automation on an EditorPreview world: ownerless diagnostics, no game world to own the mesh.
	Visual.Mesh = FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, Materials, Error);
	if (!TestNotNull(*Error, Visual.Mesh.Get())) { return false; }
	UAcParticlePrimitive* First = Fixture.CreatePrimitive(Visual);
	UAcParticlePrimitive* Second = Fixture.CreatePrimitive(Visual);
	if (!TestNotNull(TEXT("First primitive"), First) || !TestNotNull(TEXT("Second primitive"), Second)) { return false; }
	const FTransform Unfaced(FRotator(30.0, 20.0, 10.0), FVector(100.0, 200.0, 300.0), FVector(2.0));
	const FVector AcCenter(0.5, 0.25, 0.75);
	const FVector Center = Unfaced.TransformPosition(FVector(50.0, -25.0, 75.0));
	const FVector Camera(1000.0, -200.0, 600.0);
	First->Present(Unfaced, AcCenter, EAcParticleFacingMode::Full, &Camera, 1.0f);
	TestEqual(TEXT("All four geometry material slots remain"), First->GetNumMaterials(), 4);
	for (int32 Slot = 0; Slot < 4; ++Slot)
	{
		TestTrue(TEXT("Each full-opacity section keeps its own material"), First->GetMaterial(Slot) == Visual.Surfaces[Slot].FullOpacity);
	}
	TestTrue(TEXT("Global sort origin uses pre-facing authored center"), First->Bounds.Origin.Equals(Center, 0.001));
	const FBoxSphereBounds Geometry = Visual.Mesh->GetBounds().TransformBy(First->GetComponentTransform());
	// Re-centering then subtracting the extent can round a shared edge by a few ULPs.
	const FBox ContainmentBounds = First->Bounds.GetBox().ExpandBy(0.0001);
	TestTrue(*FString::Printf(TEXT("Shifted bounds still contain actual geometry: bounds=%s geometry=%s"),
		*First->Bounds.GetBox().ToString(), *Geometry.GetBox().ToString()),
		ContainmentBounds.IsInsideOrOn(Geometry.GetBox().Min) && ContainmentBounds.IsInsideOrOn(Geometry.GetBox().Max));
	Second->Present(FTransform(FVector(1000.0, 0.0, 0.0)), FVector::ZeroVector,
		EAcParticleFacingMode::Fixed, nullptr, 0.3f);
	TestTrue(TEXT("Different emitters expose independent renderer primitives"), First->GetOwner() != Second->GetOwner());
	for (int32 Slot = 0; Slot < 4; ++Slot)
	{
		TestTrue(TEXT("Fade selects each section's own variant"), Second->GetMaterial(Slot) == Visual.Surfaces[Slot].Fading);
		TestTrue(TEXT("Another particle's materials were not mutated"), First->GetMaterial(Slot) == Visual.Surfaces[Slot].FullOpacity);
	}
	TestEqual(TEXT("Per-primitive opacity is independent"), Second->GetCustomPrimitiveData().Data[UAcParticlePrimitive::OpacityDataIndex], 0.3f);
	const FVector LeftCamera(-1000.0, 0.0, 0.0), RightCamera(2000.0, 0.0, 0.0);
	TestTrue(TEXT("Separate bounds reverse their global distance ordering with the camera"),
		(FVector::DistSquared(First->Bounds.Origin, LeftCamera) < FVector::DistSquared(Second->Bounds.Origin, LeftCamera)) !=
		(FVector::DistSquared(First->Bounds.Origin, RightCamera) < FVector::DistSquared(Second->Bounds.Origin, RightCamera)));
	First->Present(Unfaced, AcCenter, EAcParticleFacingMode::Full, &Camera, 0.3f);
	TestTrue(TEXT("Reused primitive starts in its fading material"), First->GetMaterial(0) == Visual.Surfaces[0].Fading);
	First->Present(Unfaced, AcCenter, EAcParticleFacingMode::Full, &Camera, 0.0f);
	TestFalse(TEXT("Zero opacity hides geometry without a singular transform"), First->IsVisible());
	First->Present(Unfaced, AcCenter, EAcParticleFacingMode::Fixed, nullptr, 1.0f);
	TestTrue(TEXT("Reused primitive restores full-opacity slot"), First->GetMaterial(0) == Visual.Surfaces[0].FullOpacity);
	const FVector Rebase(10000.0, -20000.0, 0.0);
	First->GetOwner()->ApplyWorldOffset(Rebase, true);
	TestTrue(TEXT("Rebase shifts the sort center exactly once"), First->Bounds.Origin.Equals(Center + Rebase, 0.001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleSurfacePolicyTest,
	"Mattekar.Particles.Presentation.MaterialPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleSurfacePolicyTest::RunTest(const FString&)
{
	using Blend = EAcRuntimeMaterialBlendMode;
	FAcRuntimeMaterialBindingData Binding;
	Binding.SurfaceType = 1;
	TestTrue(TEXT("Opaque at full alpha writes depth"), AcParticleMaterials::BlendForOpacity(Binding, 1.0f) == Blend::Opaque);
	TestTrue(TEXT("Opaque fade switches to alpha-over"), AcParticleMaterials::BlendForOpacity(Binding, 0.3f) == Blend::Translucent);
	Binding.SurfaceType = 4;
	Binding.BlendMode = Blend::Masked;
	TestTrue(TEXT("Raw clip enables alpha test at full opacity"), AcParticleMaterials::UsesClipTest(Binding, 1.0f));
	TestFalse(TEXT("Any material fade disables raw clip testing"), AcParticleMaterials::UsesClipTest(Binding, 0.99999f));
	TestTrue(TEXT("Cutout at full alpha retains alpha test/depth"), AcParticleMaterials::BlendForOpacity(Binding, 1.0f) == Blend::Masked);
	TestTrue(TEXT("Cutout fade disables alpha test"), AcParticleMaterials::BlendForOpacity(Binding, 0.99999f) == Blend::Translucent);
	Binding.SurfaceType = 0x10102;
	Binding.BlendMode = Blend::Additive;
	TestTrue(TEXT("Non-clip additive keeps additive while fading"), AcParticleMaterials::BlendForOpacity(Binding, 0.3f) == Blend::Additive);
	Binding.SurfaceType = 0x10104;
	TestTrue(TEXT("Full-opacity clip/additive retains authored blend"), AcParticleMaterials::BlendForOpacity(Binding, 1.0f) == Blend::Additive);
	TestTrue(TEXT("Clip/additive fade switches to alpha-over at the full-alpha boundary"),
		AcParticleMaterials::BlendForOpacity(Binding, 0.99999f) == Blend::Translucent);
	Binding.SurfaceType = 0x10004;
	TestTrue(TEXT("Clip/additive without Alpha also switches while fading"),
		AcParticleMaterials::BlendForOpacity(Binding, 0.3f) == Blend::Translucent);
	Binding.SurfaceType = 0x202;
	TestTrue(TEXT("Inverse alpha survives a non-clip particle fade"), AcParticleMaterials::UsesInverseAlpha(Binding, 0.3f));
	Binding.SurfaceType = 0x302;
	TestFalse(TEXT("Alpha takes precedence over inverse alpha"), AcParticleMaterials::UsesInverseAlpha(Binding, 1.0f));
	Binding.SurfaceType = 0x204;
	TestTrue(TEXT("Full-opacity inverse clip retains its inverse blend"), AcParticleMaterials::UsesInverseAlpha(Binding, 1.0f));
	TestFalse(TEXT("Fading inverse clip switches to normal alpha"), AcParticleMaterials::UsesInverseAlpha(Binding, 0.3f));
	Binding.SurfaceType = 0x10214;
	TestFalse(TEXT("Surface translucency disables raw clip testing even at full opacity"), AcParticleMaterials::UsesClipTest(Binding, 1.0f));
	TestFalse(TEXT("Surface translucency overrides inverse clip"), AcParticleMaterials::UsesInverseAlpha(Binding, 1.0f));
	TestTrue(TEXT("Surface translucency overrides clip/additive even at full material alpha"),
		AcParticleMaterials::BlendForOpacity(Binding, 1.0f) == Blend::Translucent);
	Binding.SurfaceType = 0x10014;
	TestFalse(TEXT("Non-inverse clip/additive stays on the ordinary alpha path"), AcParticleMaterials::UsesInverseAlpha(Binding, 1.0f));
	TestTrue(TEXT("Surface translucency overrides non-inverse clip/additive at full opacity"),
		AcParticleMaterials::BlendForOpacity(Binding, 1.0f) == Blend::Translucent);
	TestTrue(TEXT("Surface-translucent non-inverse clip/additive also fades with alpha-over"),
		AcParticleMaterials::BlendForOpacity(Binding, 0.3f) == Blend::Translucent);
	Binding.SurfaceType = 0x10004;
	TestTrue(TEXT("Without surface translucency a full-opacity non-inverse clip/additive keeps additive"),
		AcParticleMaterials::BlendForOpacity(Binding, 1.0f) == Blend::Additive);
	Binding.SurfaceType = 2;
	Binding.TextureSourceId = 0x06000001;
	FAcParticleSurfaceMaterials Materials;
	FString Error;
	TestFalse(TEXT("Required texture cannot silently become a solid surface"), AcParticleMaterials::Create(Binding, nullptr, Materials, Error));
	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	UStaticMesh* UnboundMesh = NewObject<UStaticMesh>();
	TestNull(TEXT("Imported or unbound meshes cannot supply particle surface materials"),
		Assets->ResolveParticleVisual(0x01000001, UnboundMesh));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleSolidMaterialTest,
	"Mattekar.Particles.Presentation.SolidSurfaceMaterial",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleSolidMaterialTest::RunTest(const FString&)
{
	FAcRuntimeMaterialBindingData Binding;
	// 0x20000 is Detail, not a subtractive blend flag.
	Binding.SurfaceType = 1 | 0x20000;
	Binding.ColorArgb = 0xFF00FFFF;
	Binding.Diffuse = 0.6f;
	Binding.Luminosity = 0.2f;
	FAcParticleSurfaceMaterials Materials;
	FString Error;
	const bool bCreated = AcParticleMaterials::Create(Binding, nullptr, Materials, Error);
	if (!TestTrue(*FString::Printf(TEXT("Create solid particle material: %s"), *Error), bCreated)) { return false; }
	TestTrue(TEXT("Solid full-alpha material is opaque"), Materials.FullOpacity->GetBlendMode() == BLEND_Opaque);
	TestTrue(TEXT("Solid fading material is alpha-over"), Materials.Fading->GetBlendMode() == BLEND_Translucent);
	float Value = -1.0f;
	Materials.Fading->GetScalarParameterValue(FMaterialParameterInfo(TEXT("HasTexture")), Value);
	TestEqual(TEXT("Textureless color path is selected"), Value, 0.0f);
	Materials.Fading->GetScalarParameterValue(FMaterialParameterInfo(TEXT("DiffuseScale")), Value);
	TestEqual(TEXT("Diffuse coefficient survives"), Value, 0.6f);
	Materials.Fading->GetScalarParameterValue(FMaterialParameterInfo(TEXT("EmissiveScale")), Value);
	TestEqual(TEXT("Luminosity coefficient survives"), Value, 0.2f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleRenderedAlphaTest,
	"Mattekar.Particles.Presentation.RenderedAlphaOrderAndSolidFade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleRenderedAlphaTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the drawn particles are skipped"));
		return true;
	}
	const TSharedRef<AcParticleComponentTestPrivate::FScopedParticleWorld> Fixture =
		MakeShared<AcParticleComponentTestPrivate::FScopedParticleWorld>();
	const FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(50.0f);
	FString Error;
	FAcParticleVisual RedVisual, BlueVisual, HybridVisual, AlphaVisual;
	FAcParticleVisual InverseVisual, InverseAdditiveVisual, AlphaWinsVisual, InverseClipVisual;
	FAcRuntimeMaterialBindingData Binding;
	Binding.SurfaceType = 1;
	Binding.Diffuse = 0.0f;
	Binding.Luminosity = 1.0f;
	Binding.ColorArgb = 0xFFFF0000;
	if (!TestTrue(TEXT("Create red solid surface"), AcParticleMaterials::Create(
		Binding, nullptr, RedVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	Binding.ColorArgb = 0xFF0000FF;
	if (!TestTrue(TEXT("Create blue solid surface"), AcParticleMaterials::Create(
		Binding, nullptr, BlueVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	UTexture2D* WhiteTexture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
	if (!TestNotNull(TEXT("Neutral texture for hybrid surface"), WhiteTexture)) { return false; }
	Binding.TextureSourceId = 0x06000001;
	Binding.SurfaceType = 0x10104; // ClipMap | Alpha | Additive, present in the particle corpus.
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Additive;
	if (!TestTrue(TEXT("Create clip/additive hybrid"), AcParticleMaterials::Create(
		Binding, WhiteTexture, HybridVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	TestTrue(TEXT("Hybrid full-opacity material retains additive blend"),
		HybridVisual.Surfaces[0].FullOpacity->GetBlendMode() == BLEND_Additive);
	TestTrue(TEXT("Hybrid fading material disables clipping and additive blend"),
		HybridVisual.Surfaces[0].Fading->GetBlendMode() == BLEND_Translucent);
	Binding.SurfaceType = 0x102; // Image | Alpha, the expected fade equation.
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Translucent;
	if (!TestTrue(TEXT("Create alpha-over reference"), AcParticleMaterials::Create(
		Binding, WhiteTexture, AlphaVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	// ACTX stores inverted alpha for InvAlpha variants. Test a nontrivial raw
	// alpha (191/255), so multiplying before/after inversion cannot agree by accident.
	UTexture2D* InvertedTexture = UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8);
	if (!TestNotNull(TEXT("Inverse-alpha test texture"), InvertedTexture)) { return false; }
	FColor* Texel = static_cast<FColor*>(InvertedTexture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
	*Texel = FColor(255, 0, 0, 64);
	InvertedTexture->GetPlatformData()->Mips[0].BulkData.Unlock();
	InvertedTexture->SRGB = false;
	InvertedTexture->UpdateResource();
	Binding.SurfaceType = 0x202;
	Binding.TextureFlags = 1;
	if (!TestTrue(TEXT("Create inverse-alpha surface"), AcParticleMaterials::Create(
		Binding, InvertedTexture, InverseVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	Binding.SurfaceType = 0x10202;
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Additive;
	if (!TestTrue(TEXT("Create inverse-additive surface"), AcParticleMaterials::Create(
		Binding, InvertedTexture, InverseAdditiveVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	Binding.SurfaceType = 0x302;
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Translucent;
	if (!TestTrue(TEXT("Create Alpha plus InvAlpha surface"), AcParticleMaterials::Create(
		Binding, InvertedTexture, AlphaWinsVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	Binding.SurfaceType = 0x204;
	if (!TestTrue(TEXT("Create inverse clip surface"), AcParticleMaterials::Create(
		Binding, InvertedTexture, InverseClipVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	TestTrue(TEXT("Inverse clip needs distinct full/fading policies despite sharing a UE blend class"),
		InverseClipVisual.Surfaces[0].FullOpacity != InverseClipVisual.Surfaces[0].Fading);
	// Finish newly loaded material/texture resources before building scene proxies. This
	// synchronous preview world does not get an editor frame to refresh fallback draw state.
	if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
	FlushRenderingCommands();
	TArray<UMaterialInterface*> Materials = { RedVisual.Surfaces[0].FullOpacity };
	RedVisual.Mesh = FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, Materials, Error);
	BlueVisual.Mesh = RedVisual.Mesh;
	HybridVisual.Mesh = RedVisual.Mesh;
	AlphaVisual.Mesh = RedVisual.Mesh;
	InverseVisual.Mesh = RedVisual.Mesh;
	InverseAdditiveVisual.Mesh = RedVisual.Mesh;
	AlphaWinsVisual.Mesh = RedVisual.Mesh;
	InverseClipVisual.Mesh = RedVisual.Mesh;
	if (!TestNotNull(*Error, RedVisual.Mesh.Get())) { return false; }
	UAcParticlePrimitive* Red = Fixture->CreatePrimitive(RedVisual);
	UAcParticlePrimitive* Blue = Fixture->CreatePrimitive(BlueVisual);
	UAcParticlePrimitive* Hybrid = Fixture->CreatePrimitive(HybridVisual);
	UAcParticlePrimitive* Alpha = Fixture->CreatePrimitive(AlphaVisual);
	UAcParticlePrimitive* Inverse = Fixture->CreatePrimitive(InverseVisual);
	UAcParticlePrimitive* InverseAdditive = Fixture->CreatePrimitive(InverseAdditiveVisual);
	UAcParticlePrimitive* AlphaWins = Fixture->CreatePrimitive(AlphaWinsVisual);
	UAcParticlePrimitive* InverseClip = Fixture->CreatePrimitive(InverseClipVisual);
	if (!TestNotNull(TEXT("Red primitive"), Red) || !TestNotNull(TEXT("Blue primitive"), Blue)) { return false; }
	if (!TestNotNull(TEXT("Hybrid primitive"), Hybrid) || !TestNotNull(TEXT("Alpha primitive"), Alpha)) { return false; }
	if (!TestNotNull(TEXT("Inverse primitive"), Inverse) || !TestNotNull(TEXT("Inverse additive primitive"), InverseAdditive) ||
		!TestNotNull(TEXT("Alpha wins primitive"), AlphaWins) || !TestNotNull(TEXT("Inverse clip primitive"), InverseClip)) { return false; }
	Red->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
	Blue->Present(FTransform(FVector(300, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
	AActor* CameraActor = Red->GetWorld()->SpawnActor<AActor>();
	USceneCaptureComponent2D* Camera = NewObject<USceneCaptureComponent2D>(CameraActor);
	CameraActor->SetRootComponent(Camera);
	CameraActor->AddInstanceComponent(Camera);
	Camera->bCaptureEveryFrame = false;
	Camera->bCaptureOnMovement = false;
	Camera->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
	Camera->FOVAngle = 60.0f;
	Camera->TextureTarget = NewObject<UTextureRenderTarget2D>(Camera);
	Camera->TextureTarget->ClearColor = FLinearColor::Black;
	Camera->TextureTarget->InitCustomFormat(32, 32, PF_FloatRGBA, true);
	Camera->TextureTarget->UpdateResourceImmediate(true);
	Camera->RegisterComponent();
	const auto Sample = [this, Camera](const FVector& Location, float Yaw)
	{
		Camera->SetWorldLocationAndRotation(Location, FRotator(0, Yaw, 0));
		Camera->GetWorld()->SendAllEndOfFrameUpdates();
		FlushRenderingCommands();
		TestTrue(TEXT("Capture has a rendering scene"), Camera->GetWorld()->Scene != nullptr);
		TestTrue(TEXT("Capture is visible and registered"), Camera->IsVisible() && Camera->IsRegistered());
		Camera->CaptureScene();
		FlushRenderingCommands();
		TArray<FLinearColor> Pixels;
		const bool bRead = Camera->TextureTarget->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(Pixels);
		if (!TestTrue(TEXT("Read rendered particle sample"), bRead && Pixels.Num() == 32 * 32))
		{
			return FLinearColor::Black;
		}
		return Pixels[16 * 32 + 16];
	};
	Red->GetWorld()->SendAllEndOfFrameUpdates();
	FlushRenderingCommands();
	TestTrue(TEXT("Red has a render proxy"), Red->GetSceneProxy() != nullptr);
	TestTrue(TEXT("Blue has a render proxy"), Blue->GetSceneProxy() != nullptr);
	// First draws can request shader permutations after the initial compilation flush.
	// Exercise each actual full/fading material, including the early clip-fade pass;
	// warming only ordinary opaque/alpha/additive blend classes misses that pass.
	// Preparation is unconditional and never retries a measured pixel assertion.
	Red->HideParticle();
	Blue->HideParticle();
	for (UAcParticlePrimitive* Particle : {Red, Blue, Hybrid, Alpha, Inverse, InverseAdditive, AlphaWins, InverseClip})
	{
		for (float Opacity : {1.0f, 0.25f})
		{
			Particle->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector,
				EAcParticleFacingMode::Fixed, nullptr, Opacity);
			Sample(FVector::ZeroVector, 0.0f);
		}
		Particle->HideParticle();
	}
	if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
	FlushRenderingCommands();
	Red->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
	Blue->Present(FTransform(FVector(300, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
	AddCommand(new FFunctionLatentCommand([this, Fixture, Red, Blue, Hybrid, Alpha, Inverse, InverseAdditive,
		AlphaWins, InverseClip, Sample, bWaitedForFrame = false]() mutable
	{
		if (!bWaitedForFrame)
		{
			bWaitedForFrame = true;
			return false;
		}
		const FLinearColor FromLeft = Sample(FVector::ZeroVector, 0.0f);
		// One-sided quads: turn both to face the reversed camera.
		const FQuat Reversed(FRotator(0, 180, 0));
		Red->Present(FTransform(Reversed, FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
		Blue->Present(FTransform(Reversed, FVector(300, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
		const FLinearColor FromRight = Sample(FVector(500, 0, 0), 180.0f);
		TestTrue(*FString::Printf(TEXT("Near red composites over far blue: %s"), *FromLeft.ToString()),
			FromLeft.R > FromLeft.B * 1.5f && FromLeft.B > 0.01f);
		TestTrue(*FString::Printf(TEXT("Camera reversal composites near blue over far red: %s"), *FromRight.ToString()),
			FromRight.B > FromRight.R * 1.5f && FromRight.R > 0.01f);
		Blue->HideParticle();
		Red->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 1.0f);
		const FLinearColor Full = Sample(FVector::ZeroVector, 0.0f);
		Red->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.3f);
		const FLinearColor Faded = Sample(FVector::ZeroVector, 0.0f);
		TestTrue(*FString::Printf(TEXT("Solid surface renders its independent 30 percent alpha: full=%s faded=%s"),
			*Full.ToString(), *Faded.ToString()), Full.R > 0.1f &&
			FMath::IsNearlyEqual(Faded.R / Full.R, 0.3f, 0.05f) && Faded.B < 0.01f);
		Red->HideParticle();
		Blue->Present(FTransform(FVector(300, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 1.0f);
		Hybrid->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.3f);
		const FLinearColor HybridFade = Sample(FVector::ZeroVector, 0.0f);
		Hybrid->HideParticle();
		Alpha->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.3f);
		const FLinearColor AlphaFade = Sample(FVector::ZeroVector, 0.0f);
		TestTrue(*FString::Printf(TEXT("Clip/additive fade renders alpha-over: hybrid=%s reference=%s"),
			*HybridFade.ToString(), *AlphaFade.ToString()), AlphaFade.R > 0.1f &&
			FMath::IsNearlyEqual(HybridFade.R, AlphaFade.R, 0.01f) &&
			FMath::IsNearlyEqual(HybridFade.B, AlphaFade.B, 0.01f));
		Hybrid->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 1.0f);
		TestTrue(TEXT("Reused hybrid primitive restores its full-opacity additive material"),
			Hybrid->GetMaterial(0)->GetBlendMode() == BLEND_Additive);
		Hybrid->HideParticle();
		Alpha->HideParticle();
		const FTransform Foreground(FVector(200, 0, 0));
		constexpr float MaterialAlpha = 0.25f;
		constexpr float RawAlpha = 191.0f / 255.0f;
		const FLinearColor Background = Sample(FVector::ZeroVector, 0.0f);
		for (UAcParticlePrimitive* Particle : {Inverse, InverseAdditive, AlphaWins, InverseClip})
		{
			Particle->Present(Foreground, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, MaterialAlpha);
			const FLinearColor Actual = Sample(FVector::ZeroVector, 0.0f);
			Particle->HideParticle();
			const bool bInverse = Particle == Inverse || Particle == InverseAdditive;
			const float Coverage = bInverse ? 1.0f - RawAlpha * MaterialAlpha : RawAlpha * MaterialAlpha;
			// The solid reference exercises the same lit/emissive path without a
			// texture or inversion. Its opacity directly represents expected coverage.
			Red->Present(Foreground, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, Coverage);
			const FLinearColor Reference = Sample(FVector::ZeroVector, 0.0f);
			Red->HideParticle();
			const float ExpectedBlue = Particle == InverseAdditive ? Background.B : Reference.B;
			TestTrue(*FString::Printf(TEXT("Surface %s policy rendered correctly (inverse=%d additive=%d): actual=%s reference=%s"),
				*Particle->GetMaterial(0)->GetMaterial()->GetName(), bInverse, Particle == InverseAdditive,
				*Actual.ToString(), *Reference.ToString()),
				Reference.R > 0.1f && FMath::IsNearlyEqual(Actual.R, Reference.R, 0.015f) &&
				FMath::IsNearlyEqual(Actual.B, ExpectedBlue, 0.015f));
		}
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleRenderedSurfaceTest,
	"Mattekar.Particles.Presentation.RenderedLightingAndBinaryCutout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleRenderedSurfaceTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the drawn particles are skipped"));
		return true;
	}
	const TSharedRef<AcParticleComponentTestPrivate::FScopedParticleWorld> Fixture =
		MakeShared<AcParticleComponentTestPrivate::FScopedParticleWorld>();
	const FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(50.0f);
	FString Error;
	FAcRuntimeMaterialBindingData Binding;
	Binding.SurfaceType = 1;
	Binding.ColorArgb = 0xFFFF0000;
	Binding.Diffuse = 1.0f;
	Binding.Luminosity = 0.0f;
	FAcParticleVisual OpaqueVisual, CutoutVisual, ClearVisual, BlueVisual, GreenVisual;
	if (!TestTrue(TEXT("Create non-luminous opaque red"), AcParticleMaterials::Create(
		Binding, nullptr, OpaqueVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	const TArray<UMaterialInterface*> Materials = {OpaqueVisual.Surfaces[0].FullOpacity};
	OpaqueVisual.Mesh = FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, Materials, Error);
	if (!TestNotNull(*Error, OpaqueVisual.Mesh.Get())) { return false; }
	Binding.TextureSourceId = 0x06000001;
	Binding.SurfaceType = 4;
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Masked;
	for (FAcParticleVisual* Visual : {&CutoutVisual, &ClearVisual})
	{
		UTexture2D* Texture = UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8);
		if (!TestNotNull(TEXT("Binary cutout texture"), Texture)) { return false; }
		FColor* Texel = static_cast<FColor*>(Texture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
		*Texel = FColor(255, 0, 0, Visual == &CutoutVisual ? 255 : 0);
		Texture->GetPlatformData()->Mips[0].BulkData.Unlock();
		Texture->SRGB = false;
		Texture->UpdateResource();
		if (!TestTrue(TEXT("Create non-luminous binary cutout"), AcParticleMaterials::Create(
			Binding, Texture, Visual->Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
		Visual->Mesh = OpaqueVisual.Mesh;
	}
	Binding.TextureSourceId = 0;
	Binding.SurfaceType = 1;
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Opaque;
	Binding.Diffuse = 0.0f;
	Binding.Luminosity = 1.0f;
	for (FAcParticleVisual* Visual : {&BlueVisual, &GreenVisual})
	{
		Binding.ColorArgb = Visual == &BlueVisual ? 0xFF0000FF : 0xFF00FF00;
		if (!TestTrue(TEXT("Create background color reference"), AcParticleMaterials::Create(
			Binding, nullptr, Visual->Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
		Visual->Mesh = OpaqueVisual.Mesh;
	}
	if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
	FlushRenderingCommands();
	UAcParticlePrimitive* Opaque = Fixture->CreatePrimitive(OpaqueVisual);
	UAcParticlePrimitive* Cutout = Fixture->CreatePrimitive(CutoutVisual);
	UAcParticlePrimitive* Clear = Fixture->CreatePrimitive(ClearVisual);
	UAcParticlePrimitive* Blue = Fixture->CreatePrimitive(BlueVisual);
	UAcParticlePrimitive* Green = Fixture->CreatePrimitive(GreenVisual);
	for (UAcParticlePrimitive* Primitive : {Opaque, Cutout, Clear, Blue, Green})
	{
		if (!TestNotNull(TEXT("Surface test primitive"), Primitive)) { return false; }
	}
	UWorld* World = Opaque->GetWorld();
	AActor* LightActor = World->SpawnActor<AActor>();
	UDirectionalLightComponent* Light = NewObject<UDirectionalLightComponent>(LightActor);
	LightActor->SetRootComponent(Light);
	LightActor->AddInstanceComponent(Light);
	Light->SetMobility(EComponentMobility::Movable);
	Light->SetCastShadows(false);
	Light->SetIntensity(5.0f);
	Light->RegisterComponent();
	Light->SetWorldRotation(FRotator::ZeroRotator);
	AActor* CameraActor = World->SpawnActor<AActor>();
	USceneCaptureComponent2D* Camera = NewObject<USceneCaptureComponent2D>(CameraActor);
	CameraActor->SetRootComponent(Camera);
	CameraActor->AddInstanceComponent(Camera);
	Camera->bCaptureEveryFrame = false;
	Camera->bCaptureOnMovement = false;
	Camera->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
	Camera->FOVAngle = 60.0f;
	Camera->TextureTarget = NewObject<UTextureRenderTarget2D>(Camera);
	Camera->TextureTarget->ClearColor = FLinearColor::Black;
	Camera->TextureTarget->InitCustomFormat(32, 32, PF_FloatRGBA, true);
	Camera->TextureTarget->UpdateResourceImmediate(true);
	Camera->RegisterComponent();
	const auto Sample = [this, Camera](bool bDepth = false)
	{
		Camera->CaptureSource = bDepth ? ESceneCaptureSource::SCS_SceneColorSceneDepth : ESceneCaptureSource::SCS_SceneColorHDR;
		Camera->GetWorld()->SendAllEndOfFrameUpdates();
		FlushRenderingCommands();
		Camera->CaptureScene();
		FlushRenderingCommands();
		TArray<FLinearColor> Pixels;
		if (!TestTrue(TEXT("Read rendered surface sample"),
			Camera->TextureTarget->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(Pixels) && Pixels.Num() == 1024))
		{
			return FLinearColor::Black;
		}
		const FLinearColor Pixel = Pixels[16 * 32 + 16];
		return bDepth ? FLinearColor(Pixel.A, 0, 0, 1) : Pixel;
	};
	const FTransform Front(FVector(200, 0, 0));
	Blue->Present(FTransform(FVector(300, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 1.0f);
	Green->Present(FTransform(FVector(250, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
	// Fixed preparation for every tested primitive/blend class, before measurement.
	for (UAcParticlePrimitive* Primitive : {Opaque, Cutout, Clear})
	{
		for (float Opacity : {1.0f, 0.3f})
		{
			Primitive->Present(Front, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, Opacity);
			Sample();
			Sample(true);
		}
		Primitive->HideParticle();
	}
	AddCommand(new FFunctionLatentCommand([this, Fixture, Opaque, Cutout, Clear, Light, Front, Sample,
		bWaitedForFrame = false]() mutable
	{
		if (!bWaitedForFrame)
		{
			bWaitedForFrame = true;
			return false;
		}
		const FLinearColor Background = Sample();
		TestTrue(TEXT("Reference layers contain green translucency over blue"), Background.G > 0.1f && Background.B > 0.1f);
		TestTrue(TEXT("Reference depth belongs to the opaque blue plane, not the green translucent plane"),
			FMath::IsNearlyEqual(Sample(true).R, 300.0f, 1.0f));
		FLinearColor OpaqueFade = FLinearColor::Black;
		for (UAcParticlePrimitive* Primitive : {Opaque, Cutout})
		{
			Primitive->Present(Front, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 1.0f);
			Light->SetIntensity(5.0f);
			const FLinearColor Lit = Sample();
			TestTrue(TEXT("Full-opacity particle writes its own scene depth"),
				FMath::IsNearlyEqual(Sample(true).R, 200.0f, 1.0f));
			Light->SetIntensity(0.0f);
			const FLinearColor Dark = Sample();
			TestTrue(*FString::Printf(TEXT("Non-luminous surface responds to light: lit=%s dark=%s"), *Lit.ToString(), *Dark.ToString()),
				Lit.R > 0.05f && Dark.R < Lit.R * 0.1f);
			TestTrue(TEXT("Full-opacity surface depth occludes later translucent geometry"),
				Lit.G < 0.01f && Lit.B < 0.01f && Dark.G < 0.01f && Dark.B < 0.01f);
			Light->SetIntensity(5.0f);
			Primitive->Present(Front, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.3f);
			const FLinearColor Faded = Sample();
			TestTrue(TEXT("Fading particle does not replace opaque background depth"),
				FMath::IsNearlyEqual(Sample(true).R, 300.0f, 1.0f));
			TestTrue(*FString::Printf(TEXT("Fading surface admits background translucency: %s"), *Faded.ToString()),
				Faded.G > 0.1f && Faded.B > 0.1f);
			if (Primitive == Opaque)
			{
				OpaqueFade = Faded;
			}
			else
			{
				TestTrue(TEXT("Faded cutout stays before ordinary translucency even when closer to the camera"),
					Faded.G > OpaqueFade.G + 0.05f && Faded.R < OpaqueFade.R);
			}
			Primitive->HideParticle();
		}
		Clear->Present(Front, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 1.0f);
		const FLinearColor ThroughClear = Sample();
		TestTrue(TEXT("Rejected cutout texel leaves both background color and depth untouched"), ThroughClear.Equals(Background, 0.015f));
		TestTrue(TEXT("Rejected cutout texel does not write scene depth"),
			FMath::IsNearlyEqual(Sample(true).R, 300.0f, 1.0f));
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleRenderedHybridTest,
	"Mattekar.Particles.Presentation.RenderedHybridClipAndDepth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleRenderedHybridTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the drawn particles are skipped"));
		return true;
	}
	const TSharedRef<AcParticleComponentTestPrivate::FScopedParticleWorld> Fixture =
		MakeShared<AcParticleComponentTestPrivate::FScopedParticleWorld>();
	const FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(100.0f);
	FAcRuntimeMaterialBindingData Binding;
	Binding.SurfaceType = 1;
	Binding.ColorArgb = 0xFF0000FF;
	Binding.Diffuse = 0;
	Binding.Luminosity = 1;
	FString Error;
	FAcParticleVisual BlueVisual, RedVisual, GreenVisual, GreenClipVisual;
	if (!TestTrue(TEXT("Hybrid blue reference material"), AcParticleMaterials::Create(
		Binding, nullptr, BlueVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	BlueVisual.Mesh = FAcRuntimeStaticMesh::CreateTransient(
		nullptr, Data, BlueVisual.Surfaces[0].FullOpacity.Get(), Error);
	if (!TestNotNull(*Error, BlueVisual.Mesh.Get())) { return false; }
	for (FAcParticleVisual* Visual : {&RedVisual, &GreenVisual})
	{
		Binding.ColorArgb = Visual == &RedVisual ? 0xFFFF0000 : 0xFF00FF00;
		if (!TestTrue(TEXT("Hybrid solid reference material"), AcParticleMaterials::Create(
			Binding, nullptr, Visual->Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
		Visual->Mesh = BlueVisual.Mesh;
	}
	UAcParticlePrimitive* Blue = Fixture->CreatePrimitive(BlueVisual);
	UAcParticlePrimitive* Red = Fixture->CreatePrimitive(RedVisual);
	UAcParticlePrimitive* Green = Fixture->CreatePrimitive(GreenVisual);
	if (!Blue || !Red || !Green) { AddError(TEXT("Could not create hybrid reference primitives")); return false; }
	Binding.SurfaceType = 4;
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Masked;
	if (!TestTrue(TEXT("Green clip-bucket reference"), AcParticleMaterials::Create(
		Binding, nullptr, GreenClipVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	GreenClipVisual.Mesh = BlueVisual.Mesh;
	UAcParticlePrimitive* GreenClip = Fixture->CreatePrimitive(GreenClipVisual);
	if (!TestNotNull(TEXT("Green clip-bucket primitive"), GreenClip)) { return false; }
	struct FCase
	{
		uint32 Surface;
		uint8 Alpha;
		uint32 Palette;
		UAcParticlePrimitive* Primitive = nullptr;
	};
	TArray<FCase> Cases = {{4, 199, 0}, {4, 200, 0}, {4, 201, 0},
		{0x104, 100, 1}, {0x10004, 200, 0}, {0x10104, 200, 0},
		{0x204, 100, 1}, {0x10204, 200, 0}, {0x304, 200, 0}};
	for (FCase& Case : Cases)
	{
		Binding.SurfaceType = Case.Surface;
		Binding.PaletteId = Case.Palette;
		Binding.BlendMode = Case.Surface & 0x10000 ? EAcRuntimeMaterialBlendMode::Additive
			: Case.Surface & 0x300 ? EAcRuntimeMaterialBlendMode::Translucent : EAcRuntimeMaterialBlendMode::Masked;
		Binding.TextureSourceId = 0x06000001;
		Binding.TextureFlags = Case.Surface & 0x200 ? 1 : 0;
		UTexture2D* Texture = UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8);
		if (!TestNotNull(TEXT("Hybrid texture"), Texture)) { return false; }
		FColor* Texel = static_cast<FColor*>(Texture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
		*Texel = FColor(255, 0, 0, Binding.TextureFlags ? 255 - Case.Alpha : Case.Alpha);
		Texture->GetPlatformData()->Mips[0].BulkData.Unlock();
		Texture->SRGB = false;
		Texture->UpdateResource();
		FAcParticleVisual Visual;
		Visual.Mesh = BlueVisual.Mesh;
		if (!TestTrue(TEXT("Hybrid material"), AcParticleMaterials::Create(
			Binding, Texture, Visual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
		TestTrue(TEXT("Clip and fade are separate early-pass materials"),
			Visual.Surfaces[0].FullOpacity != Visual.Surfaces[0].Fading &&
			Visual.Surfaces[0].FullOpacity->GetMaterial()->TranslucencyPass == MTP_BeforeStandard &&
			Visual.Surfaces[0].Fading->GetMaterial()->TranslucencyPass == MTP_BeforeStandard);
		TestTrue(TEXT("Only the full-opacity variant writes depth"),
			Visual.Surfaces[0].FullOpacity->GetMaterial()->bWriteTranslucentDepth &&
			!Visual.Surfaces[0].Fading->GetMaterial()->bWriteTranslucentDepth);
		Case.Primitive = Fixture->CreatePrimitive(Visual);
		if (!TestNotNull(TEXT("Hybrid primitive"), Case.Primitive)) { return false; }
	}
	if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
	UWorld* World = Blue->GetWorld();
	AActor* CameraActor = World->SpawnActor<AActor>();
	USceneCaptureComponent2D* Camera = NewObject<USceneCaptureComponent2D>(CameraActor);
	CameraActor->SetRootComponent(Camera);
	CameraActor->AddInstanceComponent(Camera);
	Camera->bCaptureEveryFrame = false;
	Camera->bCaptureOnMovement = false;
	// Color and linear depth from the same completed scene, including translucency.
	Camera->CaptureSource = ESceneCaptureSource::SCS_SceneColorSceneDepth;
	Camera->FOVAngle = 60;
	Camera->TextureTarget = NewObject<UTextureRenderTarget2D>(Camera);
	Camera->TextureTarget->InitCustomFormat(32, 32, PF_FloatRGBA, true);
	Camera->TextureTarget->UpdateResourceImmediate(true);
	Camera->RegisterComponent();
	const auto Sample = [this, Camera]()
	{
		Camera->GetWorld()->SendAllEndOfFrameUpdates();
		FlushRenderingCommands();
		Camera->CaptureScene();
		FlushRenderingCommands();
		TArray<FLinearColor> Pixels;
		if (!TestTrue(TEXT("Read hybrid color and depth"), Camera->TextureTarget->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(Pixels)
			&& Pixels.Num() == 1024)) { return FLinearColor::Black; }
		return Pixels[16 * 32 + 16];
	};
	// Yaw 180 turns the one-sided quad to face the reversed camera.
	const auto Present = [](UAcParticlePrimitive* Primitive, float X, float Alpha, float Yaw = 0.0f)
	{
		Primitive->Present(FTransform(FRotator(0, Yaw, 0), FVector(X, 0, 0)), FVector::ZeroVector,
			EAcParticleFacingMode::Fixed, nullptr, Alpha);
	};
	Present(Blue, 300, 1);
	Present(Red, 200, 1);
	Sample();
	Red->HideParticle();
	Present(Green, 250, 0.5f);
	Sample();
	Green->HideParticle();
	Present(GreenClip, 250, 0.3f);
	Sample();
	GreenClip->HideParticle();
	for (const FCase& Case : Cases)
	{
		for (float Alpha : {1.0f, 0.3f}) { Present(Case.Primitive, 200, Alpha); Sample(); }
		Case.Primitive->HideParticle();
	}
	AddCommand(new FFunctionLatentCommand([this, Fixture, Blue, Red, Green, GreenClip, Camera, Cases, Sample, Present, bPrepared = false]() mutable
	{
		if (!bPrepared) { bPrepared = true; return false; }
		const float BlueUnit = Sample().B;
		Present(Red, 200, 1);
		const float RedUnit = Sample().R;
		Red->HideParticle();
		TestTrue(TEXT("Hybrid references are visible"), RedUnit > 0.1f && BlueUnit > 0.1f);
		for (const FCase& Case : Cases)
		{
			Present(Case.Primitive, 200, 1);
			const FLinearColor Full = Sample();
			const float Raw = Case.Alpha / 255.0f;
			const bool bAccepted = Case.Alpha >= (Case.Palette ? 100 : 200);
			const bool bInverse = (Case.Surface & 0x300) == 0x200;
			const float Coverage = bInverse ? 1 - Raw : Raw;
			const float Source = Case.Surface & 0x300 ? Coverage : 1;
			const float Destination = Case.Surface & 0x10000 ? 1 : 1 - Coverage;
			TestTrue(*FString::Printf(TEXT("Hybrid %x alpha%d full blend/depth: %s"), Case.Surface, Case.Alpha, *Full.ToString()),
				FMath::IsNearlyEqual(Full.R, bAccepted ? RedUnit * Source : 0, 0.02f) &&
				FMath::IsNearlyEqual(Full.B, BlueUnit * (bAccepted ? Destination : 1), 0.02f) &&
				FMath::IsNearlyEqual(Full.A, bAccepted ? 200.0f : 300.0f, 1.0f));
			Present(Green, 250, 0.5f);
			const FLinearColor Occlusion = Sample();
			TestTrue(TEXT("Only accepted full-opacity fragments occlude later transparency"), bAccepted ? Occlusion.G < 0.01f : Occlusion.G > 0.1f);
			Green->HideParticle();
			Present(Case.Primitive, 200, 0.3f);
			const FLinearColor Fade = Sample();
			TestTrue(*FString::Printf(TEXT("Hybrid %x fade is raw-alpha over without depth: %s"), Case.Surface, *Fade.ToString()),
				FMath::IsNearlyEqual(Fade.R, RedUnit * Raw * 0.3f, 0.02f) &&
				FMath::IsNearlyEqual(Fade.B, BlueUnit * (1 - Raw * 0.3f), 0.02f) && FMath::IsNearlyEqual(Fade.A, 300.0f, 1.0f));
			Case.Primitive->HideParticle();
		}
		// The clip bucket stays first on both sides of the scene, even after fading.
		Present(Cases[1].Primitive, 200, 0.3f);
		Present(Green, 250, 0.5f);
		const FLinearColor Forward = Sample();
		Camera->SetWorldLocationAndRotation(FVector(500, 0, 0), FRotator(0, 180, 0));
		Present(Cases[1].Primitive, 200, 0.3f, 180);
		Present(Green, 250, 0.5f, 180);
		Present(Blue, -100, 1, 180);
		const FLinearColor Reverse = Sample();
		TestTrue(TEXT("Camera reversal preserves clip-before-ordinary bucket order"),
			Forward.G > 0.1f && FMath::IsNearlyEqual(Forward.R, Reverse.R, 0.02f) &&
			FMath::IsNearlyEqual(Forward.G, Reverse.G, 0.02f) && FMath::IsNearlyEqual(Forward.B, Reverse.B, 0.02f));
		Green->HideParticle();
		Present(GreenClip, 250, 0.3f, 180);
		const FLinearColor EarlyReverse = Sample();
		Camera->SetWorldLocationAndRotation(FVector::ZeroVector, FRotator::ZeroRotator);
		Present(Cases[1].Primitive, 200, 0.3f);
		Present(GreenClip, 250, 0.3f);
		Present(Blue, 300, 1);
		const FLinearColor EarlyForward = Sample();
		TestTrue(TEXT("Particles within the clip bucket still sort back-to-front per view"),
			EarlyForward.R > EarlyReverse.R + 0.02f && EarlyForward.G + 0.02f < EarlyReverse.G);
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticlePrimitivePoolTest,
	"Mattekar.Particles.Component.PrimitivePoolAndTeardown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticlePrimitivePoolTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	FAcEmitterSpec Spec = AcParticleComponentTestPrivate::MakeSingleParticleSpec();
	Spec.MaxParticles = 2;
	Spec.TotalParticles = 0;
	Spec.Lifespan = 0.2;
	Spec.Birthrate = 0.1;
	UAcParticleComponent* Emitter = Fixture.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("Emitter"), Emitter)) { return false; }
	const UAcParticlePrimitive* First = Emitter->GetParticlePrimitive(0);
	TestNull(TEXT("Unoccupied slots do not allocate primitives"), Emitter->GetParticlePrimitive(1));
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.25f);
	TestTrue(TEXT("Dead slot reuses its primitive on a new birth"), Emitter->GetParticlePrimitive(0) == First);
	Emitter->Stop();
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.3f);
	TestFalse(TEXT("Dead pooled geometry is hidden"), First->IsVisible());
	TWeakObjectPtr<const UAcParticlePrimitive> WeakFirst(First);
	Emitter->DestroyComponent();
	TestFalse(TEXT("Emitter teardown destroys owned presentation primitives"), WeakFirst.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcStaticParticleRetryTest,
	"Mattekar.Particles.Component.StaticAttachmentRetry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcStaticParticleRetryTest::RunTest(const FString&)
{
	using namespace AcParticleComponentTestPrivate;
	FScopedParticleWorld TestWorld;
	UAcParticleComponent* Partial = TestWorld.CreateEmitter(MakeSingleParticleSpec());
	if (!TestNotNull(TEXT("partial attachment"), Partial)) { return false; }
	UAcEffectsDomain::FPendingStaticParticles Retry{0x02001681, 0};
	TArray<TWeakObjectPtr<UAcParticleComponent>> Components{Partial};
	TestFalse(TEXT("pending mesh is retryable, not permanent absence"),
		UAcEffectsDomain::FinishStaticParticleAttempt(Retry, Components, true));
	TestFalse(TEXT("partial components removed before retry, preventing duplicates"), Partial->IsRegistered());
	TestTrue(TEXT("retry is scheduled, not a same-tick spin"), Retry.NextAttempt > FPlatformTime::Seconds());

	UAcParticleComponent* Complete = TestWorld.CreateEmitter(MakeSingleParticleSpec());
	if (!TestNotNull(TEXT("complete attachment"), Complete)) { return false; }
	Components = {Complete};
	TestTrue(TEXT("completed attachment finishes retry"),
		UAcEffectsDomain::FinishStaticParticleAttempt(Retry, Components, false));
	TestTrue(TEXT("successful components remain registered"), Complete->IsRegistered());

	TStrongObjectPtr<UAcEffectsDomain> Effects(NewObject<UAcEffectsDomain>());
	AActor* Owner = Complete->GetOwner();
	Retry.NextAttempt = FPlatformTime::Seconds() + 100;
	Effects->PendingStaticParticles.Add(Owner, Retry);
	Effects->TickPendingStaticParticles();
	TestEqual(TEXT("pending job survives until its retry time"), Effects->PendingStaticParticles.Num(), 1);
	Effects->PendingStaticParticles.FindChecked(Owner).NextAttempt = 0;
	// No initialized content in this isolated domain: terminal unavailability finishes
	// the attempt. The real async mesh completion is covered by cold-start live pillars.
	Effects->TickPendingStaticParticles();
	TestTrue(TEXT("terminal attempt dequeues instead of retrying forever"), Effects->PendingStaticParticles.IsEmpty());
	Effects->PendingStaticParticles.Add(Owner, Retry);
	Owner->Destroy();
	Effects->TickPendingStaticParticles();
	TestTrue(TEXT("streamed-out actor pruned even before retry is due"), Effects->PendingStaticParticles.IsEmpty());
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleVisibilityLifecycleTest,
	"Mattekar.Particles.Component.HiddenLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcParticleVisibilityLifecycleTest::RunTest(const FString&)
{
	using namespace AcParticleComponentTestPrivate;
	FScopedParticleWorld TestWorld;
	FAcEmitterSpec Spec = MakeSingleParticleSpec();
	Spec.ParticleType = static_cast<int32>(EAcParticleType::GlobalVelocity);
	Spec.A = FVector(1, 0, 0);
	Spec.MaxParticles = Spec.InitialParticles = 1;
	Spec.TotalParticles = 0;
	Spec.Lifespan = 2;
	Spec.FinalTrans = 1;
	UAcParticleComponent* Persistent = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("persistent emitter"), Persistent)) { return false; }
	Persistent->AdvanceParticles(0.25f, true);
	FTransform Before;
	Persistent->GetParticleTransform(0, Before);
	const double Age = Persistent->Clock - Persistent->Particles[0].Birth;
	Persistent->bManagedByProgram = true;
	Persistent->AdvanceManaged(10, false, false);
	TestFalse(TEXT("distance rejection hides already-visible geometry"), Persistent->GetParticlePrimitive(0)->IsVisible());
	TestEqual(TEXT("persistent age is suspended, not expired"), Persistent->Clock - Persistent->Particles[0].Birth, Age);
	TestEqual(TEXT("hidden persistent emitter admits no new particles"), Persistent->TotalEmitted, 1);
	Persistent->AdvanceManaged(0, true, false);
	FTransform After;
	Persistent->GetParticleTransform(0, After);
	TestTrue(TEXT("return restores the same trajectory age"), Before.Equals(After));
	TestTrue(TEXT("return unhides the surviving particle"), Persistent->GetParticlePrimitive(0)->IsVisible());
	Persistent->Stop();
	Persistent->AdvanceParticles(5, false);
	TestEqual(TEXT("stopped persistent tail also suspends while hidden"), Persistent->NumAlive, 1);
	Persistent->AdvanceParticles(2, true);
	TestFalse(TEXT("returned stopped tail expires normally"), Persistent->IsComponentTickEnabled());

	Spec.TotalParticles = 1;
	UAcParticleComponent* Finite = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("finite emitter"), Finite)) { return false; }
	Finite->bDestroyWhenDone = true;
	Finite->Stop();
	TWeakObjectPtr<UAcParticleComponent> FiniteWeak(Finite);
	Finite->AdvanceParticles(3, false);
	TestFalse(TEXT("hidden finite tail ages and tears down without returning to view"), FiniteWeak.IsValid());

	Spec.InitialParticles = 0;
	Spec.MaxParticles = 3;
	Spec.TotalParticles = 2;
	Spec.Birthrate = 0.1;
	UAcParticleComponent* Admission = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("finite hidden admission"), Admission)) { return false; }
	const int32 Seed = Admission->Rand.GetCurrentSeed();
	Admission->AdvanceParticles(0.2f, false);
	Admission->AdvanceParticles(0.2f, false);
	TestEqual(TEXT("finite hidden admissions count toward the limit"), Admission->TotalEmitted, 2);
	TestEqual(TEXT("native admission is distinct from occupancy"), Admission->NumAlive, 0);
	TestTrue(TEXT("finite hidden emitter stops at its authored limit"), Admission->bStopped);
	TestEqual(TEXT("hidden admissions consume no birth randomness"), Admission->Rand.GetCurrentSeed(), Seed);
	Admission->AdvanceParticles(1, true);
	TestNull(TEXT("return cannot replay invisible admissions as geometry"), Admission->GetParticlePrimitive(0));
	TestFalse(TEXT("stopped admission-only presentation stops ticking"), Admission->IsComponentTickEnabled());
	TestEqual(TEXT("cleanup does not rewrite the admission counter"), Admission->NumAdmitted, 2);

	UAcParticleComponent* HiddenEvent = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("hidden event emitter"), HiddenEvent)) { return false; }
	HiddenEvent->bDestroyWhenDone = true;
	TWeakObjectPtr<UAcParticleComponent> HiddenEventWeak(HiddenEvent);
	HiddenEvent->AdvanceParticles(0.2f, false);
	HiddenEvent->AdvanceParticles(0.2f, false);
	HiddenEvent->AdvanceParticles(0.2f, false);
	TestFalse(TEXT("admission-only event releases its component without returning"), HiddenEventWeak.IsValid());

	Spec.TotalParticles = 0;
	UAcParticleComponent* EmptyPersistent = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("empty persistent emitter"), EmptyPersistent)) { return false; }
	EmptyPersistent->Stop();
	EmptyPersistent->AdvanceParticles(0.2f, false);
	TestFalse(TEXT("stopped empty persistent emitter also stops ticking while hidden"), EmptyPersistent->IsComponentTickEnabled());

	Spec.TotalParticles = 0;
	Spec.TotalSeconds = 0.1;
	UAcParticleComponent* Duration = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("duration-limited emitter"), Duration)) { return false; }
	Duration->AdvanceParticles(0.2f, true);
	TestEqual(TEXT("retail checks duration after its single admission"), Duration->TotalEmitted, 1);
	TestTrue(TEXT("duration stops further admission"), Duration->bStopped);

	Spec.TotalSeconds = 0;
	Spec.TotalParticles = 2;
	Spec.EmitterType = 3;
	Spec.Birthrate = 0;
	UAcParticleComponent* AdmissionBits = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("combined admission bits"), AdmissionBits)) { return false; }
	AdmissionBits->AdvanceParticles(0, false);
	TestEqual(TEXT("time admission uses a strict threshold"), AdmissionBits->TotalEmitted, 0);
	AdmissionBits->AdvanceParticles(0.1f, false);
	TestEqual(TEXT("time bit has priority and zero birthrate is valid"), AdmissionBits->TotalEmitted, 1);
	AdmissionBits->Spec.EmitterType = 0;
	AdmissionBits->AdvanceParticles(1, false);
	TestEqual(TEXT("neither bit admits nothing beyond the initial burst"), AdmissionBits->TotalEmitted, 1);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleDegradeComponentTest,
	"Mattekar.Particles.Degrade.ComponentNullLevel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcParticleDegradeComponentTest::RunTest(const FString&)
{
	using namespace AcParticleComponentTestPrivate;
	FScopedParticleWorld TestWorld;
	FAcEmitterSpec Spec = MakeSingleParticleSpec();
	Spec.GfxId = 0x01000001;
	Spec.Lifespan = 10;
	UAcParticleComponent* Emitter = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("degrade emitter"), Emitter)) { return false; }
	Emitter->DrawPolicy.DegradeLevels = { { Spec.GfxId, 2, 1, 2, 100 }, { 0, 1, 1000, 1000, 1000 } };
	Emitter->ViewSettings = { true, false, -1, 0, 0, 625 };
	Emitter->bCamValid = true;
	Emitter->CamPos = FVector(100, 0, 0);
	Emitter->AdvanceParticles(0, true);
	if (!TestNotNull(TEXT("root-level primitive"), Emitter->GetParticlePrimitive(0))) { return false; }
	TestTrue(TEXT("root level is visible"), Emitter->GetParticlePrimitive(0)->IsVisible());
	Emitter->CamPos = FVector(300, 0, 0);
	Emitter->AdvanceParticles(0.25f, true);
	TestFalse(TEXT("authored null level hides the retained slot"), Emitter->GetParticlePrimitive(0)->IsVisible());
	TestEqual(TEXT("null mesh does not alter occupancy"), Emitter->NumAlive, 1);
	TestEqual(TEXT("null mesh selection does not suspend simulation age"), Emitter->Clock - Emitter->Particles[0].Birth, 0.25);
	Emitter->CamPos = FVector(100, 0, 0);
	Emitter->AdvanceParticles(0, true);
	TestTrue(TEXT("return shows the same occupied particle"), Emitter->GetParticlePrimitive(0)->IsVisible());
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticlePrivateViewerTest,
	"Mattekar.Particles.Component.PrivateViewer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcParticlePrivateViewerTest::RunTest(const FString&)
{
	// A character preview stage stands a kilometre below the world: its figure's emitters are seen only
	// through the stage's capture, so they must cull against it, not the world's camera (#2911).
	using namespace AcParticleComponentTestPrivate;
	FScopedParticleWorld TestWorld;
	FAcEmitterSpec Spec = MakeSingleParticleSpec();
	Spec.GfxId = 0x01000001;
	UAcParticleComponent* Emitter = TestWorld.CreateEmitter(Spec);
	AActor* ViewerOwner = TestWorld.GetWorld() ? TestWorld.GetWorld()->SpawnActor<AActor>() : nullptr;
	if (!TestNotNull(TEXT("emitter"), Emitter) || !TestNotNull(TEXT("viewer owner"), ViewerOwner))
	{
		return false;
	}
	USceneComponent* Viewer = NewObject<USceneComponent>(ViewerOwner);
	ViewerOwner->SetRootComponent(Viewer);
	Viewer->RegisterComponent();
	FAcParticleDrawPolicy Policy;
	// Drawn out to 100 m (the last real level's far edge), nothing beyond.
	Policy.DegradeLevels = { { Spec.GfxId, 2, 1, 2, 100 }, { 0, 1, 1000, 1000, 1000 } };
	Emitter->SetDrawPolicy(Policy);
	Emitter->SetPrivateViewer(Viewer);

	Viewer->SetWorldLocation(FVector(100000.0, 0.0, 0.0));
	AdvanceParticle(*Emitter, 0.1f);
	if (!TestNotNull(TEXT("the particle has geometry"), Emitter->GetParticlePrimitive(0))) { return false; }
	TestFalse(TEXT("a private viewer a kilometre away culls the emitter"), Emitter->GetParticlePrimitive(0)->IsVisible());
	// 5 m away: past the root level's ideal distance, so only the private view's full detail keeps it drawn.
	Viewer->SetWorldLocation(FVector(500.0, 0.0, 0.0));
	AdvanceParticle(*Emitter, 0.1f);
	TestTrue(TEXT("a near private viewer draws it at full detail"), Emitter->GetParticlePrimitive(0)->IsVisible());
	TestEqual(TEXT("one particle drawn"), CountVisibleParticleSlots(*Emitter), 1);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcStaticParticleProgramTest,
	"Mattekar.Particles.Programs.StaticOwnerLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcStaticParticleProgramTest::RunTest(const FString&)
{
	using namespace AcParticleComponentTestPrivate;
	FScopedParticleWorld TestWorld;
	UAcParticleComponent* Seed = TestWorld.CreateEmitter(MakeSingleParticleSpec());
	if (!TestNotNull(TEXT("isolated static owner"), Seed)) { return false; }
	AActor* Owner = Seed->GetOwner();
	const FAcParticleVisual ReadyVisual = Seed->Visual;
	Seed->DestroyComponent();
	TSharedPtr<FAcParticleProgramLibrary> Library = MakeShared<FAcParticleProgramLibrary>();
	FAcEmitterSpec Spec = MakeSingleParticleSpec();
	Spec.GfxId = 0x01000001;
	Spec.TotalParticles = 0;
	Spec.Lifespan = 2;
	Library->EmitterInfos.Add(1, Spec);
	Spec.TotalParticles = 1;
	Spec.Lifespan = 0.1;
	Library->EmitterInfos.Add(2, Spec);
	FAcParticleSetupProgram Setup;
	Setup.DefaultScript = 1;
	Setup.PartCount = 1;
	Setup.bFramesPresent = true;
	Setup.PartFramesUe.Add(FTransform(FQuat::Identity, FVector(10, 20, 30)));
	Library->Setups.Add(1, Setup);
	auto Op = [](EAcParticleOperation Kind, double Time, uint32 Id, uint32 Info = 1)
	{
		FAcParticleOperation Result;
		Result.Kind = Kind;
		Result.StartTime = Time;
		Result.EmitterId = Id;
		Result.EmitterInfo = Info;
		Result.PartIndex = 0;
		Result.Offset = FVector(0, 0, 1);
		return Result;
	};
	Library->Scripts.Add(1, {2.0, {
		Op(EAcParticleOperation::Create, 0.0, 17),
		Op(EAcParticleOperation::CreateBlocking, 0.25, 17),
		Op(EAcParticleOperation::Create, 0.5, 17),
		Op(EAcParticleOperation::Stop, 0.75, 17),
		Op(EAcParticleOperation::Destroy, 1.0, 17),
		Op(EAcParticleOperation::Create, 1.25, 0),
		Op(EAcParticleOperation::Create, 1.25, 0),
		Op(EAcParticleOperation::Create, 1.5, 17),
		Op(EAcParticleOperation::Create, 1.75, 17, 999),
		Op(EAcParticleOperation::Create, 2.0, 18, 2)}});
	UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Owner);
	Program->RegisterComponent();
	TStrongObjectPtr<UAcEffectsDomain> Effects(NewObject<UAcEffectsDomain>());
	TUniquePtr<AcParticleCellFrame> Cells = MakeUnique<AcParticleCellFrame>();
	Cells->epoch = 1;
	Cells->flags = AC_PARTICLE_CELLS_READY | AC_PARTICLE_CELLS_COMPLETE;
	Cells->count = 1;
	Cells->cells[0] = {0xA9B40001, AC_PARTICLE_CELL_ELIGIBLE};
	Effects->ParticleCells.Consume(*Cells, 1, 1, 1);
	TestTrue(TEXT("Canonical owner starts"), Program->InitializeProgram(Library, 1, nullptr, Effects.Get(), 0xA9B40001));
	UAcParticleComponent* First = Program->Emitters.FindChecked(17).Component;
	TestEqual(TEXT("Initial burst simulates before mesh readiness"), First->NumAlive, 1);
	TestNull(TEXT("Missing mesh does not create a renderer primitive"), First->GetParticlePrimitive(0));
	TestFalse(TEXT("Managed emitter does not also self-tick"), First->IsComponentTickEnabled());
	TestTrue(TEXT("Part frame and raw hook remain separate"), First->GetEmitterOriginUe().Equals(FVector(10, 20, 130)));
	// Two instanced scenery placements share an actor, but never a transform or ID table.
	UAcStaticParticleComponent* OtherPlacement = NewObject<UAcStaticParticleComponent>(Owner);
	OtherPlacement->SetupAttachment(Owner->GetRootComponent());
	OtherPlacement->SetRelativeLocation(FVector(500, -200, 40));
	OtherPlacement->RegisterComponent();
	TestTrue(TEXT("Second scenery placement starts independently"),
		OtherPlacement->InitializeProgram(Library, 1, nullptr, Effects.Get(), 0xA9B40001));
	UAcParticleComponent* OtherEmitter = OtherPlacement->Emitters.FindChecked(17).Component;
	TestTrue(TEXT("Scenery emitter uses placement rather than shared actor origin"),
		OtherEmitter->GetEmitterOriginUe().Equals(FVector(510, -180, 170)));
	TestTrue(TEXT("Matching authored emitter IDs remain independent"), OtherEmitter != First);
	OtherPlacement->DestroyComponent();
	TestFalse(TEXT("Placement teardown removes its emitter"), IsValid(OtherEmitter));
	TestTrue(TEXT("Placement teardown preserves its neighbour"), IsValid(First));
	Program->AdvanceProgram(0.25f);
	TestTrue(TEXT("Blocking create retains the exact instance"), Program->Emitters[17].Component == First);
	Program->AdvanceProgram(0.25f);
	UAcParticleComponent* Replacement = Program->Emitters[17].Component;
	TestFalse(TEXT("Normal replacement destroys, not drains, predecessor"), IsValid(First));
	TestEqual(TEXT("Newborn is not advanced by the previous frame"), Replacement->Clock, 0.0);
	AdvanceParticle(*Replacement, 10.0f);
	TestEqual(TEXT("Accidental regular tick cannot double-advance a managed emitter"), Replacement->Clock, 0.0);
	Program->AdvanceProgram(0.25f);
	TestTrue(TEXT("Stop retains occupied tail"), IsValid(Replacement) && Replacement->bStopped && Replacement->NumAlive == 1);
	TestFalse(TEXT("Stop cannot enable a second tick owner"), Replacement->IsComponentTickEnabled());
	Program->AdvanceProgram(0.25f);
	TestFalse(TEXT("Destroy removes tail immediately"), IsValid(Replacement));
	TestFalse(TEXT("Destroyed ID is released"), Program->Emitters.Contains(17));
	Program->AdvanceProgram(0.25f);
	TestTrue(TEXT("Anonymous creates allocate distinct retail-range IDs"),
		Program->Emitters.Contains(0xFFFF0000) && Program->Emitters.Contains(0xFFFF0001));
	UAcParticleComponent* Pending = Program->Emitters[0xFFFF0000].Component;
	Program->AdvanceProgram(0.25f);
	UAcParticleComponent* FailedReplacement = Program->Emitters[17].Component;
	Program->AdvanceProgram(0.25f);
	TestFalse(TEXT("Invalid replacement still destroys its predecessor"), IsValid(FailedReplacement));
	TestFalse(TEXT("Failed create does not claim an ID"), Program->Emitters.Contains(17));
	TestEqual(TEXT("Pending mesh does not suspend particle age"), Pending->Clock, 0.5);
	Pending->Visual = ReadyVisual; // Simulate asynchronous accepted visual completion.
	Program->AdvanceProgram(0.0f);
	TestEqual(TEXT("Visual readiness does not replay initial burst"), Pending->TotalEmitted, 1);
	TestEqual(TEXT("Visual readiness keeps current particle age"), Pending->Clock - Pending->Particles[0].Birth, 0.5);
	TestNotNull(TEXT("Only still-live slot gains geometry"), Pending->GetParticlePrimitive(0));
	Cells->cells[0].flags = 0;
	Effects->ParticleCells.Consume(*Cells, 1, 1, 1);
	Program->AdvanceProgram(0.0f);
	TestFalse(TEXT("Program forwards native parent cell rejection to its hook child"), Pending->GetParticlePrimitive(0)->IsVisible());
	Cells->cells[0].flags = AC_PARTICLE_CELL_ELIGIBLE;
	Effects->ParticleCells.Consume(*Cells, 1, 1, 1);
	Program->AdvanceProgram(0.0f);
	TestTrue(TEXT("The same parent cell restores its child without replay"), Pending->GetParticlePrimitive(0)->IsVisible());
	TestEqual(TEXT("Cell visibility does not recreate the emitter"), Pending->TotalEmitted, 1);
	Program->AdvanceProgram(0.25f);
	UAcParticleComponent* Short = Program->Emitters[18].Component;
	Program->AdvanceProgram(0.2f);
	TestFalse(TEXT("Finite unseen effect expires rather than replaying on mesh arrival"), IsValid(Short));
	TestFalse(TEXT("Natural expiry frees its owner table entry"), Program->Emitters.Contains(18));
	TWeakObjectPtr<UAcParticleComponent> Retained(Pending);
	Program->DestroyComponent();
	TestFalse(TEXT("Program teardown destroys remaining anonymous emitters"), Retained.IsValid());
	TestTrue(TEXT("Program teardown cancels all future source work"), Program->Queue.IsIdle());

	Spec.TotalParticles = 0;
	Spec.Lifespan = 2.0;
	Spec.StartTrans = 0.25f;
	Spec.FinalTrans = 0.75f;
	Library->EmitterInfos.Add(3, Spec);
	Spec.GfxId = 0;
	Library->EmitterInfos.Add(4, Spec);
	Setup.DefaultScript = 2;
	Library->Setups.Add(2, Setup);
	Library->Scripts.Add(2, {0.0, {Op(EAcParticleOperation::Create, 0.0, 20, 3),
		Op(EAcParticleOperation::Create, 0.0, 21, 4)}});
	UAcStaticParticleComponent* Placed = NewObject<UAcStaticParticleComponent>(Owner);
	Placed->RegisterComponent();
	Placed->SetPlacedState(0xA9B40001, true, false, false);
	TestTrue(TEXT("Placed owner starts the same interpreter"),
		Placed->InitializeProgram(Library, 2, nullptr, Effects.Get(), 0xA9B40001, false, false, true));
	TestEqual(TEXT("A slot source without a hardware GfxObj cannot create"), Placed->Emitters.Num(), 1);
	Placed->AdvanceProgram(0.25f);
	TArray<FAcParticleCard> Cards;
	const auto SaveCard = [&Cards](const FAcParticleCard& Card) { Cards.Add(Card); };
	Placed->VisitPlacedCards(FVector::ZeroVector, SaveCard);
	if (TestEqual(TEXT("Original View receives a slot while UE primitives are disabled"), Cards.Num(), 1))
	{
		TestEqual(TEXT("The slot carries interpolated opacity"), Cards[0].Opacity, 0.6875f);
		TestTrue(TEXT("The slot carries the resolved static part plus raw hook"),
			Cards[0].EmitterOrigin.Equals(FVector(10, 20, 130)));
	}
	Cards.Reset();
	Placed->SetPlacedState(0xA9B40002, true, false, false);
	Placed->VisitPlacedCards(FVector::ZeroVector, SaveCard);
	TestEqual(TEXT("Moving to an unadmitted cell hides the occupied slot"), Cards.Num(), 0);
	Placed->SetPlacedState(0xA9B40001, true, true, false);
	Placed->VisitPlacedCards(FVector::ZeroVector, SaveCard);
	TestEqual(TEXT("The same emitter returns across cells and view changes"), Cards.Num(), 1);
	TestEqual(TEXT("View and cell transitions do not recreate the emitter"), Placed->Creates, uint64(1));
	Placed->DestroyComponent();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleAdditiveStackDepthTest,
	"Mattekar.Particles.Presentation.AdditiveStackDepth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcParticleAdditiveStackDepthTest::RunTest(const FString&)
{
	// The candle glow (0x32000829): one quad reborn each second -- its gamma-space add must stay exact.
	FAcEmitterSpec Glow;
	Glow.EmitterType = 1;
	Glow.MaxParticles = 1;
	Glow.Birthrate = 1.0 / 30.0;
	Glow.Lifespan = 1.0;
	constexpr float CardHalfM = 1.0f;
	TestEqual(TEXT("A lone quad is its own stack"), UAcParticleComponent::AdditiveStackDepth(Glow, 1.0f, CardHalfM), 1.0f);
	// The torch flame (0x3200002F): a birth every 0.2 s living 2 s keeps ten quads alive.
	FAcEmitterSpec Flame = Glow;
	Flame.MaxParticles = 20;
	Flame.Birthrate = 0.2;
	Flame.Lifespan = 2.0;
	TestEqual(TEXT("Steady population is lifespan over interval"),
		UAcParticleComponent::AdditiveStackDepth(Flame, 1.0f, CardHalfM), 10.0f, 1.0e-4f);
	TestEqual(TEXT("Overlap scales the stacked share"),
		UAcParticleComponent::AdditiveStackDepth(Flame, 0.5f, CardHalfM), 5.5f, 1.0e-4f);
	TestEqual(TEXT("Zero overlap treats every quad alone"),
		UAcParticleComponent::AdditiveStackDepth(Flame, 0.0f, CardHalfM), 1.0f);
	TestEqual(TEXT("Quads born at one point stack whatever their size"),
		UAcParticleComponent::AdditiveStackDepth(Flame, 1.0f, 0.0f), 10.0f, 1.0e-4f);
	// A quad is sized where it is most opaque: born when it fades out, grown when it fades in.
	TestEqual(TEXT("Fading out peaks at the start scale"), UAcParticleComponent::PeakOpacityScale(0.1f, 6.0f, 0.0f, 1.0f), 0.1f);
	TestEqual(TEXT("Fading in peaks at the final scale"), UAcParticleComponent::PeakOpacityScale(0.1f, 6.0f, 1.0f, 0.0f), 6.0f);
	TestEqual(TEXT("Constant opacity takes the mean scale"),
		UAcParticleComponent::PeakOpacityScale(0.1f, 6.0f, 0.5f, 0.5f), 3.05f, 1.0e-4f);
	// The dungeon haze (0x32000406): 25 cards born up to 5 m apart, each growing 0.1 -> 6 while
	// it fades out. Counted as one stack it lit a dark room 25^1.2 over retail.
	FAcEmitterSpec Haze = Glow;
	Haze.MaxParticles = 25;
	Haze.Birthrate = 0.2;
	Haze.Lifespan = 5.0;
	Haze.MaxOffset = 5.0f;
	const float HazeDepth = UAcParticleComponent::AdditiveStackDepth(Haze, 1.0f, CardHalfM * 0.1f);
	TestTrue(TEXT("Cards scattered wider than themselves barely stack"), HazeDepth > 1.0f && HazeDepth < 1.05f);
	const float FadeInDepth = UAcParticleComponent::AdditiveStackDepth(Haze, 1.0f, CardHalfM * 6.0f);
	TestTrue(TEXT("A card brightest at full size stacks more than one brightest while small"), FadeInDepth > HazeDepth * 4.0f);
	TestTrue(TEXT("Scattered cards never stack more than cards born together"), FadeInDepth < 25.0f);
	Haze.MaxOffset = 0.0f;
	TestEqual(TEXT("Without scatter the whole population stacks"),
		UAcParticleComponent::AdditiveStackDepth(Haze, 1.0f, CardHalfM * 0.1f), 25.0f, 1.0e-4f);
	Flame.Lifespan = 100.0;
	TestEqual(TEXT("Population is capped by the slot count"),
		UAcParticleComponent::AdditiveStackDepth(Flame, 1.0f, CardHalfM), 20.0f, 1.0e-4f);
	Flame.Birthrate = 0.0;
	TestEqual(TEXT("A zero interval fills every slot"),
		UAcParticleComponent::AdditiveStackDepth(Flame, 1.0f, CardHalfM), 20.0f, 1.0e-4f);
	FAcEmitterSpec Trail = Flame;
	Trail.EmitterType = 2;
	TestEqual(TEXT("Per-meter trails lay quads along a path"),
		UAcParticleComponent::AdditiveStackDepth(Trail, 1.0f, CardHalfM), 1.0f);
	Trail.InitialParticles = 6;
	TestEqual(TEXT("An up-front burst is born stacked"),
		UAcParticleComponent::AdditiveStackDepth(Trail, 1.0f, CardHalfM), 6.0f, 1.0e-4f);
	Trail.InitialParticles = 50;
	TestEqual(TEXT("A burst is capped by the slot count"),
		UAcParticleComponent::AdditiveStackDepth(Trail, 1.0f, CardHalfM), 20.0f, 1.0e-4f);
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
