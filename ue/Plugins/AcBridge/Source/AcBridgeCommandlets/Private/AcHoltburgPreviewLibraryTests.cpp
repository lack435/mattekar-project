#include "AcHoltburgPreviewLibrary.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Interfaces/Interface_CollisionDataProvider.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "MeshUVChannelInfo.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoltburgPreviewMeshCameraQueriesTest,
	"Mattekar.Holtburg.PreviewMeshCameraQueries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHoltburgPreviewMeshCameraQueriesTest::RunTest(const FString& Parameters)
{
	// A transient audition mesh must supply camera-query triangles from its first
	// build, so the camera helper never has to edit CPU access on a live mesh.
	const TArray<FVector> Vertices = {
		FVector(0, 0, 0), FVector(100, 0, 0), FVector(100, 100, 0), FVector(0, 100, 0)};
	const TArray<int32> Triangles = {0, 1, 2, 0, 2, 3};
	const TArray<FLinearColor> Colors = {
		FLinearColor::White, FLinearColor::White, FLinearColor::White, FLinearColor::White};
	const TArray<FVector2D> UVs = {
		FVector2D(0, 0), FVector2D(1, 0), FVector2D(1, 1), FVector2D(0, 1)};
	UStaticMesh* Mesh = UAcHoltburgPreviewLibrary::CreateGrassMesh(
		Vertices, Triangles, Colors, UVs, UMaterial::GetDefaultMaterial(MD_Surface));
	if (!TestNotNull(TEXT("Transient preview mesh builds"), Mesh)) { return false; }
	TestTrue(TEXT("Transient preview mesh allows CPU access"), Mesh->bAllowCPUAccess);
	if (!TestTrue(TEXT("Preview mesh has render data"), Mesh->HasValidRenderData())) { return false; }
	TestTrue(TEXT("Render LOD keeps its CPU index copy"),
		Mesh->GetRenderData()->LODResources[0].IndexBuffer.GetAllowCPUAccess());
	FTriMeshCollisionData Collision;
	TestTrue(TEXT("Triangle collision data is available without a rebuild"),
		Mesh->GetPhysicsTriMeshData(&Collision, true));
	TestEqual(TEXT("Every rendered triangle is available to camera queries"), Collision.Indices.Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPropMeshAuthoredNormalsTest,
	"Mattekar.Holtburg.PropMeshAuthoredNormals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPropMeshAuthoredNormalsTest::RunTest(const FString& Parameters)
{
	// Two triangles meeting at a shallow ridge, their shared edge split as a placed prop's payload splits
	// every UV seam (#4194). The payload's smooth normal must survive the build; normals computed from the
	// split vertices would light each side by its own face.
	const TArray<FVector> Vertices = {
		FVector(0, 0, 0), FVector(100, 0, 20), FVector(0, 100, 0),
		FVector(100, 0, 20), FVector(100, 100, 0), FVector(0, 100, 0)};
	const TArray<int32> Triangles = {0, 2, 1, 3, 5, 4};
	const TArray<FLinearColor> Colors = {FLinearColor::White, FLinearColor::White, FLinearColor::White,
		FLinearColor::White, FLinearColor::White, FLinearColor::White};
	const TArray<FVector2D> UVs = {FVector2D(0, 0), FVector2D(1, 0), FVector2D(0, 1),
		FVector2D(0.5, 0), FVector2D(1, 1), FVector2D(0.5, 1)};
	const FVector Up(0, 0, 1);
	const TArray<FVector> Normals = {Up, Up, Up, Up, Up, Up};
	UMaterialInterface* Material = UMaterial::GetDefaultMaterial(MD_Surface);
	auto RenderedNormals = [](const UStaticMesh* Mesh)
	{
		TArray<FVector3f> Result;
		const FStaticMeshVertexBuffer& Buffer =
			Mesh->GetRenderData()->LODResources[0].VertexBuffers.StaticMeshVertexBuffer;
		for (uint32 Index = 0; Index < Buffer.GetNumVertices(); ++Index)
		{
			Result.Add(FVector3f(Buffer.VertexTangentZ(Index)));
		}
		return Result;
	};
	UStaticMesh* Authored = UAcHoltburgPreviewLibrary::CreatePropMesh(
		Vertices, Triangles, Colors, UVs, Normals, Material, FString());
	if (!TestNotNull(TEXT("A prop mesh with normals builds"), Authored) ||
		!TestTrue(TEXT("It has render data"), Authored->HasValidRenderData())) { return false; }
	for (const FVector3f& Normal : RenderedNormals(Authored))
	{
		TestTrue(TEXT("Every vertex keeps the authored normal"), Normal.Equals(FVector3f(Up), 0.02f));
	}
	UStaticMesh* Computed = UAcHoltburgPreviewLibrary::CreateGrassMesh(Vertices, Triangles, Colors, UVs, Material);
	if (TestNotNull(TEXT("The same geometry without normals builds"), Computed))
	{
		const TArray<FVector3f> Faces = RenderedNormals(Computed);
		TestTrue(TEXT("Without them each side takes its own face normal"),
			Faces.ContainsByPredicate([&Up](const FVector3f& Normal) { return !Normal.Equals(FVector3f(Up), 0.02f); }));
	}
	AddExpectedErrorPlain(TEXT("an unsaved mesh: 1 normals for 6 vertices"));
	TestNull(TEXT("A normal per vertex is required"), UAcHoltburgPreviewLibrary::CreatePropMesh(
		Vertices, Triangles, Colors, UVs, {Up}, Material, FString()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreviewMeshRefusalNamesCauseTest,
	"Mattekar.Holtburg.PreviewMeshRefusalNamesCause",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreviewMeshRefusalNamesCauseTest::RunTest(const FString& Parameters)
{
	// #4528: a Tomb gallery wall (34,486 vertices) came back as nothing, with no reason. An unsaved mesh
	// that size now builds, and every refusal raises a script error naming the input or limit (a
	// RuntimeError in editor Python).
	UMaterialInterface* Material = UMaterial::GetDefaultMaterial(MD_Surface);
	TArray<FVector> Vertices;
	TArray<FLinearColor> Colors;
	TArray<FVector2D> UVs;
	TArray<FVector> Normals;
	TArray<int32> Triangles;
	for (int32 Index = 0; Index < 34486; ++Index)
	{
		Vertices.Add(FVector(Index, Index % 2 * 100, 0));
		Colors.Add(FLinearColor::White);
		UVs.Add(FVector2D(0, 0));
		Normals.Add(FVector::UpVector);
		if (Index >= 2)
		{
			Triangles.Append({Index - 2, Index - 1, Index});
		}
	}
	TestNotNull(TEXT("An unsaved mesh the size of a Tomb gallery wall builds"), UAcHoltburgPreviewLibrary::CreatePropMesh(
		Vertices, Triangles, Colors, UVs, Normals, Material, FString()));
	// Only previews were relaxed: a saved asset with no folder budget of its own keeps the shipping default.
	AddExpectedErrorPlain(TEXT("/Game/Mattekar/Rendition/WorldArt/Docks/SM_BudgetProbe: 34486 vertices, past the budget of 20000"));
	TestNull(TEXT("A saved asset keeps the saved default budget"), UAcHoltburgPreviewLibrary::CreatePropMesh(
		Vertices, Triangles, Colors, UVs, Normals, Material, TEXT("/Game/Mattekar/Rendition/WorldArt/Docks/SM_BudgetProbe")));
	AddExpectedErrorPlain(TEXT("an unsaved mesh: 34486 colors and 34486 UVs for 34487 vertices"));
	Vertices.Add(FVector::ZeroVector);
	TestNull(TEXT("Mismatched vertex channels are refused"), UAcHoltburgPreviewLibrary::CreatePropMesh(
		Vertices, Triangles, Colors, UVs, Normals, Material, FString()));
	Vertices.SetNum(3);
	Colors.SetNum(3);
	UVs.SetNum(3);
	Normals.SetNum(3);
	Triangles = {0, 1, 2};
	Normals[1] = FVector::ZeroVector;
	AddExpectedErrorPlain(TEXT("an unsaved mesh: vertex 1 has a zero or non-finite normal"));
	TestNull(TEXT("A zero normal is refused"), UAcHoltburgPreviewLibrary::CreatePropMesh(
		Vertices, Triangles, Colors, UVs, Normals, Material, FString()));
	AddExpectedErrorPlain(TEXT("/Game/NotAKit/SM_Wall: not a folder a saved preview mesh may write"));
	TestNull(TEXT("A saved mesh outside the allowed folders is refused"), UAcHoltburgPreviewLibrary::CreateGrassMesh(
		Vertices, Triangles, Colors, UVs, Material, TEXT("/Game/NotAKit/SM_Wall")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSavedPreviewMeshBuildSettingsTest,
	"Mattekar.Holtburg.SavedPreviewMeshBuildSettings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSavedPreviewMeshBuildSettingsTest::RunTest(const FString& Parameters)
{
	// #4352: a saved mesh takes the full build, which stored half-float UVs (a quarter texel off on a 1024
	// atlas) and added an unused lightmap channel. Built to an unsaved package and discarded.
	const TArray<FVector> Vertices = {FVector(0, 0, 0), FVector(100, 0, 0), FVector(0, 100, 0)};
	const TArray<int32> Triangles = {0, 2, 1};
	const TArray<FLinearColor> Colors = {FLinearColor::White, FLinearColor::White, FLinearColor::White};
	// 1 - 2^-12 has no half-float: the nearest half rounds it to 1.
	const float Fine = 1.0f - 1.0f / 4096.0f;
	const TArray<FVector2D> UVs = {FVector2D(0, 0), FVector2D(Fine, 0), FVector2D(0, Fine)};
	const FVector Up(0, 0, 1);
	const TArray<FVector> Normals = {Up, Up, Up};
	UMaterialInterface* Material = UMaterial::GetDefaultMaterial(MD_Surface);
	const FString Root = TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_BuildSettingsTest_") +
		FGuid::NewGuid().ToString(EGuidFormats::Digits);
	TArray<UStaticMesh*> Built;
	ON_SCOPE_EXIT
	{
		for (UStaticMesh* Mesh : Built)
		{
			FAssetRegistryModule::AssetDeleted(Mesh);
			UPackage* Package = Mesh->GetPackage();
			Mesh->ClearFlags(RF_Public | RF_Standalone);
			Mesh->MarkAsGarbage();
			Package->SetDirtyFlag(false);
			Package->MarkAsGarbage();
		}
	};
	auto Check = [this, &Built, &Fine](const TCHAR* What, UStaticMesh* Mesh, bool bExpectAuthoredNormals)
	{
		if (!TestNotNull(What, Mesh)) { return; }
		Built.Add(Mesh);
		const FMeshBuildSettings& Settings = Mesh->GetSourceModel(0).BuildSettings;
		TestEqual(FString(What) + TEXT(": authored normals kept"), !Settings.bRecomputeNormals, bExpectAuthoredNormals);
		if (!TestTrue(FString(What) + TEXT(": has render data"), Mesh->HasValidRenderData())) { return; }
		const FStaticMeshVertexBuffer& Buffer = Mesh->GetRenderData()->LODResources[0].VertexBuffers.StaticMeshVertexBuffer;
		TestTrue(FString(What) + TEXT(": full-precision UVs"), Buffer.GetUseFullPrecisionUVs());
		TestEqual(FString(What) + TEXT(": no lightmap channel"), static_cast<int32>(Buffer.GetNumTexCoords()), 1);
		bool bFineKept = false;
		for (uint32 Index = 0; Index < Buffer.GetNumVertices(); ++Index)
		{
			const FVector2f UV = Buffer.GetVertexUV(Index, 0);
			bFineKept |= FMath::IsNearlyEqual(UV.X, Fine, 1e-6f) || FMath::IsNearlyEqual(UV.Y, Fine, 1e-6f);
		}
		TestTrue(FString(What) + TEXT(": a UV finer than a half float survives"), bFineKept);
	};
	Check(TEXT("Prop mesh"), UAcHoltburgPreviewLibrary::CreatePropMesh(
		Vertices, Triangles, Colors, UVs, Normals, Material, Root + TEXT("_Prop")), true);
	Check(TEXT("Grass mesh"), UAcHoltburgPreviewLibrary::CreateGrassMesh(
		Vertices, Triangles, Colors, UVs, Material, Root + TEXT("_Grass")), false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreviewMeshVertexColorEncodingTest,
	"Mattekar.Holtburg.PreviewMeshVertexColorEncoding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreviewMeshVertexColorEncodingTest::RunTest(const FString& Parameters)
{
	// A glTF import hands the material the authored vertex RGB; the engine build alone sRGB-encodes it, so an
	// audition tuned through it shipped differently through its glTF promotion (#4143). Alpha is linear either way.
	const FLinearColor Authored(0.1f, 0.5f, 0.25f, 0.2f);
	const TArray<FVector> Vertices = {FVector(0, 0, 0), FVector(100, 0, 0), FVector(0, 100, 0)};
	const TArray<int32> Triangles = {0, 1, 2};
	const TArray<FLinearColor> Colors = {Authored, Authored, Authored};
	const TArray<FVector2D> UVs = {FVector2D(0, 0), FVector2D(1, 0), FVector2D(0, 1)};
	UMaterialInterface* Material = UMaterial::GetDefaultMaterial(MD_Surface);
	auto RenderedColors = [](const UStaticMesh* Mesh)
	{
		TArray<FColor> Result;
		const FColorVertexBuffer& Buffer = Mesh->GetRenderData()->LODResources[0].VertexBuffers.ColorVertexBuffer;
		for (uint32 Index = 0; Index < Buffer.GetNumVertices(); ++Index)
		{
			Result.Add(Buffer.VertexColor(Index));
		}
		return Result;
	};
	auto ExpectColors = [this, &RenderedColors](const TCHAR* What, const UStaticMesh* Mesh, const FColor& Expected,
		int32 Tolerance)
	{
		if (!TestNotNull(What, Mesh) || !TestTrue(What, Mesh->HasValidRenderData()))
		{
			return;
		}
		const TArray<FColor> Rendered = RenderedColors(Mesh);
		TestEqual(FString::Printf(TEXT("%s: every corner is drawn"), What), Rendered.Num(), 3);
		for (const FColor& Color : Rendered)
		{
			TestTrue(FString::Printf(TEXT("%s: RGB %s is within %d of %s"), What, *Color.ToString(), Tolerance,
					*Expected.ToString()),
				FMath::Abs(Color.R - Expected.R) <= Tolerance && FMath::Abs(Color.G - Expected.G) <= Tolerance &&
					FMath::Abs(Color.B - Expected.B) <= Tolerance);
			TestEqual(FString::Printf(TEXT("%s: alpha is linear"), What), Color.A, Expected.A);
		}
	};
	// The authored values, quantized to bytes as a glTF import stores them.
	const FColor AsAuthored = Authored.ToFColor(false);
	ExpectColors(TEXT("Default audition"), UAcHoltburgPreviewLibrary::CreateGrassMesh(
		Vertices, Triangles, Colors, UVs, Material), AsAuthored, 1);
	FAcPreviewMeshLod Level;
	Level.Vertices = Vertices;
	Level.Triangles = Triangles;
	Level.Colors = Colors;
	Level.UVs = UVs;
	ExpectColors(TEXT("Default multi-level audition"),
		UAcHoltburgPreviewLibrary::CreatePreviewMeshLods({Level}, Material), AsAuthored, 1);
	ExpectColors(TEXT("Legacy audition"), UAcHoltburgPreviewLibrary::CreateGrassMesh(
		Vertices, Triangles, Colors, UVs, Material, TEXT(""), 0.0f, EAcPreviewVertexColorEncoding::LegacySrgb),
		Authored.ToFColor(true), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoltburgPreviewMeshLodsTest,
	"Mattekar.Holtburg.PreviewMeshLods",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A strip of QuadCount quads, the coarser the level the fewer.
static FAcPreviewMeshLod MakePreviewStrip(int32 QuadCount, float ScreenSize)
{
	FAcPreviewMeshLod Level;
	Level.ScreenSize = ScreenSize;
	for (int32 Column = 0; Column <= QuadCount; ++Column)
	{
		const double X = 100.0 * Column / QuadCount;
		for (const double Y : {0.0, 100.0})
		{
			Level.Vertices.Add(FVector(X, Y, 0.0));
			Level.Colors.Add(FLinearColor::White);
			Level.UVs.Add(FVector2D(X / 100.0, Y / 100.0));
		}
	}
	for (int32 Quad = 0; Quad < QuadCount; ++Quad)
	{
		const int32 Corner = Quad * 2;
		Level.Triangles.Append({Corner, Corner + 2, Corner + 3, Corner, Corner + 3, Corner + 1});
	}
	return Level;
}

bool FAcHoltburgPreviewMeshLodsTest::RunTest(const FString& Parameters)
{
	UMaterialInterface* Material = UMaterial::GetDefaultMaterial(MD_Surface);
	const TArray<int32> Quads = {8, 4, 2, 1};
	const TArray<float> ScreenSizes = {1.0f, 0.5f, 0.2f, 0.05f};
	TArray<FAcPreviewMeshLod> Levels;
	for (int32 Level = 0; Level < Quads.Num(); ++Level)
	{
		Levels.Add(MakePreviewStrip(Quads[Level], ScreenSizes[Level]));
	}
	UStaticMesh* Mesh = UAcHoltburgPreviewLibrary::CreatePreviewMeshLods(Levels, Material);
	if (!TestNotNull(TEXT("Transient multi-level preview mesh builds"), Mesh)) { return false; }
	if (!TestTrue(TEXT("Preview mesh has render data"), Mesh->HasValidRenderData())) { return false; }
	TestTrue(TEXT("Preview mesh is transient"), Mesh->HasAnyFlags(RF_Transient));
	TestEqual(TEXT("Every authored level is a render level"), Mesh->GetRenderData()->LODResources.Num(), Quads.Num());
	for (int32 Level = 0; Level < Quads.Num(); ++Level)
	{
		const FStaticMeshLODResources& Resources = Mesh->GetRenderData()->LODResources[Level];
		TestEqual(FString::Printf(TEXT("Level %d keeps its own triangles"), Level),
			static_cast<int32>(Resources.IndexBuffer.GetNumIndices()), Quads[Level] * 6);
		TestTrue(FString::Printf(TEXT("Level %d keeps its CPU index copy"), Level),
			Resources.IndexBuffer.GetAllowCPUAccess());
		TestEqual(FString::Printf(TEXT("Level %d takes over at its authored screen size"), Level),
			Mesh->GetRenderData()->ScreenSize[Level].Default, ScreenSizes[Level]);
	}

	AddExpectedErrorPlain(TEXT("level 2 takes over at screen size 0.5;"));
	AddExpectedErrorPlain(TEXT("level 0 takes over at screen size 0.9;"));
	AddExpectedErrorPlain(TEXT("level 3: triangle index"));
	AddExpectedErrorPlain(TEXT("levels; a static mesh holds 1 to"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedErrorPlain(TEXT("an unsaved mesh: no material"));
	TArray<FAcPreviewMeshLod> Reordered = Levels;
	Reordered[2].ScreenSize = 0.5f;
	TestNull(TEXT("Screen sizes must strictly decrease"), UAcHoltburgPreviewLibrary::CreatePreviewMeshLods(Reordered, Material));
	TArray<FAcPreviewMeshLod> Shrunk = Levels;
	Shrunk[0].ScreenSize = 0.9f;
	TestNull(TEXT("The first level takes over at 1"), UAcHoltburgPreviewLibrary::CreatePreviewMeshLods(Shrunk, Material));
	TArray<FAcPreviewMeshLod> Broken = Levels;
	Broken[3].Triangles[0] = Broken[3].Vertices.Num();
	TestNull(TEXT("An index outside a level's vertices is refused"), UAcHoltburgPreviewLibrary::CreatePreviewMeshLods(Broken, Material));
	TArray<FAcPreviewMeshLod> TooMany;
	for (int32 Level = 0; Level <= MAX_STATIC_MESH_LODS; ++Level)
	{
		TooMany.Add(MakePreviewStrip(1, 1.0f / (Level + 1)));
	}
	TestNull(TEXT("More levels than a static mesh holds are refused"), UAcHoltburgPreviewLibrary::CreatePreviewMeshLods(TooMany, Material));
	TestNull(TEXT("No levels are refused"), UAcHoltburgPreviewLibrary::CreatePreviewMeshLods({}, Material));
	TestNull(TEXT("A missing material is refused"), UAcHoltburgPreviewLibrary::CreatePreviewMeshLods(Levels, nullptr));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoltburgPreviewMeshTextureDensityTest,
	"Mattekar.Holtburg.PreviewMeshTextureDensity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHoltburgPreviewMeshTextureDensityTest::RunTest(const FString& Parameters)
{
	// The fast build never measures texture density; a zero-density slot streams blurred mips (#3662).
	UMaterialInterface* Material = UMaterial::GetDefaultMaterial(MD_Surface);
	const TArray<FVector> Vertices = {
		FVector(0, 0, 0), FVector(100, 0, 0), FVector(100, 100, 0), FVector(0, 100, 0)};
	const TArray<int32> Triangles = {0, 1, 2, 0, 2, 3};
	const TArray<FLinearColor> Colors = {
		FLinearColor::White, FLinearColor::White, FLinearColor::White, FLinearColor::White};
	const TArray<FVector2D> UVs = {
		FVector2D(0, 0), FVector2D(1, 0), FVector2D(1, 1), FVector2D(0, 1)};
	const TArray<FVector2D> TiledUVs = {
		FVector2D(0, 0), FVector2D(2, 0), FVector2D(2, 2), FVector2D(0, 2)};
	const auto Density = [](const UStaticMesh* Mesh) { return Mesh->GetStaticMaterials()[0].UVChannelData; };

	UStaticMesh* Mapped = UAcHoltburgPreviewLibrary::CreateGrassMesh(Vertices, Triangles, Colors, UVs, Material);
	if (!TestNotNull(TEXT("UV-mapped preview builds"), Mapped)) { return false; }
	TestTrue(TEXT("UV-mapped preview has streaming density"), Density(Mapped).IsInitialized());
	TestFalse(TEXT("A measured density is not an override"), Density(Mapped).bOverrideDensities);
	TestEqual(TEXT("One UV unit spans the 100 cm quad"), Density(Mapped).LocalUVDensities[0], 100.0f, 0.01f);
	TestEqual(TEXT("An authored streaming estimate can retain fine directional detail"),
		UAcHoltburgPreviewLibrary::OverrideMeshTextureDensity(Mapped, 200.0f), 200.0f);
	TestEqual(TEXT("The applied estimate is available to import verification"),
		UAcHoltburgPreviewLibrary::GetMeshTextureDensity(Mapped), 200.0f);
	TestTrue(TEXT("A full metadata refresh retains the authored estimate"), Density(Mapped).bOverrideDensities);
	TestEqual(TEXT("A non-positive estimate is refused"), UAcHoltburgPreviewLibrary::OverrideMeshTextureDensity(Mapped, -1.0f), 0.0f);
	TestEqual(TEXT("Refusal retains existing metadata"), UAcHoltburgPreviewLibrary::GetMeshTextureDensity(Mapped), 200.0f);
	TestEqual(TEXT("A missing mesh is refused"), UAcHoltburgPreviewLibrary::OverrideMeshTextureDensity(nullptr, 200.0f), 0.0f);

	UStaticMesh* Tiled = UAcHoltburgPreviewLibrary::CreateGrassMesh(Vertices, Triangles, Colors, TiledUVs, Material);
	if (!TestNotNull(TEXT("Tiled preview builds"), Tiled)) { return false; }
	TestEqual(TEXT("Two repeats across the quad halve the density"), Density(Tiled).LocalUVDensities[0], 50.0f, 0.01f);

	UStaticMesh* Projected = UAcHoltburgPreviewLibrary::CreateGrassMesh(
		Vertices, Triangles, Colors, UVs, Material, TEXT(""), 460.0f);
	if (!TestNotNull(TEXT("Projected preview builds"), Projected)) { return false; }
	TestTrue(TEXT("A projection's repeat is an override"), Density(Projected).bOverrideDensities);
	for (int32 Channel = 0; Channel < MAX_TEXCOORDS; ++Channel)
	{
		TestEqual(FString::Printf(TEXT("Channel %d takes the projection's repeat"), Channel),
			Density(Projected).LocalUVDensities[Channel], 460.0f);
	}
	AddExpectedErrorPlain(TEXT("is negative or not finite"), EAutomationExpectedErrorFlags::Contains, 3);
	TestNull(TEXT("A negative repeat is refused"), UAcHoltburgPreviewLibrary::CreateGrassMesh(
		Vertices, Triangles, Colors, UVs, Material, TEXT(""), -1.0f));
	TestNull(TEXT("A non-finite repeat is refused"), UAcHoltburgPreviewLibrary::CreateGrassMesh(
		Vertices, Triangles, Colors, UVs, Material, TEXT(""), std::numeric_limits<float>::quiet_NaN()));

	const TArray<FAcPreviewMeshLod> Levels = {MakePreviewStrip(8, 1.0f), MakePreviewStrip(2, 0.25f)};
	UStaticMesh* Leveled = UAcHoltburgPreviewLibrary::CreatePreviewMeshLods(Levels, Material);
	if (!TestNotNull(TEXT("Multi-level preview builds"), Leveled)) { return false; }
	TestEqual(TEXT("Every level's UVs span the 100 cm strip"), Density(Leveled).LocalUVDensities[0], 100.0f, 0.01f);
	UStaticMesh* LeveledProjected = UAcHoltburgPreviewLibrary::CreatePreviewMeshLods(Levels, Material, 460.0f);
	if (!TestNotNull(TEXT("Projected multi-level preview builds"), LeveledProjected)) { return false; }
	TestEqual(TEXT("A multi-level projection keeps its repeat"), Density(LeveledProjected).LocalUVDensities[0], 460.0f);
	TestNull(TEXT("A multi-level negative repeat is refused"),
		UAcHoltburgPreviewLibrary::CreatePreviewMeshLods(Levels, Material, -1.0f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreviewCopyInstancingSeedTest,
	"Mattekar.Holtburg.PreviewCopyInstancingSeed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreviewCopyInstancingSeedTest::RunTest(const FString& Parameters)
{
	// A LOD capture stages one copy per still, each a new component. PerInstanceRandom must not change between
	// them (#8903), so every copy of a mesh carries the same nonzero seed, forced level or automatic.
	UWorld* World = UWorld::CreateWorld(EWorldType::PIE, false);
	if (!TestNotNull(TEXT("A play world for the preview"), World)) { return false; }
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::PIE);
	Context.SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	UMaterialInterface* Material = UMaterial::GetDefaultMaterial(MD_Surface);
	const TArray<FAcPreviewMeshLod> Levels = {MakePreviewStrip(8, 1.0f), MakePreviewStrip(2, 0.25f)};
	UStaticMesh* Mesh = UAcHoltburgPreviewLibrary::CreatePreviewMeshLods(Levels, Material);
	UStaticMesh* Other = UAcHoltburgPreviewLibrary::CreatePreviewMeshLods(Levels, Material);
	if (!TestNotNull(TEXT("Preview mesh builds"), Mesh) || !TestNotNull(TEXT("Second preview mesh builds"), Other))
	{
		return false;
	}
	const TArray<FTransform> One = {FTransform::Identity};
	int32 Seeds[3] = {0, 0, 0};
	const int32 ForcedLods[3] = {0, 1, -1};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		UInstancedStaticMeshComponent* Copy =
			UAcHoltburgPreviewLibrary::CreateGrassPreview(World, Mesh, One, true, ForcedLods[Index]);
		if (!TestNotNull(TEXT("The staged copy spawns"), Copy)) { return false; }
		Seeds[Index] = Copy->InstancingRandomSeed;
	}
	TestNotEqual(TEXT("The seed is set"), Seeds[0], 0);
	TestEqual(TEXT("The coarser still's copy keeps the finer one's seed"), Seeds[1], Seeds[0]);
	TestEqual(TEXT("The walk's automatic copy keeps it too"), Seeds[2], Seeds[0]);
	UInstancedStaticMeshComponent* OtherCopy = UAcHoltburgPreviewLibrary::CreateGrassPreview(World, Other, One, true, 0);
	if (!TestNotNull(TEXT("The other mesh's copy spawns"), OtherCopy)) { return false; }
	TestNotEqual(TEXT("Another mesh varies on its own"), OtherCopy->InstancingRandomSeed, Seeds[0]);
	return true;
}

#endif
