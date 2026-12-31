#include "AcOriginalViewSceneDraws.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcOriginalViewDrawReport.h"
#include "AcOriginalViewEntities.h"
#include "AcNativeOriginalViewFrame.h"
#include "AcNativeParticleState.h"
#include "AcOriginalViewPlacedClipmaps.h"
#include "AcOriginalViewScene.h"
#include "AcParticleFacing.h"
#include "AcParticleTestWorld.h"
#include "AcRuntimeMaterialBinding.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "RHIGlobals.h"
#include "Templates/UniquePtr.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtrTemplates.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewParticleClipmapTest,
	"Mattekar.OriginalView.Scene.ParticleClipmap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewParticleClipmapTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	const FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(50.0f);
	FString Error;
	UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(Fixture.GetWorld(), Data,
		UMaterial::GetDefaultMaterial(MD_Surface), Error);
	if (!TestNotNull(TEXT("particle card mesh"), Mesh))
	{
		return false;
	}

	const auto Resolve = [](int32, FAcRuntimeMaterialBindingData& OutBinding,
		UTexture2D*&, AcOriginalView::FDraw&)
	{
		// The synthetic clip-map card stays textureless for NullRHI.
		OutBinding.SurfaceType = AcOriginalView::ClipmapSurface;
		OutBinding.BlendMode = EAcRuntimeMaterialBlendMode::Masked;
		return true;
	};
	AcOriginalView::FFrameTexturePins TexturePins;
	const AcOriginalViewScenePrivate::FParticleDraw Particle{{}, 0.25f, TexturePins};
	uint32 Missing = 0;
	AcOriginalView::FFrame Frame;
	AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity,
		FVector::ZeroVector, Frame, Missing, Resolve, nullptr, nullptr, false, &Particle);
	if (TestEqual(TEXT("fading clip-map particle is submitted"), Frame.Draws.Num(), 1))
	{
		const AcOriginalView::FDraw& Draw = Frame.Draws[0];
		TestEqual(TEXT("particle uses source alpha"), Draw.Blend, AcOriginalView::EBlend::Alpha);
		TestEqual(TEXT("lifetime opacity is retained"), Draw.Opacity, 0.25f);
		TestTrue(TEXT("faded coverage has no fixed cutout threshold"), Draw.AlphaReference == 0);
		TestFalse(TEXT("particle leaves scene depth untouched"), Draw.bWriteDepth);
	}

	Frame = {};
	AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity,
		FVector::ZeroVector, Frame, Missing, Resolve, nullptr);
	if (TestEqual(TEXT("ordinary clip-map is submitted"), Frame.Draws.Num(), 1))
	{
		TestTrue(TEXT("ordinary clip-map retains alpha test"), Frame.Draws[0].AlphaReference > 0);
		TestTrue(TEXT("ordinary clip-map still writes depth"), Frame.Draws[0].bWriteDepth);
	}

	// The sky path leaves this binding Masked at the shared particle filter.
	// This is the same filter input that world acid drips had before #7222.
	AcOriginalViewScenePrivate::FParticleEmitterDrawReport Report;
	Report.OccupiedSlots = 1;
	const AcOriginalViewScenePrivate::FParticleDraw Unconverted{{}, 0.25f, TexturePins, true, false, &Report};
	Frame = {};
	AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity,
		FVector::ZeroVector, Frame, Missing, Resolve, nullptr, nullptr, false, &Unconverted);
	TestEqual(TEXT("the unchanged Masked card is rejected"), Frame.Draws.Num(), 0);
	const FString Receipt = Report.Describe();
	TestTrue(TEXT("the report records the occupied slot and the actual blend rejection"),
		Receipt.Contains(TEXT("occupied_slots=1 submitted_sections=0")) &&
		Receipt.Contains(TEXT("filtered: Masked blend (1)")));
	TestEqual(TEXT("no missing card geometry"), Missing, uint32{0});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewScriptedAdditiveParticleTest,
	"Mattekar.OriginalView.Scene.ScriptedAdditiveParticle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewScriptedAdditiveParticleTest::RunTest(const FString&)
{
	// #7429: a Life Stone attune's sparks are an additive-alone surface on a scripted (census) emitter. Retail draws
	// them ONE/ONE like a static flame card; Original View used to drop every one of them.
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	const FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(50.0f);
	FString Error;
	UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(Fixture.GetWorld(), Data,
		UMaterial::GetDefaultMaterial(MD_Surface), Error);
	if (!TestNotNull(TEXT("particle card mesh"), Mesh))
	{
		AddError(Error);
		return false;
	}
	const auto Resolve = [](int32, FAcRuntimeMaterialBindingData& OutBinding, UTexture2D*&, AcOriginalView::FDraw&)
	{
		OutBinding.ColorArgb = 0xFFFFFFFF;
		OutBinding.SurfaceType = 0x10000u;
		OutBinding.BlendMode = EAcRuntimeMaterialBlendMode::Additive;
		return true;
	};
	AcOriginalView::FFrameTexturePins TexturePins;
	for (const bool bStatic : {false, true})
	{
		AcOriginalViewScenePrivate::FParticleEmitterDrawReport Report;
		const AcOriginalViewScenePrivate::FParticleDraw Particle{{}, 0.5f, TexturePins, false, bStatic, &Report};
		AcOriginalView::FFrame Frame;
		uint32 Missing = 0;
		AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity,
			FVector::ZeroVector, Frame, Missing, Resolve, nullptr, nullptr, false, &Particle);
		const TCHAR* const Source = bStatic ? TEXT("static") : TEXT("scripted");
		if (TestEqual(FString::Printf(TEXT("%s additive card is submitted"), Source), Frame.Draws.Num(), 1))
		{
			const AcOriginalView::FDraw& Draw = Frame.Draws[0];
			TestEqual(FString::Printf(TEXT("%s card blends ONE/ONE"), Source), Draw.Blend, AcOriginalView::EBlend::Additive);
			TestEqual(FString::Printf(TEXT("%s card is not fogged"), Source), Draw.Fog, AcOriginalView::EFogSource::Disabled);
			TestFalse(FString::Printf(TEXT("%s card leaves depth untouched"), Source), Draw.bWriteDepth);
		}
		TestFalse(FString::Printf(TEXT("%s card reports no blend rejection"), Source),
			Report.Describe().Contains(TEXT("filtered:")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewStaticAlphaDrawTest,
	"Mattekar.OriginalView.Scene.StaticAlphaLighting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewStaticAlphaDrawTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	const FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(50.0f);
	FString Error;
	UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(Fixture.GetWorld(), Data,
		UMaterial::GetDefaultMaterial(MD_Surface), Error);
	if (!TestNotNull(TEXT("static card mesh"), Mesh))
	{
		AddError(Error);
		return false;
	}
	AcOriginalViewScenePrivate::FOriginalViewRoomLighting Room;
	Room.Ambient = FVector3f(0.2f);
	FAcRuntimeMaterialBindingData Binding;
	Binding.ColorArgb = 0xFFFFFFFF;
	Binding.SurfaceType = 0x100;
	Binding.Translucency = 0.25f;
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Translucent;
	uint32 Missing = 0;
	const auto Resolve = [&](int32, FAcRuntimeMaterialBindingData& OutBinding,
		UTexture2D*&, AcOriginalView::FDraw&)
	{
		OutBinding = Binding;
		return true;
	};
	AcOriginalView::FFrame Frame;
	AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity,
		FVector::ZeroVector, Frame, Missing, Resolve, &Room);
	TestEqual(TEXT("static card submitted once"), Frame.Draws.Num(), 1);
	if (!Frame.Draws.IsEmpty())
	{
		const AcOriginalView::FDraw& Draw = Frame.Draws[0];
		TestTrue(TEXT("only the visible authored winding blends"), Draw.bCullClockwise);
		TestFalse(TEXT("deferred static alpha uses the installed directional light set"), Draw.bPrelit);
		TestFalse(TEXT("transparent card leaves depth untouched"), Draw.bWriteDepth);
		TestEqual(TEXT("surface translucency retained"), Draw.Opacity, 0.75f);
	}
	Binding.SurfaceType = 0;
	Binding.Translucency = 0.0f;
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Opaque;
	Frame = {};
	AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity,
		FVector::ZeroVector, Frame, Missing, Resolve, &Room);
	if (TestEqual(TEXT("opaque shell submitted"), Frame.Draws.Num(), 1))
	{
		TestTrue(TEXT("opaque shell retains its CPU room lighting"), Frame.Draws[0].bPrelit);
	}
	TestEqual(TEXT("no missing geometry"), Missing, uint32{0});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewEntityFadeCullTest,
	"Mattekar.OriginalView.Scene.EntityFadeCull",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewEntityFadeCullTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	const FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(50.0f);
	FString Error;
	UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(Fixture.GetWorld(), Data,
		UMaterial::GetDefaultMaterial(MD_Surface), Error);
	if (!TestNotNull(TEXT("entity mesh"), Mesh))
	{
		AddError(Error);
		return false;
	}
	AcOriginalViewEntityPart Part{};
	Part.diffuse = 1.0f;
	Part.translucency = 0.5f;
	AcOriginalView::FEntityDraw Entity;
	Entity.Part = &Part;
	const auto Resolve = [](int32, FAcRuntimeMaterialBindingData& OutBinding,
		UTexture2D*&, AcOriginalView::FDraw&)
	{
		OutBinding.ColorArgb = 0xFFFFFFFF;
		OutBinding.BlendMode = EAcRuntimeMaterialBlendMode::Opaque;
		return true;
	};
	AcOriginalView::FFrame Frame;
	AcOriginalViewScenePrivate::FOriginalViewRoomLighting Room;
	Room.Ambient = FVector3f(0.2f);
	uint32 Missing = 0;
	AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity, FVector::ZeroVector,
		Frame, Missing, Resolve, &Room, nullptr, false, nullptr, nullptr, &Entity);
	if (TestEqual(TEXT("faded entity surface submitted once"), Frame.Draws.Num(), 1))
	{
		const AcOriginalView::FDraw& Draw = Frame.Draws[0];
		TestTrue(TEXT("part fade retains clockwise culling"), Draw.bCullClockwise);
		TestEqual(TEXT("part fade uses source alpha blend"), Draw.Blend, AcOriginalView::EBlend::Alpha);
		TestEqual(TEXT("part opacity is applied once"), Draw.Opacity, 0.5f);
		TestFalse(TEXT("part fade leaves depth untouched"), Draw.bWriteDepth);
		TestFalse(TEXT("deferred entity uses the installed directional light"), Draw.bPrelit);
	}
	Part.translucency = 0.0f;
	Frame = {};
	AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity, FVector::ZeroVector,
		Frame, Missing, Resolve, &Room, nullptr, false, nullptr, nullptr, &Entity);
	if (TestEqual(TEXT("opaque entity surface submitted once"), Frame.Draws.Num(), 1))
	{
		TestTrue(TEXT("opaque entity keeps room lighting"), Frame.Draws[0].bPrelit);
	}
	TestEqual(TEXT("no missing geometry"), Missing, uint32{0});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewEntityPortalLightingTest,
	"Mattekar.OriginalView.Scene.EntityPortalLighting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewEntityPortalLightingTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	const FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(50.0f);
	FString Error;
	UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(Fixture.GetWorld(), Data,
		UMaterial::GetDefaultMaterial(MD_Surface), Error);
	if (!TestNotNull(TEXT("entity mesh"), Mesh))
	{
		AddError(Error);
		return false;
	}
	AcOriginalViewEntityPart Part{};
	Part.diffuse = 1.0f;
	const uint32 Rooms[] = {0, 0xA9B40178};
	AcOriginalView::FEntityDraw Entity;
	Entity.Part = &Part;
	Entity.RegisteredRooms = MakeArrayView(Rooms);
	const auto Resolve = [](int32, FAcRuntimeMaterialBindingData& Binding, UTexture2D*&, AcOriginalView::FDraw&)
	{
		Binding.ColorArgb = 0xFFFFFFFF;
		return true;
	};
	uint32 Missing = 0;
	AcOriginalView::FFrame LandscapeFrame;
	LandscapeFrame.ObjectAmbient = FVector3f(0.5f);
	AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity, FVector::ZeroVector,
		LandscapeFrame, Missing, Resolve, nullptr, nullptr, false, nullptr, nullptr, &Entity);
	if (TestEqual(TEXT("registered entity has one outdoor draw"), LandscapeFrame.Draws.Num(), 1))
	{
		TestFalse(TEXT("outdoor pass uses scene lighting"), LandscapeFrame.Draws[0].bPrelit);
	}
	const AcOriginalViewScenePrivate::FOriginalViewRoomLighting Room{{0, 1}, FVector3f(0.2f), {}, {}};
	AcOriginalView::FFrame RoomFrame;
	AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity, FVector::ZeroVector,
		RoomFrame, Missing, Resolve, &Room, nullptr, false, nullptr, nullptr, &Entity);
	if (TestEqual(TEXT("registered entity has one room draw"), RoomFrame.Draws.Num(), 1))
	{
		TestTrue(TEXT("room pass prelights the entity"), RoomFrame.Draws[0].bPrelit);
		TestEqual(TEXT("admitted whole part drops its clip window"), RoomFrame.Draws[0].Windows.Count, uint32{0});
		TestEqual(TEXT("room pass retains its ambient light"), RoomFrame.Vertices[0].PrelitDiffuse, Room.Ambient);
	}
	TestEqual(TEXT("all fixture geometry resolved"), Missing, uint32{0});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewEntitySurfaceCullTest,
	"Mattekar.OriginalView.Scene.EntitySurfaceCull",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewEntitySurfaceCullTest::RunTest(const FString&)
{
	using AcOriginalView::EBlend;
	using EMaterialBlend = EAcRuntimeMaterialBlendMode;
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	const FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(50.0f);
	FString Error;
	UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(Fixture.GetWorld(), Data,
		UMaterial::GetDefaultMaterial(MD_Surface), Error);
	if (!TestNotNull(TEXT("entity mesh"), Mesh))
	{
		AddError(Error);
		return false;
	}

	struct FSurfaceCase
	{
		const TCHAR* Name;
		uint32 SurfaceType;
		EMaterialBlend MaterialBlend;
		EBlend DrawBlend;
		bool bWriteDepth;
		uint8 AlphaReference;
	};
	const FSurfaceCase Cases[] = {
		{TEXT("source alpha"), 0x12u, EMaterialBlend::Translucent, EBlend::Alpha, false, 0},
		{TEXT("inverse alpha"), 0x212u, EMaterialBlend::Translucent, EBlend::InverseAlpha, false, 0},
		{TEXT("additive alpha"), 0x10102u, EMaterialBlend::Translucent, EBlend::AdditiveAlpha, false, 0},
		{TEXT("clipmap"), 0x4u, EMaterialBlend::Masked, EBlend::Opaque, true, 200},
	};
	AcOriginalViewEntityPart Part{};
	Part.diffuse = 1.0f;
	AcOriginalView::FEntityDraw Entity;
	Entity.Part = &Part;
	for (const FSurfaceCase& Case : Cases)
	{
		AcOriginalView::FFrame Frame;
		uint32 Missing = 0;
		AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity, FVector::ZeroVector,
			Frame, Missing, [&Case](int32, FAcRuntimeMaterialBindingData& OutBinding,
				UTexture2D*&, AcOriginalView::FDraw&)
			{
				OutBinding.SurfaceType = Case.SurfaceType;
				OutBinding.BlendMode = Case.MaterialBlend;
				return true;
			}, nullptr, nullptr, false, nullptr, nullptr, &Entity);
		if (TestEqual(Case.Name, Frame.Draws.Num(), 1))
		{
			const AcOriginalView::FDraw& Draw = Frame.Draws[0];
			TestTrue(FString::Printf(TEXT("%s culls clockwise faces"), Case.Name), Draw.bCullClockwise);
			TestEqual(FString::Printf(TEXT("%s retains its blend"), Case.Name), Draw.Blend, Case.DrawBlend);
			TestEqual(FString::Printf(TEXT("%s retains its depth-write setting"), Case.Name), Draw.bWriteDepth, Case.bWriteDepth);
			TestEqual(FString::Printf(TEXT("%s retains its alpha reference"), Case.Name), Draw.AlphaReference, Case.AlphaReference);
		}
		TestEqual(TEXT("no missing geometry"), Missing, uint32{0});
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewWeatherBlendTest,
	"Mattekar.OriginalView.Scene.WeatherBlend",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewWeatherBlendTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	const FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(50.0f);
	FString Error;
	UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(Fixture.GetWorld(), Data,
		UMaterial::GetDefaultMaterial(MD_Surface), Error);
	if (!TestNotNull(TEXT("weather layer mesh"), Mesh))
	{
		AddError(Error);
		return false;
	}
	const auto Resolve = [](int32, FAcRuntimeMaterialBindingData& OutBinding,
		UTexture2D*&, AcOriginalView::FDraw&)
	{
		OutBinding.SurfaceType = 0x10112;
		OutBinding.Translucency = 0.5f;
		OutBinding.BlendMode = EAcRuntimeMaterialBlendMode::Additive;
		return true;
	};
	uint32 Missing = 0;
	AcOriginalView::FFrame Frame;
	AcOriginalViewScenePrivate::FSkyDraw Sky;
	Sky.Layer = AcOriginalView::ESkyLayer::Translucent;
	Sky.ScheduledOpacity = 1.0f;
	AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity,
		FVector::ZeroVector, Frame, Missing, Resolve, nullptr, &Sky);
	if (TestEqual(TEXT("rain layer submitted"), Frame.Draws.Num(), 1))
	{
		const AcOriginalView::FDraw& Draw = Frame.Draws[0];
		TestEqual(TEXT("black rain background remains additive"), Draw.Blend, AcOriginalView::EBlend::AdditiveAlpha);
		TestEqual(TEXT("sampled transparency replaces authored half opacity"), Draw.Opacity, 1.0f);
		TestEqual(TEXT("rain stays in its immediate sky pass"), Draw.DeferredQueue, uint8{0});
		TestFalse(TEXT("rain leaves depth untouched"), Draw.bWriteDepth);
		TestEqual(TEXT("the server's fog adds nothing to additive rain"), Draw.Fog, AcOriginalView::EFogSource::Disabled);
	}
	TestEqual(TEXT("no missing rain geometry"), Missing, uint32{0});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewServerFogTest,
	"Mattekar.OriginalView.Scene.ServerFog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewServerFogTest::RunTest(const FString&)
{
	AcOriginalView::FFrame Frame;
	Frame.LightDirection = FVector3f(0.0f, 0.0f, 1.0f);
	FAcNativeEnvironment Environment;
	Environment.AmbientColor = 0xFF5A0000u;
	Environment.AmbientSourceColor = 0xFF960000u;
	Environment.AmbientLevel = 0.6f;
	Environment.FogFarMeters = 50.0f;
	Environment.FogColor = 0xFF960000u;
	Environment.bFogsSky = true;
	AcOriginalViewScenePrivate::ApplyNativeEnvironment(Environment, Frame);
	TestEqual(TEXT("the fog ends at 50 m"), Frame.FogRangeCentimeters, FVector2f(0.0f, 5000.0f));
	TestEqual(TEXT("in the server's color"), Frame.FogColor, FVector3f(150.0f / 255.0f, 0.0f, 0.0f));
	TestTrue(TEXT("over the sky too"), Frame.bFogsSky);
	TestEqual(TEXT("objects take the scaled light"), Frame.ObjectAmbient, FVector3f(90.0f / 255.0f, 0.0f, 0.0f));
	TestTrue(TEXT("terrain takes it without the sun's share"),
		Frame.TerrainAmbient.Equals(FVector3f(0.4f * 150.0f / 255.0f, 0.0f, 0.0f)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewPlacedClipmapAddressTest,
	"Mattekar.OriginalView.Scene.PlacedClipmapAddress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewPlacedClipmapAddressTest::RunTest(const FString&)
{
	// #6406: the address follows the surface type, variant and UVs, never the texture. A textured surface needs a texture
	// resource, which only a process that can render creates, so the surface stays textureless to run headless too.
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(50.0f);
	Data.Vertices[1].Uv = FVector2f(1.0f, 0.0f);
	Data.Vertices[2].Uv = FVector2f(1.0f, 1.0f);
	const auto Resolve = [&](int32, FAcRuntimeMaterialBindingData& OutBinding,
		UTexture2D*& OutTexture, AcOriginalView::FDraw&)
	{
		OutBinding.SurfaceType = AcOriginalView::ClipmapSurface;
		OutBinding.BlendMode = EAcRuntimeMaterialBlendMode::Masked;
		OutBinding.TextureVariant = AcOriginalView::PlacedClipmapTextureVariant;
		OutTexture = nullptr;
		return true;
	};
	const auto CheckAddress = [&](const TCHAR* Label, FVector2f LastUv, bool bClamp)
	{
		Data.Vertices[3].Uv = LastUv;
		FString Error;
		const UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(Fixture.GetWorld(), Data,
			UMaterial::GetDefaultMaterial(MD_Surface), Error);
		if (!TestNotNull(TEXT("placed clip-map mesh"), Mesh))
		{
			AddError(Error);
			return;
		}
		AcOriginalView::FFrame Frame;
		const AcOriginalViewScenePrivate::FOriginalViewRoomLighting Room;
		uint32 Missing = 0;
		AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity,
			FVector::ZeroVector, Frame, Missing, Resolve, &Room);
		if (TestEqual(TEXT("placed clip-map submitted"), Frame.Draws.Num(), 1))
		{
			TestEqual(Label, Frame.Draws[0].bClampTexture, bClamp);
		}
	};
	CheckAddress(TEXT("unit tile clamps at its edges"), FVector2f(0.0f, 1.0f), true);
	CheckAddress(TEXT("U outside the tile selects wrap"), FVector2f(1.5f, 1.0f), false);
	CheckAddress(TEXT("V outside the tile selects wrap"), FVector2f(0.0f, -0.25f), false);

	// #9237: a landblock static has the same clip-map pass with no room. Seen from indoors, it keeps the landscape's fog.
	Data.Vertices[3].Uv = FVector2f(0.0f, 1.0f);
	FString Error;
	const UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(Fixture.GetWorld(), Data,
		UMaterial::GetDefaultMaterial(MD_Surface), Error);
	if (!TestNotNull(TEXT("outdoor clip-map mesh"), Mesh))
	{
		AddError(Error);
		return false;
	}
	AcOriginalView::FFrame Frame;
	Frame.bActorFogValid = true;
	const AcOriginalViewScenePrivate::FOriginalViewRoomLighting Room;
	uint32 Missing = 0;
	for (const AcOriginalViewScenePrivate::FOriginalViewRoomLighting* Lighting : {&Room, static_cast<decltype(&Room)>(nullptr)})
	{
		AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity,
			FVector::ZeroVector, Frame, Missing, Resolve, Lighting);
	}
	if (TestEqual(TEXT("indoor and outdoor clip maps submitted"), Frame.Draws.Num(), 2))
	{
		TestEqual(TEXT("both take the deferred alpha reference"), Frame.Draws[1].AlphaReference, Frame.Draws[0].AlphaReference);
		TestEqual(TEXT("both take the deferred queue"), Frame.Draws[1].DeferredQueue, Frame.Draws[0].DeferredQueue);
		TestEqual(TEXT("a room's clip map takes actor fog"), Frame.Draws[0].Fog, AcOriginalView::EFogSource::Actor);
		TestEqual(TEXT("an outdoor clip map keeps landscape fog"), Frame.Draws[1].Fog, AcOriginalView::FDraw{}.Fog);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewClipmapAddressPixelsTest,
	"Mattekar.OriginalView.Scene.ClipmapAddressPixels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewClipmapAddressPixelsTest::RunTest(const FString&)
{
	// #9186: a DXT5 clip map (the iron grate, GfxObj 0x010018E0) chose wrap for its tiled UVs, then the rasterizer
	// clamped it anyway. Only drawn pixels show the sampler, so this needs a process that can render.
	if (!FApp::CanEverRender() || GUsingNullRHI)
	{
		AddInfo(TEXT("The clip-map address comparison requires a rendering RHI."));
		return true;
	}
	TStrongObjectPtr<UTexture2D> Texture(UTexture2D::CreateTransient(8, 8, PF_DXT5));
	if (!TestNotNull(TEXT("compressed clip-map texture"), Texture.Get()))
	{
		return false;
	}
	Texture->SRGB = false;
	// Two rows of two opaque blocks: the left half of the tile is red, the right half blue.
	constexpr uint8 Red[] = {255, 255, 0, 0, 0, 0, 0, 0, 0x00, 0xF8, 0x00, 0xF8, 0, 0, 0, 0};
	constexpr uint8 Blue[] = {255, 255, 0, 0, 0, 0, 0, 0, 0x1F, 0x00, 0x1F, 0x00, 0, 0, 0, 0};
	FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
	uint8* Blocks = static_cast<uint8*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
	for (int32 Block = 0; Block < 4; ++Block)
	{
		FMemory::Memcpy(Blocks + Block * 16, Block % 2 == 0 ? Red : Blue, 16);
	}
	Mip.BulkData.Unlock();
	Texture->UpdateResource();
	// The same tile as an indexed source image decodes.
	TStrongObjectPtr<UTexture2D> Indexed(UTexture2D::CreateTransient(8, 8, PF_B8G8R8A8));
	if (!TestNotNull(TEXT("indexed clip-map texture"), Indexed.Get()))
	{
		return false;
	}
	Indexed->SRGB = false;
	FTexture2DMipMap& IndexedMip = Indexed->GetPlatformData()->Mips[0];
	FColor* Texels = static_cast<FColor*>(IndexedMip.BulkData.Lock(LOCK_READ_WRITE));
	for (int32 Texel = 0; Texel < 64; ++Texel)
	{
		Texels[Texel] = Texel % 8 < 4 ? FColor(255, 0, 0) : FColor(0, 0, 255);
	}
	IndexedMip.BulkData.Unlock();
	Indexed->UpdateResource();
	FlushRenderingCommands();

	const FIntPoint Size(64, 8);
	TStrongObjectPtr<UTextureRenderTarget2D> Target(NewObject<UTextureRenderTarget2D>());
	Target->bForceLinearGamma = true;
	Target->InitCustomFormat(Size.X, Size.Y, PF_B8G8R8A8, true);
	Target->UpdateResourceImmediate(false);
	FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
	if (!TestNotNull(TEXT("clip-map render target"), Resource))
	{
		return false;
	}

	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	constexpr float HalfSize = 50.0f;
	// Placed in a room, from the scenery archive, or placed outdoors on a landblock (#9205).
	enum class ESource { Placed, Scenery, Landblock };
	const auto CheckPixel = [&](const TCHAR* Label, UTexture2D* Image, ESource Source, float Tiles,
		int32 Column, const FColor& Expected)
	{
		FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(HalfSize);
		Data.Vertices[1].Uv = FVector2f(Tiles, 0.0f);
		Data.Vertices[2].Uv = FVector2f(Tiles, 1.0f);
		Data.Vertices[3].Uv = FVector2f(0.0f, 1.0f);
		FString Error;
		const UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(Fixture.GetWorld(), Data,
			UMaterial::GetDefaultMaterial(MD_Surface), Error);
		if (!TestNotNull(TEXT("clip-map mesh"), Mesh))
		{
			AddError(Error);
			return;
		}
		const auto Resolve = [&](int32, FAcRuntimeMaterialBindingData& OutBinding,
			UTexture2D*& OutTexture, AcOriginalView::FDraw&)
		{
			OutBinding.SurfaceType = AcOriginalView::ClipmapSurface;
			OutBinding.BlendMode = EAcRuntimeMaterialBlendMode::Masked;
			OutBinding.TextureSourceId = 0x06003E5D;
			OutBinding.TextureVariant = Source == ESource::Placed ? AcOriginalView::PlacedClipmapTextureVariant : 0;
			OutTexture = Image;
			return true;
		};
		AcOriginalView::FFrame Frame;
		uint32 Missing = 0;
		AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity, FVector::ZeroVector,
			Frame, Missing, Resolve, nullptr, nullptr, Source == ESource::Scenery);
		if (!TestEqual(TEXT("clip-map submitted"), Frame.Draws.Num(), 1))
		{
			return;
		}
		Frame.Size = Size;
		Frame.TextureFiltering = AcOriginalView::ETextureFiltering::Bilinear;
		// The quad's Y and Z fill the target, left to right along U.
		Frame.ViewProjection = FMatrix44f(FPlane4f(0, 0, 0, 0), FPlane4f(1.0f / HalfSize, 0, 0, 0),
			FPlane4f(0, 1.0f / HalfSize, 0, 0), FPlane4f(0, 0, 0.5f, 1));
		Frame.Draws[0].Emissive = 1.0f;
		Frame.Draws[0].bCullClockwise = false;
		ENQUEUE_RENDER_COMMAND(AcClipmapPixels)(
			[Resource, Frame = MoveTemp(Frame)](FRHICommandListImmediate& Commands)
			{
				AcOriginalView::Draw(Commands, Resource->GetRenderTargetTexture(), Frame);
			});
		TArray<FColor> Pixels;
		FReadSurfaceDataFlags Flags(RCM_UNorm);
		Flags.SetLinearToGamma(false);
		if (!TestTrue(TEXT("clip-map target can be read back"),
			Resource->ReadPixels(Pixels, Flags) && Pixels.Num() == Size.X * Size.Y))
		{
			return;
		}
		const FColor Pixel = Pixels[(Size.Y / 2) * Size.X + Column];
		TestTrue(FString::Printf(TEXT("%s: %s, expected %s"), Label, *Pixel.ToString(), *Expected.ToString()),
			FMath::Abs(Pixel.R - Expected.R) <= 1 && FMath::Abs(Pixel.B - Expected.B) <= 1);
	};
	// Column 40 of two tiles is a quarter into the second one: its red half when the image repeats, the stretched
	// blue edge when it does not. The last column of one tile would blend in the red of a repeat.
	CheckPixel(TEXT("a tiled placed section repeats"), Texture.Get(), ESource::Placed, 2.0f, 40, FColor(255, 0, 0));
	CheckPixel(TEXT("a tiled scenery section repeats"), Texture.Get(), ESource::Scenery, 2.0f, 40, FColor(255, 0, 0));
	CheckPixel(TEXT("a single placed tile clamps at its edge"), Texture.Get(), ESource::Placed, 1.0f, 63, FColor(0, 0, 255));
	CheckPixel(TEXT("a single scenery tile clamps at its edge"), Texture.Get(), ESource::Scenery, 1.0f, 63, FColor(0, 0, 255));
	CheckPixel(TEXT("a tiled indexed scenery section repeats"), Indexed.Get(), ESource::Scenery, 2.0f, 40, FColor(255, 0, 0));
	CheckPixel(TEXT("a single indexed scenery tile clamps at its edge"), Indexed.Get(), ESource::Scenery, 1.0f, 63,
		FColor(0, 0, 255));
	CheckPixel(TEXT("a tiled landblock section repeats"), Texture.Get(), ESource::Landblock, 2.0f, 40, FColor(255, 0, 0));
	CheckPixel(TEXT("a single landblock tile clamps at its edge"), Texture.Get(), ESource::Landblock, 1.0f, 63,
		FColor(0, 0, 255));
	CheckPixel(TEXT("a tiled indexed landblock section repeats"), Indexed.Get(), ESource::Landblock, 2.0f, 40, FColor(255, 0, 0));
	CheckPixel(TEXT("a single indexed landblock tile clamps at its edge"), Indexed.Get(), ESource::Landblock, 1.0f, 63,
		FColor(0, 0, 255));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewParticleAddressTest,
	"Mattekar.OriginalView.Scene.ParticleAddress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewParticleAddressTest::RunTest(const FString&)
{
	// #7430: a hit splatter's card is one triangle whose authored UVs span U 0.69..2.31 and V 0.90..1.90 (GfxObj
	// 0x010014E3). Retail wraps them onto the blob; a clamped sampler reads only transparent edge texels, so every
	// melee and missile impact vanished from Original View. A card inside one tile still clamps at its edges.
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(50.0f);
	Data.Vertices[1].Uv = FVector2f(1.0f, 0.0f);
	Data.Vertices[2].Uv = FVector2f(1.0f, 1.0f);
	const auto Resolve = [](int32, FAcRuntimeMaterialBindingData& OutBinding, UTexture2D*&, AcOriginalView::FDraw&)
	{
		// The splatter's surface 0x08000C51 is Base1ClipMap with Alpha.
		OutBinding.SurfaceType = 0x104u;
		OutBinding.BlendMode = EAcRuntimeMaterialBlendMode::Translucent;
		return true;
	};
	AcOriginalView::FFrameTexturePins TexturePins;
	const auto CheckAddress = [&](const TCHAR* Label, FVector2f LastUv, bool bClamp)
	{
		Data.Vertices[3].Uv = LastUv;
		FString Error;
		const UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(Fixture.GetWorld(), Data,
			UMaterial::GetDefaultMaterial(MD_Surface), Error);
		if (!TestNotNull(TEXT("particle card mesh"), Mesh))
		{
			AddError(Error);
			return;
		}
		const AcOriginalViewScenePrivate::FParticleDraw Particle{{}, 1.0f, TexturePins};
		AcOriginalView::FFrame Frame;
		uint32 Missing = 0;
		AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, FTransform::Identity,
			FVector::ZeroVector, Frame, Missing, Resolve, nullptr, nullptr, false, &Particle);
		if (TestEqual(TEXT("particle card submitted"), Frame.Draws.Num(), 1))
		{
			TestEqual(Label, Frame.Draws[0].bClampTexture, bClamp);
		}
	};
	CheckAddress(TEXT("a card inside one tile clamps at its edges"), FVector2f(0.0f, 1.0f), true);
	CheckAddress(TEXT("a card past the tile in U wraps"), FVector2f(2.31f, 1.0f), false);
	CheckAddress(TEXT("a card past the tile in V wraps"), FVector2f(0.0f, 1.9f), false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewStaticParticleOrderTest,
	"Mattekar.OriginalView.Scene.StaticParticleOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewStaticParticleOrderTest::RunTest(const FString&)
{
	using namespace AcOriginalViewScenePrivate;
	constexpr uint32 Cell = 0x019E0114;
	const FVector Camera(100.0, 200.0, 300.0);
	TMap<uint32, TArray<FOriginalViewParticlePlacement>> ByCell;
	const auto Add = [&](uint32 Model, const FVector& Offset, bool bStatic)
	{
		FOriginalViewParticlePlacement& Placement = ByCell.FindOrAdd(Cell).AddDefaulted_GetRef();
		Placement.Model = Model;
		Placement.Transform.SetLocation(Camera + Offset);
		Placement.Opacity = 0.75f;
		Placement.bStaticParticle = bStatic;
	};
	// Static programs arrive before the census. Their relative alpha order must
	// still follow depth after those two sources have joined the cell's list.
	Add(1, FVector(0, 100, 0), true);
	Add(2, FVector(0, 1000, 0), true);
	Add(3, FVector(5000, 1000, 0), false);
	Add(5, FVector(0, 3000, 0), false);
	FOriginalViewParticlePlacement& OtherCell = ByCell.FindOrAdd(Cell + 1).AddDefaulted_GetRef();
	OtherCell.Model = 4;
	OtherCell.Transform.SetLocation(Camera + FVector(0, 5000, 0));
	SortOriginalViewCellParticles(ByCell, Camera, FVector::RightVector);
	const TArray<FOriginalViewParticlePlacement>& Cards = ByCell.FindChecked(Cell);
	TestEqual(TEXT("far census card precedes static cards"), Cards[0].Model, uint32{5});
	TestEqual(TEXT("far static card follows farther census card"), Cards[1].Model, uint32{2});
	TestEqual(TEXT("equal forward depth preserves mixed-source admission order"), Cards[2].Model, uint32{3});
	TestEqual(TEXT("near static card blends after census cards"), Cards[3].Model, uint32{1});
	TestEqual(TEXT("depth uses the camera and forward axis, not radial distance"), Cards[2].ViewDepth, 1000.0);
	TestEqual(TEXT("sorting preserves opacity"), Cards[0].Opacity, 0.75f);
	TestEqual(TEXT("another cell stays separate"), ByCell.FindChecked(Cell + 1).Num(), 1);
	SortOriginalViewCellParticles(ByCell, Camera, -FVector::RightVector);
	TestEqual(TEXT("view direction reverses the blend order"), Cards[0].Model, uint32{1});
	TestEqual(TEXT("ties remain stable on the reversed view"), Cards[1].Model, uint32{2});
	TestEqual(TEXT("far census card moves behind static cards in reversed view"), Cards[3].Model, uint32{5});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewCensusParticleOwnersTest,
	"Mattekar.OriginalView.Scene.CensusParticleOwners",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewCensusParticleOwnersTest::RunTest(const FString&)
{
	using namespace AcOriginalViewScenePrivate;
	constexpr uint32 Cell = 0xDA55001D;
	constexpr uint32 Drawn = 0x01001132;
	const auto MakeOwner = [&](bool bPresent, uint32 RowFlags)
	{
		FAcNativeParticleOwner Owner;
		Owner.bPresent = bPresent;
		FAcNativeParticleEmitter& Emitter = Owner.Emitters.Add(1);
		Emitter.Census.max_emit_distance_m = 100.0f;
		Emitter.Census.occupied_count = 1;
		Emitter.Range.flags = AC_PARTICLE_VISUAL_CHILD_CELL_PRESENT;
		Emitter.Range.child_cell_id = Cell;
		Emitter.Range.child_origin = {82.0f, 98.5f, 20.0f};
		AcParticleVisualState& State = Emitter.States.AddZeroed_GetRef();
		State.flags = RowFlags;
		State.cell_id = Cell;
		State.base_gfx_id = Drawn;
		State.origin = {82.0f, 98.5f, 20.0f};
		State.rotation.w = 1.0f;
		State.scale = {1.0f, 1.0f, 1.0f};
		State.material_alpha = 0.5f;
		return Owner;
	};
	// #7120: a ground item a script event re-owned is in the census but need not be in the presentation object
	// list; every present owner draws once, and an absent owner or a NoDraw row draws nothing.
	TMap<uint32, FAcNativeParticleOwner> Owners;
	Owners.Add(0x80008CEC, MakeOwner(true, 0));
	Owners.Add(0x8000B33D, MakeOwner(true, 0));
	Owners.Add(0x80008D6A, MakeOwner(false, 0));
	Owners.Add(0x80008CF6, MakeOwner(true, AC_PARTICLE_VISUAL_NODRAW));
	FAcNativeParticleState Census;
	Census.ConsumeSimulated(1, 1, MoveTemp(Owners));
	FAcParticleDrawPolicy Policy;
	const FIntVector Origin(0, 0, 0);
	AcParticleVisualRange Probe{};
	Probe.child_cell_id = Cell;
	Probe.child_origin = {82.0f, 98.5f, 20.0f};
	const FVector Camera = FAcNativeParticleState::ChildOrigin(Probe, Origin) + FVector(300.0, 0.0, 0.0);
	TMap<uint32, TArray<FOriginalViewParticlePlacement>> ByCell;
	CollectOriginalViewCensusParticles(Census,
		[&Policy](uint32 GfxId) { return GfxId == Drawn ? &Policy : nullptr; }, Origin, FAcParticleViewSettings{},
		Camera, [](uint32 Id) { return Id == Cell; }, ByCell);
	const TArray<FOriginalViewParticlePlacement>* Cards = ByCell.Find(Cell);
	TestEqual(TEXT("each present owner's row draws once"), Cards ? Cards->Num() : 0, 2);
	TestEqual(TEXT("the row keeps its model"), Cards && Cards->Num() ? (*Cards)[0].Model : 0u, Drawn);
	TestEqual(TEXT("the row keeps its alpha"), Cards && Cards->Num() ? (*Cards)[0].Opacity : 0.0f, 0.5f);

	ByCell.Reset();
	CollectOriginalViewCensusParticles(Census, [](uint32) { return nullptr; }, Origin, FAcParticleViewSettings{},
		Camera, [](uint32 Id) { return Id == Cell; }, ByCell);
	TestTrue(TEXT("a model with no draw policy draws nothing"), ByCell.IsEmpty());

	FObjectDrawReport Report;
	Report.ObjectId = 0x80008CEC;
	const auto FindPolicy = [&Policy](uint32 GfxId) { return GfxId == Drawn ? &Policy : nullptr; };
	CollectOriginalViewCensusParticles(Census, FindPolicy, Origin, FAcParticleViewSettings{},
		Camera + FVector(20000.0, 0.0, 0.0), [](uint32) { return true; }, ByCell, &Report);
	CollectOriginalViewCensusParticles(Census, FindPolicy, Origin, FAcParticleViewSettings{},
		Camera, [](uint32) { return false; }, ByCell, &Report, true);
	if (TestEqual(TEXT("only the requested owner is reported, separately for each pass"), Report.Emitters.Num(), 2))
	{
		TestTrue(TEXT("out-of-range creation reports distance"), Report.Emitters[0].Describe().Contains(TEXT("culled: distance (1)")));
		TestTrue(TEXT("the invisible room reports the cell decision"), Report.Emitters[1].Describe().Contains(TEXT("culled: cell visibility (1)")));
	}
	TestTrue(TEXT("reporting culled cards submits no placements"), ByCell.IsEmpty());

	const TUniquePtr<AcBridgeFrame> Capture = MakeUnique<AcBridgeFrame>();
	Capture->header.object_count = 1;
	Capture->particles.flags = AC_PARTICLE_FRAME_READY;
	Capture->particles.emitter_count = 1;
	Capture->particles.owners[0].object_id = Report.ObjectId;
	Capture->particles.owners[0].emitter_count = 1;
	Capture->particles.emitters[0].emitter_id = 1;
	Capture->particle_visuals.flags = AC_PARTICLE_VISUAL_FRAME_READY;
	Capture->particle_visuals.emitter_count = 1;
	Capture->particle_visuals.ranges[0].flags = AC_PARTICLE_VISUAL_RANGE_FAULT;
	TArray<FString> CaptureNotes;
	Report.AppendCaptureNotes(*Capture, CaptureNotes);
	if (TestEqual(TEXT("the source diagnostic reports the requested emitter's fault"), CaptureNotes.Num(), 1))
	{
		TestTrue(TEXT("the fault note explains why older geometry can still appear"),
			CaptureNotes[0].Contains(TEXT("emitter=00000001 source particle geometry capture fault")) &&
			CaptureNotes[0].Contains(TEXT("earlier geometry may still be retained")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewFixtureOwnershipTest,
	"Mattekar.OriginalView.Scene.FixtureOwnership.Collection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewFixtureOwnershipTest::RunTest(const FString&)
{
	using namespace AcOriginalViewScenePrivate;
	constexpr uint32 Sign = 70;
	constexpr uint32 OtherSign = 71;
	constexpr uint32 Setup = 0x02000290;
	TArray<FOriginalViewPlacement> Placements;
	for (int32 Order = 0; Order < 2; ++Order)
	{
		Placements.Reset();
		const uint32 First = Order == 0 ? Sign : OtherSign;
		const uint32 Second = Order == 0 ? OtherSign : Sign;
		AppendOriginalViewServerFixture({Setup, FTransform::Identity, 0.0, false, false, First}, Placements);
		AppendOriginalViewServerFixture({Setup, FTransform::Identity, 0.0, false, false, Second}, Placements);
		AppendOriginalViewServerFixture({Setup, FTransform::Identity, 0.0, false, false, First}, Placements);
		if (TestEqual(TEXT("collection preserves distinct same-pose objects in either order"), Placements.Num(), 2))
		{
			TestEqual(TEXT("first object's identity is retained"), Placements[0].ObjectId, First);
			TestEqual(TEXT("other object's fallback remains separate"), Placements[1].ObjectId, Second);
		}
	}
	Placements.Reset();
	Placements.Add({Setup, FTransform::Identity});
	AppendOriginalViewServerFixture({Setup, FTransform::Identity, 0.0, false, false, Sign}, Placements);
	TestEqual(TEXT("matching DAT placement still covers the fixture"), Placements.Num(), 1);
	TestEqual(TEXT("DAT placement keeps its independent draw identity"), Placements[0].ObjectId, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewFixtureGeometryOwnershipTest,
	"Mattekar.OriginalView.Scene.FixtureOwnership.Geometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewFixtureGeometryOwnershipTest::RunTest(const FString&)
{
	using namespace AcOriginalViewScenePrivate;
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	const FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(50.0f);
	FString Error;
	const UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(Fixture.GetWorld(), Data,
		UMaterial::GetDefaultMaterial(MD_Surface), Error);
	if (!TestNotNull(TEXT("fixture ownership mesh"), Mesh))
	{
		AddError(Error);
		return false;
	}
	constexpr uint32 Sign = 70;
	constexpr uint32 OtherSign = 71;
	AcOriginalViewEntityPart Part{};
	Part.object_id = Sign;
	AcOriginalView::FEntityDraw Entity;
	Entity.Part = &Part;
	AcOriginalView::FFrame Frame;
	uint32 Missing = 0;
	const auto Append = [&](uint32 FixtureObject, const AcOriginalView::FEntityDraw* EntityDraw, bool bSurfaceReady)
	{
		AppendOriginalViewGeometry(*Mesh, FTransform::Identity, FVector::ZeroVector, Frame, Missing,
			[&](int32, FAcRuntimeMaterialBindingData& Binding, UTexture2D*&, AcOriginalView::FDraw& Draw)
			{
				Binding.ColorArgb = 0xFFFFFFFF;
				Draw.FixtureObjectId = FixtureObject;
				return bSurfaceReady;
			}, nullptr, nullptr, false, nullptr, nullptr, EntityDraw);
	};
	Append(Sign, nullptr, true);
	Append(OtherSign, nullptr, true);
	Append(0, nullptr, true);
	TestEqual(TEXT("fixture and DAT geometry emitted"), Frame.Draws.Num(), 3);
	TestEqual(TEXT("prepared but unsubmitted part leaves fallback"), RemoveOriginalViewEntityOwnedFixtures(Frame.Draws), 0u);
	Append(0, &Entity, false);
	TestEqual(TEXT("unavailable entity surface leaves fallback"), RemoveOriginalViewEntityOwnedFixtures(Frame.Draws), 0u);
	Append(0, &Entity, true);
	if (!TestEqual(TEXT("ready entity emits geometry"), Frame.Draws.Num(), 4))
	{
		return false;
	}
	const uint32 EntityFirstVertex = Frame.Draws.Last().FirstVertex;
	TestEqual(TEXT("emitted entity removes only its fallback"), RemoveOriginalViewEntityOwnedFixtures(Frame.Draws), 1u);
	if (TestEqual(TEXT("other fixture, DAT and entity remain"), Frame.Draws.Num(), 3))
	{
		TestEqual(TEXT("other object's fallback stays visible"), Frame.Draws[0].FixtureObjectId, OtherSign);
		TestEqual(TEXT("DAT draw remains independent"), Frame.Draws[1].FixtureObjectId, 0u);
		TestEqual(TEXT("actual entity geometry owns the object"), Frame.Draws[2].EntityObjectId, Sign);
		TestEqual(TEXT("removal preserves vertex addressing"), Frame.Draws[2].FirstVertex, EntityFirstVertex);
	}
	Part.part_index = 1;
	Append(0, &Entity, true);
	TestEqual(TEXT("another part does not remove unrelated draws"), RemoveOriginalViewEntityOwnedFixtures(Frame.Draws), 0u);
	TestEqual(TEXT("unavailable surface was rejected"), Missing, 1u);
	return true;
}

#endif
