#include "AcParticles.h"
#include "AcAssetLibrary.h"
#include "AcParticleMaterials.h"
#include "AcRuntimeStaticMesh.h"
#include "AcEffectsDomain.h"
#include "AcStaticParticles.h"
#include "AcParticleTestWorld.h"
#include "AcPrimitiveDataSlots.h"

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
#include "MaterialDomain.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/StrongObjectPtr.h"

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
	TestEqual(TEXT("Per-primitive opacity is independent"), Second->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::ParticleOpacity], 0.3f);
	const FVector LeftCamera(-1000.0, 0.0, 0.0), RightCamera(2000.0, 0.0, 0.0);
	TestTrue(TEXT("Separate bounds reverse their global distance ordering with the camera"),
		(FVector::DistSquared(First->Bounds.Origin, LeftCamera) < FVector::DistSquared(Second->Bounds.Origin, LeftCamera)) !=
		(FVector::DistSquared(First->Bounds.Origin, RightCamera) < FVector::DistSquared(Second->Bounds.Origin, RightCamera)));
	First->Present(Unfaced, AcCenter, EAcParticleFacingMode::Full, &Camera, 0.3f);
	TestTrue(TEXT("Reused primitive starts in its fading material"), First->GetMaterial(0) == Visual.Surfaces[0].Fading);
	First->Present(Unfaced, AcCenter, EAcParticleFacingMode::Full, &Camera, 0.0f);
	TestFalse(TEXT("Zero opacity hides geometry without a singular transform"), First->IsVisible());
	// A particle beside the camera fades out rather than fill the view (#8270).
	const FBoxSphereBounds Local = Visual.Mesh->GetBounds();
	const FVector Middle = Unfaced.TransformPosition(Local.Origin);
	const double Radius = Local.SphereRadius * Unfaced.GetMaximumAxisScale();
	const FVector AtCamera = Middle + FVector(Radius, 0.0, 0.0);
	First->Present(Unfaced, AcCenter, EAcParticleFacingMode::Fixed, &AtCamera, 1.0f);
	TestFalse(TEXT("A particle at the camera is hidden"), First->IsVisible());
	const FVector NearCamera = Middle + FVector(Radius * 2.5, 0.0, 0.0);
	First->Present(Unfaced, AcCenter, EAcParticleFacingMode::Fixed, &NearCamera, 1.0f);
	const float NearOpacity = First->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::ParticleOpacity];
	TestTrue(TEXT("A particle near the camera is partly faded"), First->IsVisible() && NearOpacity > 0.0f && NearOpacity < 1.0f);
	const FVector FarCamera = Middle + FVector(Radius * 10.0, 0.0, 0.0);
	First->Present(Unfaced, AcCenter, EAcParticleFacingMode::Fixed, &FarCamera, 1.0f);
	TestEqual(TEXT("A particle away from the camera keeps its opacity"),
		First->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::ParticleOpacity], 1.0f);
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
	// Retail draws texel * min(1, light + luminosity): a fully luminous additive surface takes no
	// light and is composed after the tone curve; one that takes light (the blue portal swirl is
	// luminosity 0) stays in the scene's pre-tonemap pass, where its light is exposed.
	Binding.SurfaceType = 0x10101;
	Binding.BlendMode = Blend::Additive;
	Binding.TextureSourceId = 0;
	const auto AdditivePass = [&](float Luminosity, EMaterialTranslucencyPass& OutPass)
	{
		Binding.Luminosity = Luminosity;
		FAcParticleSurfaceMaterials Surface;
		FString SurfaceError;
		const UMaterial* Master = AcParticleMaterials::Create(Binding, nullptr, Surface, SurfaceError) && Surface.FullOpacity
			? Surface.FullOpacity->GetMaterial() : nullptr;
		if (Master)
		{
			OutPass = Master->TranslucencyPass;
		}
		return Master != nullptr;
	};
	EMaterialTranslucencyPass LuminousPass = MTP_BeforeDOF;
	EMaterialTranslucencyPass LitPass = MTP_AfterMotionBlur;
	if (TestTrue(TEXT("Luminous additive particle binds a master"), AdditivePass(1.0f, LuminousPass)))
	{
		TestTrue(TEXT("Luminous additive particle composes after the tone curve"), LuminousPass == MTP_AfterMotionBlur);
	}
	if (TestTrue(TEXT("Lit additive particle binds a master"), AdditivePass(0.0f, LitPass)))
	{
		TestTrue(TEXT("Lit additive particle stays in a pre-tonemap pass"), LitPass != MTP_AfterMotionBlur);
	}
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

#endif // WITH_DEV_AUTOMATION_TESTS
