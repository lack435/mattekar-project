#include "AcItemReplacement.h"
#include "AcItemRecolor.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeTexture.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshResources.h"

// An irregular axe-like point set: enough spread that any rigid pose is recoverable.
static FAcRuntimeStaticMeshData MakeItem()
{
	FAcRuntimeStaticMeshData Mesh;
	for (const FVector3f& Position : {FVector3f(0, 0, 0), FVector3f(0, 0, 84), FVector3f(-19, 0, 10),
			 FVector3f(13, 0, 6), FVector3f(-10, 2, 20), FVector3f(1, -2, 50)})
	{
		Mesh.Vertices.Add({Position, FVector3f(1, 0, 0), FVector2f(0, 0)});
	}
	Mesh.Indices = {0, 1, 2, 0, 2, 3, 1, 4, 5};
	Mesh.Sections.Add({0, 0, 9});
	return Mesh;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementPoseTest,
	"AcBridge.Items.ReplacementPose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemReplacementPoseTest::RunTest(const FString&)
{
	const FAcRuntimeStaticMeshData Canonical = MakeItem();
	// A wield pose: a quarter turn about a skew axis plus an offset into the hand.
	const FTransform Expected(FQuat(FVector(0.3, 0.8, -0.5).GetSafeNormal(), FMath::DegreesToRadians(97.0)),
		FVector(2.8, -1.5, 3.3));
	FAcRuntimeStaticMeshData Posed = Canonical;
	for (FAcRuntimeStaticMeshVertex& Vertex : Posed.Vertices)
	{
		Vertex.Position = FVector3f(Expected.TransformPosition(FVector(Vertex.Position)));
	}
	FTransform Solved;
	TestTrue(TEXT("a re-posed copy solves"), AcItemReplacement::SolvePoseTransform(Canonical, Posed, Solved));
	for (const FAcRuntimeStaticMeshVertex& Vertex : Canonical.Vertices)
	{
		const FVector Point(Vertex.Position);
		TestTrue(TEXT("the solved pose places every vertex"),
			Solved.TransformPosition(Point).Equals(Expected.TransformPosition(Point), 0.01));
	}

	// A mirrored or deformed copy is not a pose of the same mesh; the item then stays Classic.
	FAcRuntimeStaticMeshData Mirrored = Canonical;
	for (FAcRuntimeStaticMeshVertex& Vertex : Mirrored.Vertices)
	{
		Vertex.Position.X = -Vertex.Position.X + 1.0f;
	}
	TestFalse(TEXT("a mirrored copy is refused"), AcItemReplacement::SolvePoseTransform(Canonical, Mirrored, Solved));
	FAcRuntimeStaticMeshData Stretched = Canonical;
	Stretched.Vertices[1].Position.Z += 5.0f;
	TestFalse(TEXT("a stretched copy is refused"), AcItemReplacement::SolvePoseTransform(Canonical, Stretched, Solved));
	FAcRuntimeStaticMeshData Shorter = Canonical;
	Shorter.Vertices.Pop();
	TestFalse(TEXT("a different vertex count is refused"), AcItemReplacement::SolvePoseTransform(Canonical, Shorter, Solved));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementPayloadTest,
	"AcBridge.Items.ReplacementPayload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemReplacementPayloadTest::RunTest(const FString&)
{
	const FString Valid = TEXT("{\"format\":\"mattekar-authored-item-1\",\"vertices\":[")
		TEXT("[0,0,0,0,0,1,0,0],[10,0,0,0,0,1,1,0],[0,10,0,0,0,1,0,1]],\"indices\":[0,1,2]}");
	TArray<FAcRuntimeStaticMeshData> Lods;
	TArray<TArray<uint32>> Surfaces;
	FString Error;
	TestTrue(TEXT("a valid payload reads"), AcItemReplacement::ReadPayload(Valid, Lods, Surfaces, Error));
	TestEqual(TEXT("a one-mesh payload is one LOD"), Lods.Num(), 1);
	if (Lods.Num() == 1)
	{
		const FAcRuntimeStaticMeshData& Mesh = Lods[0];
		TestEqual(TEXT("three vertices"), Mesh.Vertices.Num(), 3);
		TestEqual(TEXT("one section spans every index"), Mesh.Sections.Num() == 1 ? Mesh.Sections[0].IndexCount : 0u, 3u);
		TestTrue(TEXT("UVs survive"), Mesh.Vertices[2].Uv.Equals(FVector2f(0, 1)));
	}

	// A two-LOD payload: the detail mesh (two triangles) then the budget mesh (one), finest first.
	const FString TwoLods = TEXT("{\"format\":\"mattekar-authored-item-2\",\"lods\":[")
		TEXT("{\"vertices\":[[0,0,0,0,0,1,0,0],[10,0,0,0,0,1,1,0],[0,10,0,0,0,1,0,1],[10,10,0,0,0,1,1,1]],\"indices\":[0,1,2,1,3,2]},")
		TEXT("{\"vertices\":[[0,0,0,0,0,1,0,0],[10,0,0,0,0,1,1,0],[0,10,0,0,0,1,0,1]],\"indices\":[0,1,2]}]}");
	TestTrue(TEXT("a two-LOD payload reads"), AcItemReplacement::ReadPayload(TwoLods, Lods, Surfaces, Error));
	TestEqual(TEXT("two LODs"), Lods.Num(), 2);
	if (Lods.Num() == 2)
	{
		TestEqual(TEXT("the detail LOD comes first"), Lods[0].Indices.Num(), 6);
		TestEqual(TEXT("the budget LOD comes second"), Lods[1].Indices.Num(), 3);
	}
	TestTrue(TEXT("an item-2 payload has no gems"), Surfaces.Num() == 2 && Surfaces[0].IsEmpty() && Surfaces[1].IsEmpty());

	const TCHAR* Invalid[] = {
		TEXT("{\"format\":\"mattekar-authored-creature-pilot-1\",\"vertices\":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,0,0],[0,1,0,0,0,1,0,0]],\"indices\":[0,1,2]}"),
		TEXT("{\"format\":\"mattekar-authored-item-1\",\"vertices\":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,0,0],[0,1,0,0,0,1,0,0]],\"indices\":[0,1,3]}"),
		TEXT("{\"format\":\"mattekar-authored-item-1\",\"vertices\":[[0,0,0,0,0,2,0,0],[1,0,0,0,0,1,0,0],[0,1,0,0,0,1,0,0]],\"indices\":[0,1,2]}"),
		TEXT("{\"format\":\"mattekar-authored-item-1\",\"vertices\":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,0,0],[0,1,0,0,0,1,0,0]],\"indices\":[0,1,2],\"bones\":[]}"),
		// An item-2 payload is exactly two LODs, each exactly its vertices and indices.
		TEXT("{\"format\":\"mattekar-authored-item-2\",\"lods\":[{\"vertices\":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,0,0],[0,1,0,0,0,1,0,0]],\"indices\":[0,1,2]}]}"),
		TEXT("{\"format\":\"mattekar-authored-item-2\",\"lods\":[{\"vertices\":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,0,0],[0,1,0,0,0,1,0,0]],\"indices\":[0,1,2]},")
			TEXT("{\"vertices\":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,0,0],[0,1,0,0,0,1,0,0]],\"indices\":[0,1,3]}]}"),
		TEXT("{\"format\":\"mattekar-authored-item-2\",\"lods\":[{\"vertices\":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,0,0],[0,1,0,0,0,1,0,0]],\"indices\":[0,1,2],\"uv1\":[]},")
			TEXT("{\"vertices\":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,0,0],[0,1,0,0,0,1,0,0]],\"indices\":[0,1,2]}]}"),
		// The one-mesh format does not take LODs.
		TEXT("{\"format\":\"mattekar-authored-item-1\",\"lods\":[{\"vertices\":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,0,0],[0,1,0,0,0,1,0,0]],\"indices\":[0,1,2]}]}"),
	};
	for (const TCHAR* Json : Invalid)
	{
		TestFalse(TEXT("a malformed payload is refused"), AcItemReplacement::ReadPayload(Json, Lods, Surfaces, Error));
		TestTrue(TEXT("a refused payload yields no LODs"), Lods.IsEmpty() && Surfaces.IsEmpty());
	}
	return true;
}

// An item-3 payload: the item-2 LODs, each with its gems; DetailGems is the detail LOD's (three triangles).
static FString MakeGemPayload(const TCHAR* DetailGems, const TCHAR* LodExtra = TEXT(""))
{
	return FString::Printf(TEXT("{\"format\":\"mattekar-authored-item-3\",\"lods\":[")
		TEXT("{\"vertices\":[[0,0,0,0,0,1,0,0],[10,0,0,0,0,1,1,0],[0,10,0,0,0,1,0,1],[10,10,0,0,0,1,1,1]],")
		TEXT("\"indices\":[0,1,2,1,3,2,0,1,3],\"gems\":%s%s},")
		TEXT("{\"vertices\":[[0,0,0,0,0,1,0,0],[10,0,0,0,0,1,1,0],[0,10,0,0,0,1,0,1]],\"indices\":[0,1,2],\"gems\":[]}]}"),
		DetailGems, LodExtra);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementGemPayloadTest,
	"AcBridge.Items.ReplacementGemPayload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemReplacementGemPayloadTest::RunTest(const FString&)
{
	TArray<FAcRuntimeStaticMeshData> Lods;
	TArray<TArray<uint32>> Surfaces;
	FString Error;
	const FString Valid = MakeGemPayload(
		TEXT("[{\"surface\":\"0x0800050A\",\"triangles\":[1]},{\"surface\":\"0x8000ABC\",\"triangles\":[2]}]"));
	TestTrue(TEXT("a payload with gems reads"), AcItemReplacement::ReadPayload(Valid, Lods, Surfaces, Error));
	TestEqual(TEXT("two LODs"), Lods.Num(), 2);
	if (Surfaces.Num() == 2)
	{
		const TArray<uint32> Expected = {0u, 0x0800050Au, 0x08000ABCu};
		TestTrue(TEXT("each detail triangle names its gem's surface, or 0"), Surfaces[0] == Expected);
		TestTrue(TEXT("a LOD with no gems has no triangle surfaces"), Surfaces[1].IsEmpty());
	}
	else
	{
		AddError(TEXT("one triangle-surface entry per LOD"));
	}

	const FString Invalid[] = {
		// A triangle past the LOD's last.
		MakeGemPayload(TEXT("[{\"surface\":\"0x0800050A\",\"triangles\":[3]}]")),
		// A triangle in two gems, or twice in one.
		MakeGemPayload(TEXT("[{\"surface\":\"0x0800050A\",\"triangles\":[1]},{\"surface\":\"0x0800050B\",\"triangles\":[1]}]")),
		MakeGemPayload(TEXT("[{\"surface\":\"0x0800050A\",\"triangles\":[1,1]}]")),
		// The same surface twice.
		MakeGemPayload(TEXT("[{\"surface\":\"0x0800050A\",\"triangles\":[0]},{\"surface\":\"0x0800050A\",\"triangles\":[1]}]")),
		// A surface that is not "0x" and one to eight hex digits, or is zero.
		MakeGemPayload(TEXT("[{\"surface\":\"0800050A\",\"triangles\":[1]}]")),
		MakeGemPayload(TEXT("[{\"surface\":\"0x\",\"triangles\":[1]}]")),
		MakeGemPayload(TEXT("[{\"surface\":\"0x10800050A\",\"triangles\":[1]}]")),
		MakeGemPayload(TEXT("[{\"surface\":\"0x08G0050A\",\"triangles\":[1]}]")),
		MakeGemPayload(TEXT("[{\"surface\":\"0x0\",\"triangles\":[1]}]")),
		MakeGemPayload(TEXT("[{\"surface\":134219018,\"triangles\":[1]}]")),
		// A fractional or negative triangle, or a gem with none.
		MakeGemPayload(TEXT("[{\"surface\":\"0x0800050A\",\"triangles\":[1.5]}]")),
		MakeGemPayload(TEXT("[{\"surface\":\"0x0800050A\",\"triangles\":[-1]}]")),
		MakeGemPayload(TEXT("[{\"surface\":\"0x0800050A\",\"triangles\":[]}]")),
		// An extra key on a gem or on a LOD; gems that are not an array.
		MakeGemPayload(TEXT("[{\"surface\":\"0x0800050A\",\"triangles\":[1],\"name\":\"crystal\"}]")),
		MakeGemPayload(TEXT("[]"), TEXT(",\"uv1\":[]")),
		MakeGemPayload(TEXT("{}")),
		// An item-3 LOD without its gems.
		TEXT("{\"format\":\"mattekar-authored-item-3\",\"lods\":[")
			TEXT("{\"vertices\":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,0,0],[0,1,0,0,0,1,0,0]],\"indices\":[0,1,2]},")
			TEXT("{\"vertices\":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,0,0],[0,1,0,0,0,1,0,0]],\"indices\":[0,1,2],\"gems\":[]}]}"),
	};
	for (const FString& Json : Invalid)
	{
		TestFalse(*FString::Printf(TEXT("a malformed gem payload is refused: %s"), *Json),
			AcItemReplacement::ReadPayload(Json, Lods, Surfaces, Error));
		TestTrue(TEXT("a refused payload yields no LODs or gems"), Lods.IsEmpty() && Surfaces.IsEmpty());
	}
	return true;
}

// An item-4 payload: the item-2 LODs, each with every triangle's surface; DetailSurfaces is the detail LOD's (three
// triangles).
static FString MakeSurfacePayload(const TCHAR* DetailSurfaces)
{
	return FString::Printf(TEXT("{\"format\":\"mattekar-authored-item-4\",\"lods\":[")
		TEXT("{\"vertices\":[[0,0,0,0,0,1,0,0],[10,0,0,0,0,1,1,0],[0,10,0,0,0,1,0,1],[10,10,0,0,0,1,1,1]],")
		TEXT("\"indices\":[0,1,2,1,3,2,0,1,3],\"surfaces\":%s},")
		TEXT("{\"vertices\":[[0,0,0,0,0,1,0,0],[10,0,0,0,0,1,1,0],[0,10,0,0,0,1,0,1]],\"indices\":[0,1,2],")
		TEXT("\"surfaces\":[{\"surface\":\"0x08000550\",\"triangles\":[0]}]}]}"), DetailSurfaces);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementSurfacePayloadTest,
	"AcBridge.Items.ReplacementSurfacePayload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// item-4 names the retail surface of every triangle; a triangle left out is refused rather than drawn plain.
bool FAcItemReplacementSurfacePayloadTest::RunTest(const FString&)
{
	TArray<FAcRuntimeStaticMeshData> Lods;
	TArray<TArray<uint32>> Surfaces;
	FString Error;
	TestTrue(TEXT("an item-4 payload reads"), AcItemReplacement::ReadPayload(MakeSurfacePayload(
		TEXT("[{\"surface\":\"0x08000550\",\"triangles\":[0,2]},{\"surface\":\"0x0800088A\",\"triangles\":[1]}]")),
		Lods, Surfaces, Error));
	if (Surfaces.Num() == 2)
	{
		const TArray<uint32> Detail = {0x08000550u, 0x0800088Au, 0x08000550u};
		const TArray<uint32> Budget = {0x08000550u};
		TestTrue(TEXT("each detail triangle names its surface"), Surfaces[0] == Detail);
		TestTrue(TEXT("each budget triangle names its surface"), Surfaces[1] == Budget);
	}
	else
	{
		AddError(TEXT("one triangle-surface entry per LOD"));
	}
	TestFalse(TEXT("a triangle with no surface is refused"), AcItemReplacement::ReadPayload(MakeSurfacePayload(
		TEXT("[{\"surface\":\"0x08000550\",\"triangles\":[0,2]}]")), Lods, Surfaces, Error));
	TestFalse(TEXT("a LOD with no surfaces is refused"), AcItemReplacement::ReadPayload(MakeSurfacePayload(TEXT("[]")),
		Lods, Surfaces, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementFinishTest,
	"AcBridge.Items.ReplacementFinish",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A retail binding picks the Remastered finish; a payload's triangles regroup into one section per finish.
bool FAcItemReplacementFinishTest::RunTest(const FString&)
{
	using AcItemReplacement::EFinish;
	FAcRuntimeMaterialBindingData Crystal;
	Crystal.BlendMode = EAcRuntimeMaterialBlendMode::Translucent;
	Crystal.Translucency = 0.25f;
	Crystal.Luminosity = 8.0f;
	const AcItemReplacement::FFinish CrystalFinish = AcItemReplacement::FinishFor(Crystal);
	TestTrue(TEXT("a translucent surface is crystal"), CrystalFinish.Kind == EFinish::Crystal);
	TestEqual(TEXT("its opacity is retail's"), CrystalFinish.Opacity, 0.75f);
	TestEqual(TEXT("its luminosity is retail's"), CrystalFinish.Luminosity, 8.0f);
	FAcRuntimeMaterialBindingData Glowing;
	Glowing.BlendMode = EAcRuntimeMaterialBlendMode::Opaque;
	Glowing.Luminosity = 0.5f;
	TestTrue(TEXT("an opaque luminous surface glows"), AcItemReplacement::FinishFor(Glowing).Kind == EFinish::Glow);
	FAcRuntimeMaterialBindingData FlaggedGlowing = Glowing;
	FlaggedGlowing.SurfaceType = 0x40;
	TestTrue(TEXT("a flagged surface with a luminosity of its own still glows"),
		AcItemReplacement::FinishFor(FlaggedGlowing).Kind == EFinish::Glow);
	FAcRuntimeMaterialBindingData Flagged;
	Flagged.BlendMode = EAcRuntimeMaterialBlendMode::Opaque;
	Flagged.SurfaceType = 0x40;
	const AcItemReplacement::FFinish FlaggedFinish = AcItemReplacement::FinishFor(Flagged);
	TestTrue(TEXT("an opaque surface only flagged luminous is full-bright, not a glow"),
		FlaggedFinish.Kind == EFinish::FullBright);
	TestEqual(TEXT("at Classic's own emission"), FlaggedFinish.Luminosity, 1.0f);

	// An author can draw a glowing surface full-bright (dark wood retail gives a luminosity), nothing else.
	AcItemReplacement::FFinish Wood = AcItemReplacement::FinishFor(Glowing);
	TestTrue(TEXT("a glow can be authored full-bright"), AcItemReplacement::AuthorFinish(Wood, EFinish::FullBright));
	TestTrue(TEXT("it draws full-bright"), Wood.Kind == EFinish::FullBright);
	TestEqual(TEXT("at retail's luminosity"), Wood.Luminosity, 0.5f);
	AcItemReplacement::FFinish Glass = CrystalFinish;
	TestFalse(TEXT("a crystal cannot be authored full-bright"), AcItemReplacement::AuthorFinish(Glass, EFinish::FullBright));
	TestTrue(TEXT("it stays a crystal"), Glass.Kind == EFinish::Crystal);
	AcItemReplacement::FFinish Unlit;
	TestFalse(TEXT("a plain surface has no luminosity to draw"), AcItemReplacement::AuthorFinish(Unlit, EFinish::FullBright));

	const auto ReadRow = [](const TCHAR* Json, TMap<uint32, EFinish>& OutFinishes)
	{
		TSharedPtr<FJsonObject> Row;
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Row) && Row &&
			AcItemReplacement::ReadAuthoredFinishes(*Row, OutFinishes);
	};
	TMap<uint32, EFinish> Authored;
	TestTrue(TEXT("a row without finishes reads"), ReadRow(TEXT("{\"setup_id\": \"0x02001163\"}"), Authored));
	TestTrue(TEXT("and authors none"), Authored.IsEmpty());
	TestTrue(TEXT("a row's finishes read"), ReadRow(TEXT("{\"finishes\": {\"0x08000A6A\": \"fullbright\"}}"), Authored));
	TestTrue(TEXT("by retail surface"), Authored.Num() == 1 && Authored.FindRef(0x08000A6A) == EFinish::FullBright);
	for (const TCHAR* Malformed : {TEXT("{\"finishes\": [\"0x08000A6A\"]}"),
			 TEXT("{\"finishes\": {\"0x08000A6A\": \"glow\"}}"), TEXT("{\"finishes\": {\"08000A6A\": \"fullbright\"}}"),
			 TEXT("{\"finishes\": {\"0x08000A6A\": 1}}")})
	{
		TestFalse(FString::Printf(TEXT("malformed finishes are refused: %s"), Malformed), ReadRow(Malformed, Authored));
		TestTrue(TEXT("and author nothing"), Authored.IsEmpty());
	}
	FAcRuntimeMaterialBindingData Additive = Glowing;
	Additive.BlendMode = EAcRuntimeMaterialBlendMode::Additive;
	TestTrue(TEXT("an additive surface stays plain"), AcItemReplacement::FinishFor(Additive).Kind == EFinish::Plain);
	FAcRuntimeMaterialBindingData Steel;
	Steel.BlendMode = EAcRuntimeMaterialBlendMode::Opaque;
	TestTrue(TEXT("an opaque surface stays plain"), AcItemReplacement::FinishFor(Steel).Kind == EFinish::Plain);

	// Four triangles: steel, crystal, steel, glow. Plain first, then each finished surface by id.
	const uint32 SteelId = 0x08000550;
	const uint32 CrystalId = 0x0800088A;
	const uint32 GlowId = 0x08000123;
	FAcRuntimeStaticMeshData Mesh;
	Mesh.Indices = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
	Mesh.Sections = {{0, 0, 12}};
	TArray<uint32> Surfaces = {SteelId, CrystalId, SteelId, GlowId};
	const TMap<uint32, AcItemReplacement::FFinish> Finishes = {
		{CrystalId, CrystalFinish}, {GlowId, AcItemReplacement::FinishFor(Glowing)}};
	AcItemReplacement::SplitByFinish(Mesh, Surfaces, Finishes);
	TestEqual(TEXT("three sections"), Mesh.Sections.Num(), 3);
	if (Mesh.Sections.Num() == 3)
	{
		TestEqual(TEXT("plain first"), Mesh.Sections[0].SurfaceId, 0u);
		TestEqual(TEXT("both steel triangles plain"), Mesh.Sections[0].IndexCount, 6u);
		TestEqual(TEXT("then the lower surface id"), Mesh.Sections[1].SurfaceId, GlowId);
		TestEqual(TEXT("then the crystal"), Mesh.Sections[2].SurfaceId, CrystalId);
		TestEqual(TEXT("sections are contiguous"), Mesh.Sections[2].FirstIndex, 9u);
	}
	const TArray<uint32> Indices = {0, 1, 2, 6, 7, 8, 9, 10, 11, 3, 4, 5};
	TestTrue(TEXT("triangles keep their order within a section"), Mesh.Indices == Indices);
	const TArray<uint32> Moved = {SteelId, SteelId, GlowId, CrystalId};
	TestTrue(TEXT("the surfaces move with their triangles"), Surfaces == Moved);

	FAcRuntimeStaticMeshData Untagged;
	Untagged.Indices = {0, 1, 2, 3, 4, 5};
	TArray<uint32> None;
	AcItemReplacement::SplitByFinish(Untagged, None, Finishes);
	TestTrue(TEXT("a payload without surfaces is one plain section"),
		Untagged.Sections.Num() == 1 && Untagged.Sections[0].SurfaceId == 0 && Untagged.Sections[0].IndexCount == 6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementMaterialsTest,
	"AcBridge.Items.Materials",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A Setup with materials (#4293): a registration row lists one payload per texture set, and an object draws the one
// its overrides match exactly.
bool FAcItemReplacementMaterialsTest::RunTest(const FString&)
{
	using AcItemReplacement::FMaterial;
	const auto ReadRow = [](const TCHAR* Json, TArray<FMaterial>& OutMaterials)
	{
		TSharedPtr<FJsonObject> Row;
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Row) && Row &&
			AcItemReplacement::ReadMaterials(*Row, TEXT("coif-chainmail"), OutMaterials);
	};
	TArray<FMaterial> Materials;
	TestTrue(TEXT("a row without materials reads"), ReadRow(TEXT("{\"directory\": \"coif-chainmail\"}"), Materials));
	TestTrue(TEXT("and lists none"), Materials.IsEmpty());
	TestTrue(TEXT("an empty list reads: the Setup's own textures only"), ReadRow(TEXT("{\"materials\": []}"), Materials));
	TestTrue(TEXT("a row's materials read"), ReadRow(TEXT("{\"materials\": [{\"directory\": \"coif-leather\", \"batch\": "
		"\"armour-batch-01\", \"textures\": {\"0x05000EC2\": \"0x05000EC9\", \"0x05000EC3\": \"0x05000EC8\"}}]}"), Materials));
	if (TestEqual(TEXT("one material"), Materials.Num(), 1))
	{
		TestEqual(TEXT("its directory"), Materials[0].Directory, FString(TEXT("coif-leather")));
		TestEqual(TEXT("its batch"), Materials[0].Batch, FString(TEXT("armour-batch-01")));
		TestEqual(TEXT("its textures, old -> new"), Materials[0].Textures.Num(), 2);
		TestEqual(TEXT("the first"), Materials[0].Textures.FindRef(0x05000EC2), 0x05000EC9u);
		TestEqual(TEXT("the second"), Materials[0].Textures.FindRef(0x05000EC3), 0x05000EC8u);
	}
	for (const TCHAR* Malformed : {
			 TEXT("{\"materials\": {\"coif-leather\": {}}}"),
			 TEXT("{\"alias_of\": \"0x02000268\", \"materials\": []}"),
			 TEXT("{\"materials\": [{\"directory\": \"coif-chainmail\", \"textures\": {\"0x05000EC2\": \"0x05000EC9\"}}]}"),
			 TEXT("{\"materials\": [{\"directory\": \"Coif Leather\", \"textures\": {\"0x05000EC2\": \"0x05000EC9\"}}]}"),
			 TEXT("{\"materials\": [{\"directory\": \"coif-leather\", \"textures\": {}}]}"),
			 TEXT("{\"materials\": [{\"directory\": \"coif-leather\", \"textures\": {\"0x05000EC2\": \"0x05000EC2\"}}]}"),
			 TEXT("{\"materials\": [{\"directory\": \"coif-leather\", \"textures\": {\"0x08000EC2\": \"0x05000EC9\"}}]}"),
			 TEXT("{\"materials\": [{\"directory\": \"coif-leather\", \"textures\": {\"0x05000EC2\": \"0x05000EC9\"}}, "
				  "{\"directory\": \"coif-leather\", \"textures\": {\"0x05000EC2\": \"0x05000EC4\"}}]}"),
			 TEXT("{\"materials\": [{\"directory\": \"coif-leather\", \"textures\": {\"0x05000EC2\": \"0x05000EC9\"}}, "
				  "{\"directory\": \"coif-hide\", \"textures\": {\"0x05000EC2\": \"0x05000EC9\"}}]}")})
	{
		TestFalse(FString::Printf(TEXT("malformed materials are refused: %s"), Malformed), ReadRow(Malformed, Materials));
		TestTrue(TEXT("and list nothing"), Materials.IsEmpty());
	}

	// The scalemail basinet's clothing base sends one change and one no-op; the leather cowl's, two changes.
	const TMap<uint32, uint32> Own;
	TMap<uint32, uint32> Same;
	Same.Add(0x05000EC2, 0x05000EC2);
	TMap<uint32, uint32> Scalemail = Same;
	Scalemail.Add(0x05000EC3, 0x05000EC6);
	TMap<uint32, uint32> ScalemailSet;
	ScalemailSet.Add(0x05000EC3, 0x05000EC6);
	TMap<uint32, uint32> HalfLeather;
	HalfLeather.Add(0x05000EC2, 0x05000EC9);
	TMap<uint32, uint32> Leather = HalfLeather;
	Leather.Add(0x05000EC3, 0x05000EC8);
	TestTrue(TEXT("no overrides draw the Setup's own textures"), AcItemReplacement::DrawsTextureSet(Own, Own));
	TestTrue(TEXT("an override to the same texture changes nothing"), AcItemReplacement::DrawsTextureSet(Same, Own));
	TestTrue(TEXT("a no-op beside the change still matches"), AcItemReplacement::DrawsTextureSet(Scalemail, ScalemailSet));
	TestTrue(TEXT("every change matches"), AcItemReplacement::DrawsTextureSet(Leather, Leather));
	TestFalse(TEXT("one change of two is another set"), AcItemReplacement::DrawsTextureSet(HalfLeather, Leather));
	TestFalse(TEXT("a change the set lacks is another set"), AcItemReplacement::DrawsTextureSet(Leather, HalfLeather));
	TestFalse(TEXT("a change to another texture is another set"), AcItemReplacement::DrawsTextureSet(Scalemail, Leather));
	TestFalse(TEXT("a changed object is not the Setup's own set"), AcItemReplacement::DrawsTextureSet(Leather, Own));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementWeenieVariantsTest,
	"AcBridge.Items.WeenieVariants",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A Setup retail draws as unrelated things (the salvage bundle's lump is also a snowball): a row lists a payload per
// group of weenies, or keeps a group Classic, and an object of a listed weenie draws that one.
bool FAcItemReplacementWeenieVariantsTest::RunTest(const FString&)
{
	using AcItemReplacement::FWeenieVariant;
	const auto ReadRow = [](const TCHAR* Json, TArray<FWeenieVariant>& OutVariants)
	{
		TSharedPtr<FJsonObject> Row;
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Row) && Row &&
			AcItemReplacement::ReadWeenieVariants(*Row, TEXT("salvage-bundle"), OutVariants);
	};
	TArray<FWeenieVariant> Variants;
	TestTrue(TEXT("a row without weenies reads"), ReadRow(TEXT("{\"directory\": \"salvage-bundle\"}"), Variants));
	TestTrue(TEXT("and lists none"), Variants.IsEmpty());
	TestTrue(TEXT("a row's weenies read"), ReadRow(TEXT("{\"weenies\": [{\"directory\": \"snowball\", \"batch\": "
		"\"props-batch-24\", \"wcids\": [5762, 7701]}, {\"retail\": true, \"wcids\": [9000]}]}"), Variants));
	if (TestEqual(TEXT("two variants"), Variants.Num(), 2))
	{
		TestEqual(TEXT("its directory"), Variants[0].Directory, FString(TEXT("snowball")));
		TestEqual(TEXT("its batch"), Variants[0].Batch, FString(TEXT("props-batch-24")));
		TestEqual(TEXT("its weenies"), Variants[0].WeenieClassIds.Num(), 2);
		TestTrue(TEXT("a retail variant has no directory"), Variants[1].Directory.IsEmpty());
	}
	TestEqual(TEXT("a listed weenie draws its variant"), AcItemReplacement::PickWeenieVariant(Variants, 7701).Get(FString()),
		FString(TEXT("snowball")));
	const TOptional<FString> Retail = AcItemReplacement::PickWeenieVariant(Variants, 9000);
	TestTrue(TEXT("a retail weenie is picked, and draws Classic"), Retail.IsSet() && Retail->IsEmpty());
	TestFalse(TEXT("an unlisted weenie keeps the Setup's payload"), AcItemReplacement::PickWeenieVariant(Variants, 1234).IsSet());
	TestFalse(TEXT("an object of no known weenie keeps it too"), AcItemReplacement::PickWeenieVariant(Variants, 0).IsSet());
	for (const TCHAR* Malformed : {
			 TEXT("{\"weenies\": {\"snowball\": [5762]}}"),
			 TEXT("{\"alias_of\": \"0x02000181\", \"weenies\": [{\"directory\": \"snowball\", \"wcids\": [5762]}]}"),
			 TEXT("{\"weenies\": [{\"directory\": \"snowball\", \"wcids\": []}]}"),
			 TEXT("{\"weenies\": [{\"directory\": \"snowball\"}]}"),
			 TEXT("{\"weenies\": [{\"directory\": \"snowball\", \"wcids\": [0]}]}"),
			 TEXT("{\"weenies\": [{\"directory\": \"snowball\", \"wcids\": [57.5]}]}"),
			 TEXT("{\"weenies\": [{\"directory\": \"snowball\", \"wcids\": [\"5762\"]}]}"),
			 TEXT("{\"weenies\": [{\"wcids\": [5762]}]}"),
			 TEXT("{\"weenies\": [{\"retail\": false, \"wcids\": [5762]}]}"),
			 TEXT("{\"weenies\": [{\"retail\": true, \"directory\": \"snowball\", \"wcids\": [5762]}]}"),
			 TEXT("{\"weenies\": [{\"directory\": \"Snow Ball\", \"wcids\": [5762]}]}"),
			 TEXT("{\"weenies\": [{\"directory\": \"salvage-bundle\", \"wcids\": [5762]}]}"),
			 TEXT("{\"weenies\": [{\"directory\": \"snowball\", \"wcids\": [5762]}, {\"directory\": \"snowball\", "
				  "\"wcids\": [7701]}]}"),
			 TEXT("{\"weenies\": [{\"directory\": \"snowball\", \"wcids\": [5762]}, {\"retail\": true, \"wcids\": [5762]}]}")})
	{
		TestFalse(FString::Printf(TEXT("malformed weenies are refused: %s"), Malformed), ReadRow(Malformed, Variants));
		TestTrue(TEXT("and list nothing"), Variants.IsEmpty());
	}
	return true;
}

// A 10 cm square in the XZ plane at X offset Left; UV maps each corner's (x, z) to a texture coordinate.
static void AddQuad(FAcRuntimeStaticMeshData& Mesh, float Left, TFunctionRef<FVector2f(float, float)> Uv)
{
	const uint32 Base = Mesh.Vertices.Num();
	for (const FVector2f Corner : {FVector2f(0, 0), FVector2f(10, 0), FVector2f(10, 10), FVector2f(0, 10)})
	{
		Mesh.Vertices.Add({FVector3f(Left + Corner.X, 0, Corner.Y), FVector3f(0, 1, 0), Uv(Corner.X, Corner.Y)});
	}
	const uint32 First = Mesh.Indices.Num();
	Mesh.Indices.Append({Base, Base + 1, Base + 2, Base, Base + 2, Base + 3});
	Mesh.Sections.Add({0, First, 6});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementLodMeshTest,
	"AcBridge.Items.ReplacementLodMesh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A two-LOD runtime mesh: each LOD binds its own material slot (so each can carry its own maps) and switches at
// the given screen size.
bool FAcItemReplacementLodMeshTest::RunTest(const FString&)
{
	FAcRuntimeStaticMeshData Detail;
	AddQuad(Detail, 0, [](float X, float Z) { return FVector2f(X / 10, Z / 10); });
	AddQuad(Detail, 20, [](float X, float Z) { return FVector2f(X / 10, Z / 10); });
	Detail.Sections = {{0, 0, static_cast<uint32>(Detail.Indices.Num())}};
	FAcRuntimeStaticMeshData Budget;
	AddQuad(Budget, 0, [](float X, float Z) { return FVector2f(X / 10, Z / 10); });
	UMaterialInterface* Material = UMaterial::GetDefaultMaterial(MD_Surface);
	const FAcRuntimeStaticMeshLod Lods[] = {{&Detail, {Material}, 1.0f}, {&Budget, {Material}, 0.4f}};
	FString Error;
	UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(nullptr, Lods, Error);
	TestNotNull(*FString::Printf(TEXT("the two-LOD mesh builds (%s)"), *Error), Mesh);
	if (!Mesh)
	{
		return false;
	}
	const FStaticMeshRenderData* RenderData = Mesh->GetRenderData();
	TestEqual(TEXT("two LODs"), RenderData->LODResources.Num(), 2);
	TestEqual(TEXT("one material slot per LOD"), Mesh->GetStaticMaterials().Num(), 2);
	if (RenderData->LODResources.Num() == 2)
	{
		TestEqual(TEXT("the detail LOD keeps its triangles"), RenderData->LODResources[0].GetNumTriangles(), 4);
		TestEqual(TEXT("the budget LOD keeps its triangles"), RenderData->LODResources[1].GetNumTriangles(), 2);
		TestEqual(TEXT("the detail LOD binds slot 0"), RenderData->LODResources[0].Sections[0].MaterialIndex, 0);
		TestEqual(TEXT("the budget LOD binds slot 1"), RenderData->LODResources[1].Sections[0].MaterialIndex, 1);
		TestEqual(TEXT("the budget LOD draws below the given screen size"), RenderData->ScreenSize[1].Default, 0.4f);
	}

	const FAcRuntimeStaticMeshLod Rising[] = {{&Detail, {Material}, 1.0f}, {&Budget, {Material}, 1.0f}};
	TestNull(TEXT("a screen size that does not fall is refused"),
		FAcRuntimeStaticMesh::CreateTransient(nullptr, Rising, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementRegionMapTest,
	"AcBridge.Items.ReplacementRegionMap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemReplacementRegionMapTest::RunTest(const FString&)
{
	// Classic: a paletted square (section 0, 2x2 index buffer) and an unpaletted one (section 1), each with
	// UV v up; the Classic material samples its index buffer at (u, 1 - v).
	FAcRuntimeStaticMeshData Classic;
	AddQuad(Classic, 0, [](float X, float Z) { return FVector2f(X / 10, Z / 10); });
	AddQuad(Classic, 20, [](float X, float Z) { return FVector2f(X / 10, Z / 10); });
	FAcRuntimePaletteIndexMap Indexed;
	Indexed.Width = 2;
	Indexed.Height = 2;
	Indexed.BasePaletteId = 0x04000BEF;
	Indexed.Indices = {1, 2, 3, 4};

	// The payload: the same two squares packed side by side in one V-down atlas.
	FAcRuntimeStaticMeshData Payload;
	AddQuad(Payload, 0, [](float X, float Z) { return FVector2f(X / 20, 1 - Z / 10); });
	AddQuad(Payload, 20, [](float X, float Z) { return FVector2f(0.5f + X / 20, 1 - Z / 10); });
	Payload.Sections = {{0, 0, static_cast<uint32>(Payload.Indices.Num())}};

	// The second square's buffer is from another palette family, so it keeps its authored colour.
	FAcRuntimePaletteIndexMap OtherFamily = Indexed;
	OtherFamily.BasePaletteId = 0x04000BF0;
	OtherFamily.Indices = {9, 9, 9, 9};
	const FAcRuntimePaletteIndexMap* Maps[] = {&Indexed, &OtherFamily};
	AcItemReplacement::FRegionMap Region;
	TestTrue(TEXT("the region map builds"), AcItemReplacement::BuildRegionMap(Payload, Classic, Maps, {}, 4, Region));
	TestEqual(TEXT("the base palette comes from the index buffer"), Region.BasePaletteId, 0x04000BEFu);
	const uint16 None = AcItemReplacement::FRegionMap::NoIndex;
	const uint16 Expected[16] = {
		1, 2, None, None,
		1, 2, None, None,
		3, 4, None, None,
		3, 4, None, None};
	for (int32 Texel = 0; Texel < 16 && Region.Indices.Num() == 16; ++Texel)
	{
		TestEqual(*FString::Printf(TEXT("texel %d takes its nearest Classic index"), Texel), Region.Indices[Texel], Expected[Texel]);
	}

	const FAcRuntimePaletteIndexMap* Unpaletted[] = {nullptr, nullptr};
	TestFalse(TEXT("an item with no paletted surface has no region map"),
		AcItemReplacement::BuildRegionMap(Payload, Classic, Unpaletted, {}, 4, Region));

	// With the authored colours (#3229): the payload need not follow retail's layout. Each texel is painted in its
	// nearest index's default colour, except two: one painted in another index's colour of the same section takes
	// that index, and one painted a darker shade of its own index's colour keeps it. The unpaletted half stays
	// unpaletted whatever it shows.
	const uint32 Defaults[] = {0xFF000000, 0xFFA4171A, 0xFFAC8F2A, 0xFF222D3B, 0xFF3C4447};
	TArray<FColor> Authored;
	Authored.Init(FColor(172, 143, 42), 16);
	for (int32 Texel = 0; Texel < 16; ++Texel)
	{
		if (Expected[Texel] != None)
		{
			const uint32 Argb = Defaults[Expected[Texel]];
			Authored[Texel] = FColor(static_cast<uint8>(Argb >> 16), static_cast<uint8>(Argb >> 8), static_cast<uint8>(Argb));
		}
	}
	Authored[0] = FColor(172, 143, 42);
	Authored[4] = FColor(110, 15, 18);
	AcItemReplacement::FRegionColors Colors;
	Colors.BaseColor = Authored;
	Colors.Width = 4;
	Colors.Height = 4;
	Colors.DefaultColors = Defaults;
	TestTrue(TEXT("the colour-matched region map builds"),
		AcItemReplacement::BuildRegionMap(Payload, Classic, Maps, {}, 4, Region, nullptr, &Colors));
	TArray<uint16, TFixedAllocator<16>> Matched(Expected, 16);
	Matched[0] = 2;
	for (int32 Texel = 0; Texel < 16 && Region.Indices.Num() == 16; ++Texel)
	{
		TestEqual(*FString::Printf(TEXT("texel %d takes the index its authored colour shows"), Texel), Region.Indices[Texel],
			Matched[Texel]);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementAuthoredRegionMapTest,
	"AcBridge.Items.ReplacementAuthoredRegionMap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An optional palette.json + regions-skin-cloth-metal.png separates regions that share identical default colours,
// leaves zero-alpha / zero-reach regions unpaletted, and falls back cleanly when absent, malformed, or wrong-sized.
bool FAcItemReplacementAuthoredRegionMapTest::RunTest(const FString&)
{
	const FString Root = FPaths::Combine(FPaths::ProjectSavedDir(),
		TEXT("Tests"), TEXT("AuthoredRegionMap-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	IFileManager::Get().MakeDirectory(*Root, true);
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };

	auto WritePng = [](const FString& Path, int32 W, int32 H, TConstArrayView<FColor> Pixels)
	{
		FImage Img(W, H, ERawImageFormat::BGRA8, EGammaSpace::Linear);
		FMemory::Memcpy(Img.RawData.GetData(), Pixels.GetData(), static_cast<SIZE_T>(W) * H * sizeof(FColor));
		return FImageUtils::SaveImageByExtension(*Path, Img);
	};

	// Two regions with identical yellow default colours at indices [2, 4) vs [6, 8).
	TArray<uint32> Defaults;
	Defaults.Init(0xFF000000, 10);
	Defaults[2] = 0xFFD0B010;
	Defaults[3] = 0xFFE8D020;
	Defaults[6] = 0xFFD0B010;
	Defaults[7] = 0xFFE8D020;

	FAcRuntimePaletteIndexMap Indexed;
	Indexed.BasePaletteId = 0x04000BEF;
	Indexed.Width = 2;
	Indexed.Height = 2;
	Indexed.Indices = {2, 6, 2, 6};
	const FAcRuntimePaletteIndexMap* Maps[] = {&Indexed};

	TArray<FColor> Authored;
	Authored.Init(FColor(208, 176, 16, 255), 16);
	AcItemReplacement::FRegionColors Colors;
	Colors.BaseColor = Authored;
	Colors.Width = 4;
	Colors.Height = 4;
	Colors.DefaultColors = Defaults;

	// Absent palette.json returns false silently.
	AcItemReplacement::FRegionMap Region;
	TestFalse(TEXT("absent palette.json falls back"),
		AcItemReplacement::LoadAuthoredRegionMap(Root, 0, Maps, 4, Colors, Region));

	// Companion PBR maps required by AcLoadCreaturePilotPalette.
	TArray<FColor> Dummy;
	Dummy.Init(FColor(128, 128, 255, 255), 16);
	for (const TCHAR* Name : {TEXT("normal.png"), TEXT("roughness.png"), TEXT("metallic.png")})
	{
		TestTrue(TEXT("wrote companion map"), WritePng(FPaths::Combine(Root, Name), 4, 4, Dummy));
	}

	// 4x4 region mask: row 0 = skin (R), row 1 = metal (B), row 2 = leather (remainder, reach 0), row 3 = alpha 0.
	TArray<FColor> Mask;
	Mask.SetNumZeroed(16);
	for (int32 X = 0; X < 4; ++X)
	{
		Mask[0 * 4 + X] = FColor(255, 0, 0, 255);
		Mask[1 * 4 + X] = FColor(0, 0, 255, 255);
		Mask[2 * 4 + X] = FColor(0, 0, 0, 255);
		Mask[3 * 4 + X] = FColor(255, 0, 0, 0);
	}
	TestTrue(TEXT("wrote region mask"), WritePng(FPaths::Combine(Root, TEXT("regions-skin-cloth-metal.png")), 4, 4, Mask));

	const FString ValidJson = TEXT(R"({
		"format": "mattekar-authored-creature-palette-2",
		"regions": {
			"skin": { "reach": 1.0, "reference": [0.5, 0.4, 0.05], "authored": [0.5, 0.4, 0.05], "ranges": [[2, 2]] },
			"cloth": { "reach": 0.0 },
			"metal": { "reach": 1.0, "reference": [0.5, 0.4, 0.05], "authored": [0.5, 0.4, 0.05], "ranges": [[6, 2]] },
			"leather": { "reach": 0.0 }
		}
	})");
	TestTrue(TEXT("wrote valid palette.json"),
		FFileHelper::SaveStringToFile(ValidJson, *FPaths::Combine(Root, TEXT("palette.json"))));

	if (TestTrue(TEXT("authored region map builds"),
		AcItemReplacement::LoadAuthoredRegionMap(Root, 0, Maps, 4, Colors, Region)))
	{
		TestEqual(TEXT("base palette preserved"), Region.BasePaletteId, 0x04000BEFu);
		const uint16 None = AcItemReplacement::FRegionMap::NoIndex;
		for (int32 X = 0; X < 4; ++X)
		{
			TestEqual(TEXT("skin stays in [2,4)"), Region.Indices[0 * 4 + X], static_cast<uint16>(2));
			TestEqual(TEXT("metal stays in [6,8)"), Region.Indices[1 * 4 + X], static_cast<uint16>(6));
			TestEqual(TEXT("zero-reach leather stays NoIndex"), Region.Indices[2 * 4 + X], None);
			TestEqual(TEXT("zero-alpha stays NoIndex"), Region.Indices[3 * 4 + X], None);
		}
	}

	// Wrong-size / aspect mask falls back cleanly.
	TArray<FColor> WrongAspect;
	WrongAspect.Init(FColor(255, 0, 0, 255), 8);
	TestTrue(TEXT("wrote wrong-aspect mask"),
		WritePng(FPaths::Combine(Root, TEXT("regions-skin-cloth-metal.png")), 4, 2, WrongAspect));
	TestFalse(TEXT("wrong-aspect mask falls back"),
		AcItemReplacement::LoadAuthoredRegionMap(Root, 0, Maps, 4, Colors, Region));

	// Malformed palette.json falls back cleanly.
	TestTrue(TEXT("wrote valid mask back"),
		WritePng(FPaths::Combine(Root, TEXT("regions-skin-cloth-metal.png")), 4, 4, Mask));
	TestTrue(TEXT("wrote malformed palette.json"),
		FFileHelper::SaveStringToFile(TEXT("{not valid"), *FPaths::Combine(Root, TEXT("palette.json"))));
	TestFalse(TEXT("malformed palette.json falls back"),
		AcItemReplacement::LoadAuthoredRegionMap(Root, 0, Maps, 4, Colors, Region));
	return true;
}

// Each half of a 4x4 region map's palette index (columns 0-1, then 2-3); -1 when a half's texels disagree.
static TPair<int32, int32> AcRegionHalves(const AcItemReplacement::FRegionMap& Region)
{
	TPair<int32, int32> Result(-2, -2);
	for (int32 Texel = 0; Texel < Region.Indices.Num(); ++Texel)
	{
		int32& Half = Texel % 4 < 2 ? Result.Key : Result.Value;
		const int32 Index = Region.Indices[Texel];
		Half = Half == -2 || Half == Index ? Index : -1;
	}
	return Result;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementGemRegionMapTest,
	"AcBridge.Items.ReplacementGemRegionMap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A gem triangle takes its index only from the retail surface it replaces, and an ordinary triangle never from a gem's
// surface: an authored collar nearer the retail crystal than the retail metal keeps the metal's range.
bool FAcItemReplacementGemRegionMapTest::RunTest(const FString&)
{
	// Classic: metal (surface A, index 1 everywhere) and a crystal (surface B, index 2 everywhere) beside it.
	constexpr uint32 Metal = 0x0800000A;
	constexpr uint32 Crystal = 0x0800000B;
	FAcRuntimeStaticMeshData Classic;
	AddQuad(Classic, 0, [](float X, float Z) { return FVector2f(X / 10, Z / 10); });
	AddQuad(Classic, 20, [](float X, float Z) { return FVector2f(X / 10, Z / 10); });
	Classic.Sections[0].SurfaceId = Metal;
	Classic.Sections[1].SurfaceId = Crystal;
	FAcRuntimePaletteIndexMap MetalMap;
	MetalMap.Width = 2;
	MetalMap.Height = 2;
	MetalMap.BasePaletteId = 0x04000BEF;
	MetalMap.Indices = {1, 1, 1, 1};
	FAcRuntimePaletteIndexMap CrystalMap = MetalMap;
	CrystalMap.Indices = {2, 2, 2, 2};
	const FAcRuntimePaletteIndexMap* Maps[] = {&MetalMap, &CrystalMap};

	// The payload: a collar square lying on the crystal (triangles 0 and 1, the atlas's left half) and a second
	// square farther out (triangles 2 and 3, the right half).
	FAcRuntimeStaticMeshData Payload;
	AddQuad(Payload, 18, [](float X, float Z) { return FVector2f(X / 20, 1 - Z / 10); });
	AddQuad(Payload, 40, [](float X, float Z) { return FVector2f(0.5f + X / 20, 1 - Z / 10); });
	Payload.Sections = {{0, 0, static_cast<uint32>(Payload.Indices.Num())}};

	AcItemReplacement::FRegionMap Region;
	TestTrue(TEXT("an item without gems builds"), AcItemReplacement::BuildRegionMap(Payload, Classic, Maps, {}, 4, Region));
	TestEqual(TEXT("without gems the collar takes the nearest surface, the crystal"), AcRegionHalves(Region).Key, 2);

	const uint32 OtherIsGem[] = {0, 0, Crystal, Crystal};
	TestTrue(TEXT("an item with a gem builds"), AcItemReplacement::BuildRegionMap(Payload, Classic, Maps, OtherIsGem, 4, Region));
	TestEqual(TEXT("an ordinary triangle never takes the gem surface's range"), AcRegionHalves(Region).Key, 1);
	TestEqual(TEXT("the gem takes its own surface's range"), AcRegionHalves(Region).Value, 2);

	const uint32 CollarIsGem[] = {Crystal, Crystal, 0, 0};
	TestTrue(TEXT("the swapped tags build"), AcItemReplacement::BuildRegionMap(Payload, Classic, Maps, CollarIsGem, 4, Region));
	TestEqual(TEXT("a gem triangle takes its surface's range"), AcRegionHalves(Region).Key, 2);
	TestEqual(TEXT("the ordinary triangles take the metal"), AcRegionHalves(Region).Value, 1);

	// A gem whose surface the Classic mesh does not have searches everything, as an item without gems does.
	const uint32 MissingSurface[] = {0x0800000C, 0x0800000C, 0, 0};
	TestTrue(TEXT("a gem of an unknown surface builds"),
		AcItemReplacement::BuildRegionMap(Payload, Classic, Maps, MissingSurface, 4, Region));
	TestEqual(TEXT("a gem with no surface to search falls back to the nearest"), AcRegionHalves(Region).Key, 2);

	// An alias drawing the same geometry with another surface family (the Weeping set): its surface map names its
	// sections as the base's, so the payload's gem tags still find the crystal.
	FAcRuntimeStaticMeshData Alias = Classic;
	Alias.Sections[0].SurfaceId = 0x0800001A;
	Alias.Sections[1].SurfaceId = 0x0800001B;
	TestTrue(TEXT("an alias without its map builds"),
		AcItemReplacement::BuildRegionMap(Payload, Alias, Maps, OtherIsGem, 4, Region));
	TestEqual(TEXT("without the map the gem tags find no surface, and the collar takes the crystal"),
		AcRegionHalves(Region).Key, 2);
	const TMap<uint32, uint32> AliasToBase = {{0x0800001A, Metal}, {0x0800001B, Crystal}};
	TestTrue(TEXT("an alias with its map builds"),
		AcItemReplacement::BuildRegionMap(Payload, Alias, Maps, OtherIsGem, 4, Region, &AliasToBase));
	TestEqual(TEXT("through the map an ordinary triangle never takes the gem surface's range"), AcRegionHalves(Region).Key, 1);
	TestEqual(TEXT("through the map the gem takes its own surface's range"), AcRegionHalves(Region).Value, 2);

	const uint32 TooFew[] = {0, Crystal};
	TestFalse(TEXT("triangle surfaces that do not match the payload are refused"),
		AcItemReplacement::BuildRegionMap(Payload, Classic, Maps, TooFew, 4, Region));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementSurfaceSwapTest,
	"AcBridge.Items.ReplacementSurfaceSwap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A clothing base that moves an item's own textures between its surfaces (the Buadren totems, #3254) swaps the
// payload's authored surfaces the same way, texel for texel through the Classic UVs.
bool FAcItemReplacementSurfaceSwapTest::RunTest(const FString&)
{
	// Classic: two totems, surface A and surface B, each showing its own texture over the same UV square.
	constexpr uint32 TotemA = 0x0800000A;
	constexpr uint32 TotemB = 0x0800000B;
	constexpr uint32 TextureA = 0x05000001;
	constexpr uint32 TextureB = 0x05000002;
	FAcRuntimeStaticMeshData Classic;
	AddQuad(Classic, 0, [](float X, float Z) { return FVector2f(X / 10, Z / 10); });
	AddQuad(Classic, 20, [](float X, float Z) { return FVector2f(X / 10, Z / 10); });
	Classic.Sections[0].SurfaceId = TotemA;
	Classic.Sections[1].SurfaceId = TotemB;
	const uint32 Textures[] = {TextureA, TextureB};
	const uint32 OneTexture[] = {TextureA};

	using Swaps = TMap<uint32, uint32>;
	TestEqual(TEXT("A showing B's texture takes B's look"),
		AcItemReplacement::FindSurfaceSwaps(Classic, Textures, Swaps{{TextureA, TextureB}}).OrderIndependentCompareEqual(
			Swaps{{TotemA, TotemB}}), true);
	TestEqual(TEXT("dealing the textures out the other way round swaps both"),
		AcItemReplacement::FindSurfaceSwaps(Classic, Textures, Swaps{{TextureA, TextureB}, {TextureB, TextureA}})
			.OrderIndependentCompareEqual(Swaps{{TotemA, TotemB}, {TotemB, TotemA}}), true);
	TestEqual(TEXT("an override to a texture the item does not own swaps nothing"),
		AcItemReplacement::FindSurfaceSwaps(Classic, Textures, Swaps{{TextureA, 0x05000009}}).Num(), 0);
	TestEqual(TEXT("an override to a surface's own texture swaps nothing"),
		AcItemReplacement::FindSurfaceSwaps(Classic, Textures, Swaps{{TextureA, TextureA}}).Num(), 0);
	TestEqual(TEXT("section textures that do not match Classic swap nothing"),
		AcItemReplacement::FindSurfaceSwaps(Classic, OneTexture, Swaps{{TextureA, TextureB}}).Num(), 0);

	// A surface swaps only when every section of it shows the other surface's texture.
	FAcRuntimeStaticMeshData Split = Classic;
	AddQuad(Split, 40, [](float X, float Z) { return FVector2f(X / 10, Z / 10); });
	Split.Sections[2].SurfaceId = TotemA;
	const uint32 SplitTextures[] = {TextureA, TextureB, 0x05000003};
	TestEqual(TEXT("a surface half moved keeps its look"),
		AcItemReplacement::FindSurfaceSwaps(Split, SplitTextures, Swaps{{TextureA, TextureB}}).Num(), 0);

	// An alias names its sections as the base's, as the payload's tags do.
	FAcRuntimeStaticMeshData Alias = Classic;
	Alias.Sections[0].SurfaceId = 0x0800001A;
	Alias.Sections[1].SurfaceId = 0x0800001B;
	const Swaps AliasToBase = {{0x0800001A, TotemA}, {0x0800001B, TotemB}};
	TestEqual(TEXT("an alias's swaps are named as the base's"),
		AcItemReplacement::FindSurfaceSwaps(Alias, Textures, Swaps{{TextureA, TextureB}}, &AliasToBase)
			.OrderIndependentCompareEqual(Swaps{{TotemA, TotemB}}), true);

	// The payload: totem A in the left half of an 8x4 atlas (V down), totem B in the right half.
	FAcRuntimeStaticMeshData Payload;
	AddQuad(Payload, 0, [](float X, float Z) { return FVector2f(X / 20, 1 - Z / 10); });
	AddQuad(Payload, 20, [](float X, float Z) { return FVector2f(0.5f + X / 20, 1 - Z / 10); });
	Payload.Sections = {{0, 0, static_cast<uint32>(Payload.Indices.Num())}};
	const uint32 Surfaces[] = {TotemA, TotemA, TotemB, TotemB};

	TArray<int32> Source;
	TestTrue(TEXT("the swap builds"),
		AcItemReplacement::BuildSurfaceSwap(Payload, Surfaces, Classic, Swaps{{TotemA, TotemB}}, 8, 4, Source));
	for (int32 Pixel = 0; Pixel < 32 && Source.Num() == 32; ++Pixel)
	{
		const bool bOnA = Pixel % 8 < 4;
		TestEqual(*FString::Printf(TEXT("pixel %d draws %s"), Pixel,
			bOnA ? TEXT("B's pixel for the same Classic texel") : TEXT("itself")), Source[Pixel], bOnA ? Pixel + 4 : Pixel);
	}
	TestTrue(TEXT("the exchange builds"), AcItemReplacement::BuildSurfaceSwap(Payload, Surfaces, Classic,
		Swaps{{TotemA, TotemB}, {TotemB, TotemA}}, 8, 4, Source));
	for (int32 Pixel = 0; Pixel < 32 && Source.Num() == 32; ++Pixel)
	{
		TestEqual(*FString::Printf(TEXT("exchanged pixel %d draws the other totem's"), Pixel), Source[Pixel],
			Pixel % 8 < 4 ? Pixel + 4 : Pixel - 4);
	}

	// The tags decide, not retail's proportions: totem A authored where Classic has totem B still swaps as A, and takes
	// only B's own pixels.
	FAcRuntimeStaticMeshData Shifted;
	AddQuad(Shifted, 15, [](float X, float Z) { return FVector2f(X / 20, 1 - Z / 10); });
	AddQuad(Shifted, 40, [](float X, float Z) { return FVector2f(0.5f + X / 20, 1 - Z / 10); });
	Shifted.Sections = {{0, 0, static_cast<uint32>(Shifted.Indices.Num())}};
	TestTrue(TEXT("the swap of a part placed unlike retail's builds"),
		AcItemReplacement::BuildSurfaceSwap(Shifted, Surfaces, Classic, Swaps{{TotemA, TotemB}}, 8, 4, Source));
	for (int32 Pixel = 0; Pixel < 32 && Source.Num() == 32; ++Pixel)
	{
		const bool bOnA = Pixel % 8 < 4;
		TestTrue(*FString::Printf(TEXT("pixel %d draws %s"), Pixel, bOnA ? TEXT("one of B's pixels") : TEXT("itself")),
			bOnA ? Source[Pixel] % 8 >= 4 : Source[Pixel] == Pixel);
	}

	const uint32 Untagged[] = {0, 0, 0, 0};
	const uint32 OneSurface[] = {TotemA};
	TestFalse(TEXT("a payload without the surfaces' tags swaps nothing"),
		AcItemReplacement::BuildSurfaceSwap(Payload, Untagged, Classic, Swaps{{TotemA, TotemB}}, 8, 4, Source));
	TestEqual(TEXT("a refused swap leaves no remap"), Source.Num(), 0);
	TestFalse(TEXT("triangle surfaces that do not match the payload are refused"),
		AcItemReplacement::BuildSurfaceSwap(Payload, OneSurface, Classic, Swaps{{TotemA, TotemB}}, 8, 4, Source));
	return true;
}

// One mip of a test texture: Width x Height, its bytes as the corpus stores them.
static FAcRuntimeTextureData AcTestTexture(EAcRuntimeTexturePixelFormat Format, int32 Width, int32 Height,
	TArray<uint8> Bytes)
{
	FAcRuntimeTextureData Texture;
	Texture.Width = Width;
	Texture.Height = Height;
	Texture.PixelFormat = Format;
	FAcRuntimeTextureMipData& Mip = Texture.Mips.AddDefaulted_GetRef();
	Mip.Width = Width;
	Mip.Height = Height;
	Mip.Bytes = MoveTemp(Bytes);
	return Texture;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementSurfaceTintTest,
	"AcBridge.Items.ReplacementSurfaceTint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An alias whose crystal is another texture than its base's (#3291): each texture's texels and dominant hue, and the
// crystal's payload pixels turned from the base's hue to the variant's while every pixel of another hue, or none,
// keeps its authored colour.
bool FAcItemReplacementSurfaceTintTest::RunTest(const FString&)
{
	using EFormat = EAcRuntimeTexturePixelFormat;
	TArray<FColor> Texels;
	TestTrue(TEXT("a BGRA texture decodes"),
		FAcRuntimeTexture::DecodeTexels(AcTestTexture(EFormat::Bgra8, 2, 1, {0, 0, 200, 255, 255, 0, 0, 0}), Texels));
	TestTrue(TEXT("BGRA texels in order"),
		Texels.Num() == 2 && Texels[0] == FColor(200, 0, 0, 255) && Texels[1] == FColor(0, 0, 255, 0));
	// BC1: red and blue endpoints, the first eight texels (the top two rows) blue (index 1), the rest red (index 0).
	TestTrue(TEXT("a BC1 texture decodes"), FAcRuntimeTexture::DecodeTexels(
		AcTestTexture(EFormat::Bc1, 4, 4, {0x00, 0xF8, 0x1F, 0x00, 0x55, 0x55, 0x00, 0x00}), Texels));
	TestTrue(TEXT("BC1 rows: blue over red"), Texels.Num() == 16 && Texels[0] == FColor(0, 0, 255, 255) &&
		Texels[7] == FColor(0, 0, 255, 255) && Texels[8] == FColor(255, 0, 0, 255));
	// BC1 with the first endpoint below the second: index 3 is transparent black.
	TestTrue(TEXT("a punch-through BC1 texture decodes"), FAcRuntimeTexture::DecodeTexels(
		AcTestTexture(EFormat::Bc1, 4, 4, {0x1F, 0x00, 0x00, 0xF8, 0xFF, 0xFF, 0x00, 0x00}), Texels));
	TestTrue(TEXT("punch-through texels are transparent black"),
		Texels.Num() == 16 && Texels[0] == FColor(0, 0, 0, 0) && Texels[8] == FColor(0, 0, 255, 255));
	// BC3: an opaque alpha block over a green colour block.
	TestTrue(TEXT("a BC3 texture decodes"), FAcRuntimeTexture::DecodeTexels(AcTestTexture(EFormat::Bc3, 4, 4,
		{0xFF, 0x00, 0, 0, 0, 0, 0, 0, 0xE0, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}), Texels));
	TestTrue(TEXT("BC3 texels are opaque green"), Texels.Num() == 16 && Texels[15] == FColor(0, 255, 0, 255));
	TestFalse(TEXT("a truncated mip does not decode"),
		FAcRuntimeTexture::DecodeTexels(AcTestTexture(EFormat::Bc1, 4, 4, {0x00, 0xF8}), Texels));
	TestEqual(TEXT("a refused mip leaves no texels"), Texels.Num(), 0);

	// The dominant hue: streaked cyan, with a white highlight and a black shadow that do not pull it.
	float Hue = 0.0f;
	const FColor Cyan[] = {FColor(40, 180, 190), FColor(60, 150, 160), FColor(255, 255, 255), FColor(0, 0, 0)};
	TestTrue(TEXT("a cyan texture has a hue"), AcItemReplacement::FindDominantHue(Cyan, Hue));
	TestTrue(FString::Printf(TEXT("cyan (%.1f)"), Hue), Hue > 175.0f && Hue < 195.0f);
	const FColor Red[] = {FColor(220, 40, 60), FColor(150, 20, 30)};
	TestTrue(TEXT("a red texture has a hue"), AcItemReplacement::FindDominantHue(Red, Hue));
	TestTrue(FString::Printf(TEXT("red, across 0 (%.1f)"), Hue), Hue > 345.0f || Hue < 5.0f);
	const FColor Grey[] = {FColor(89, 100, 88), FColor(120, 120, 125)};
	TestFalse(TEXT("a grey texture has no hue"), AcItemReplacement::FindDominantHue(Grey, Hue));
	const FColor Transparent[] = {FColor(220, 40, 60, 0)};
	TestFalse(TEXT("a transparent texture has no hue"), AcItemReplacement::FindDominantHue(Transparent, Hue));

	// The payload: the crystal in the left half of an 8x4 atlas, the grip in the right half. The crystal's own pixels
	// are cyan, but its top row is a brown wrap and its second row a white highlight, both tagged as the crystal too.
	constexpr uint32 Crystal = 0x08000619;
	constexpr uint32 Grip = 0x08000206;
	FAcRuntimeStaticMeshData Payload;
	AddQuad(Payload, 0, [](float X, float Z) { return FVector2f(X / 20, 1 - Z / 10); });
	AddQuad(Payload, 20, [](float X, float Z) { return FVector2f(0.5f + X / 20, 1 - Z / 10); });
	Payload.Sections = {{0, 0, static_cast<uint32>(Payload.Indices.Num())}};
	const uint32 Surfaces[] = {Crystal, Crystal, Grip, Grip};
	const FColor Authored(50, 170, 180, 200);
	const FColor Wrap(120, 70, 30, 200);
	const FColor Highlight(235, 240, 240, 200);
	auto Paint = [&]()
	{
		TArray<FColor> Pixels;
		Pixels.Init(Authored, 32);
		for (int32 X = 0; X < 4; ++X)
		{
			Pixels[X] = Wrap;
			Pixels[8 + X] = Highlight;
		}
		return Pixels;
	};
	using FTints = TMap<uint32, AcItemReplacement::FSurfaceTint>;
	// The Assault crystal: cyan on the base, red on the variant.
	const FTints Assault = {{Crystal, {185.0f, 350.0f}}};
	TArray<FColor> Pixels = Paint();
	TestTrue(TEXT("the crystal shifts"), AcItemReplacement::TintSurfaces(Pixels, 8, 4, Payload, Surfaces, Assault));
	const FLinearColor AuthoredHsv = FLinearColor(Authored.R / 255.0f, Authored.G / 255.0f, Authored.B / 255.0f).LinearRGBToHSV();
	for (int32 Pixel = 0; Pixel < Pixels.Num(); ++Pixel)
	{
		const FColor Color = Pixels[Pixel];
		const int32 Row = Pixel / 8;
		if (Pixel % 8 >= 4)
		{
			TestEqual(*FString::Printf(TEXT("grip pixel %d keeps its authored colour"), Pixel), Color, Authored);
		}
		else if (Row == 0)
		{
			TestEqual(*FString::Printf(TEXT("wrap pixel %d keeps its brown"), Pixel), Color, Wrap);
		}
		else if (Row == 1)
		{
			TestTrue(*FString::Printf(TEXT("highlight pixel %d stays white (%s)"), Pixel, *Color.ToString()),
				FMath::Abs(Color.R - Highlight.R) <= 3 && FMath::Abs(Color.G - Highlight.G) <= 3 &&
				FMath::Abs(Color.B - Highlight.B) <= 3);
		}
		else
		{
			const FLinearColor Hsv = FLinearColor(Color.R / 255.0f, Color.G / 255.0f, Color.B / 255.0f).LinearRGBToHSV();
			TestTrue(*FString::Printf(TEXT("crystal pixel %d turns red at its own saturation and value (%s)"), Pixel,
				*Color.ToString()), FMath::Abs(FMath::FindDeltaAngleDegrees(Hsv.R, 350.0f + (AuthoredHsv.R - 185.0f))) < 2.0f &&
				FMath::IsNearlyEqual(Hsv.G, AuthoredHsv.G, 0.02f) && FMath::IsNearlyEqual(Hsv.B, AuthoredHsv.B, 0.02f) &&
				Color.A == Authored.A);
		}
	}

	const uint32 Untagged[] = {0, 0, 0, 0};
	const uint32 OneSurface[] = {Crystal};
	const TArray<FColor> Painted = Paint();
	Pixels = Painted;
	TestFalse(TEXT("a tint on a surface no part names shifts nothing"), AcItemReplacement::TintSurfaces(Pixels, 8, 4,
		Payload, Surfaces, FTints{{0x0800FFFF, {185.0f, 350.0f}}}));
	TestFalse(TEXT("a payload without surface tags shifts nothing"),
		AcItemReplacement::TintSurfaces(Pixels, 8, 4, Payload, Untagged, Assault));
	TestFalse(TEXT("triangle surfaces that do not match the payload are refused"),
		AcItemReplacement::TintSurfaces(Pixels, 8, 4, Payload, OneSurface, Assault));
	TestFalse(TEXT("no tints shift nothing"), AcItemReplacement::TintSurfaces(Pixels, 8, 4, Payload, Surfaces, FTints()));
	TestTrue(TEXT("a refused shift leaves the pixels as they were"), Pixels == Painted);
	TestEqual(TEXT("a base draws its own surfaces unshifted"), AcItemReplacement::FindSurfaceTints(0x02000F13).Num(), 0);
	return true;
}

// The palette tint as the recoloured materials draw it (AcItemRecolor, the shader's CPU mirror), applied to Pixels in
// place: the pixels guide the region smoothing, as the payload's base colour does.
static void TintPixels(TArray<FColor>& Pixels, int32 Width, int32 Height, const AcItemReplacement::FRegionMap& Map,
	TConstArrayView<uint32> Live, TConstArrayView<uint32> Default)
{
	AcItemRecolor::FRegions Regions;
	if (!AcItemRecolor::BuildRegions(Map, Pixels, Width, Height, Regions))
	{
		return;
	}
	const TArray<FLinearColor> Transforms = AcItemRecolor::BuildPaletteTransforms(Regions, Live, Default);
	for (int32 Y = 0; Y < Height; ++Y)
	{
		const int32 Row = FMath::Min(Y * Map.Size / Height, Map.Size - 1) * Map.Size;
		for (int32 X = 0; X < Width; ++X)
		{
			const int32 Texel = Row + FMath::Min(X * Map.Size / Width, Map.Size - 1);
			if (Regions.Texels[Texel].First == 0)
			{
				continue;
			}
			FColor& Pixel = Pixels[Y * Width + X];
			const uint8 Alpha = Pixel.A;
			Pixel = AcItemRecolor::ApplyPalette(FLinearColor(Pixel), Regions, Texel, Transforms).ToFColor(true);
			Pixel.A = Alpha;
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementTintTest,
	"AcBridge.Items.ReplacementTint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemReplacementTintTest::RunTest(const FString&)
{
	// An 8x8 map: index 0 on the left half, index 1 on the right, one unpaletted texel at (1, 1).
	AcItemReplacement::FRegionMap Region;
	Region.Size = 8;
	for (int32 Y = 0; Y < 8; ++Y)
	{
		for (int32 X = 0; X < 8; ++X)
		{
			Region.Indices.Add(X < 4 ? 0 : 1);
		}
	}
	Region.Indices[1 * 8 + 1] = AcItemReplacement::FRegionMap::NoIndex;
	const uint32 Default[] = {0xFF808080, 0xFFFFFFFF};
	const uint32 Live[] = {0xFF808080, 0xFF000000};
	TArray<FColor> Pixels;
	Pixels.Init(FColor(220, 220, 220, 77), 64);
	TintPixels(Pixels, 8, 8, Region, Live, Default);
	const FColor Kept = Pixels[4 * 8 + 0];
	TestTrue(TEXT("an unchanged palette entry keeps the authored colour"),
		FMath::Abs(Kept.R - 220) <= 1 && FMath::Abs(Kept.G - 220) <= 1 && FMath::Abs(Kept.B - 220) <= 1);
	const FColor Darkened = Pixels[4 * 8 + 7];
	TestTrue(TEXT("white to black darkens the texel"), Darkened.R < 80 && Darkened.G < 80 && Darkened.B < 80);
	TestEqual(TEXT("an unpaletted texel is untouched"), Pixels[1 * 8 + 1], FColor(220, 220, 220, 77));
	TestEqual(TEXT("alpha survives the tint"), Darkened.A, static_cast<uint8>(77));
	// At the boundary the smoothed ratio sits between the two sides.
	TestTrue(TEXT("the region boundary blends"), Pixels[4 * 8 + 3].R < 219 && Pixels[4 * 8 + 3].R > 80);

	// A strong brightening tint keeps its hue instead of washing out to white.
	AcItemReplacement::FRegionMap Uniform;
	Uniform.Size = 1;
	Uniform.Indices = {0};
	const uint32 MidGrey[] = {0xFF606060};
	const uint32 Blue[] = {0xFF4060FF};
	TArray<FColor> Bright;
	Bright.Init(FColor(128, 128, 128, 255), 1);
	TintPixels(Bright, 1, 1, Uniform, Blue, MidGrey);
	TestTrue(TEXT("an overbright tint stays blue"), Bright[0].B == 255 && Bright[0].R < 200);

	// A boundary where both the brightness and the hue change: grey recoloured red on the left, white darkened
	// to black on the right. The blend must be the average of the two transformed colours (a darker red than
	// the left), not the product of separately averaged brightness and hue, which leaks the authored grey in.
	// A mid-grey authored colour keeps the red below full brightness, so the per-pixel overflow rescale (which
	// runs after the blend) does not come into it.
	const uint32 MixedDefault[] = {0xFF808080, 0xFFFFFFFF};
	const uint32 MixedLive[] = {0xFFC02020, 0xFF000000};
	TArray<FColor> Mixed;
	Mixed.Init(FColor(128, 128, 128, 255), 64);
	Region.Indices[1 * 8 + 1] = 0;
	TintPixels(Mixed, 8, 8, Region, MixedLive, MixedDefault);
	const FColor FullRed = Mixed[4 * 8 + 0];
	const FColor Blend = Mixed[4 * 8 + 3];
	TestTrue(TEXT("the recoloured side is red"), FullRed.R > 150 && FullRed.G < 50 && FullRed.B < 50);
	TestTrue(TEXT("a boundary that changes brightness and hue blends to a darker red"),
		Blend.R < FullRed.R - 10 && Blend.R > 90 && Blend.G < 45 && Blend.B < 45);

	// The tachi's collar: pale brass on an orange-gold entry that the live palette turns grey. The gold has
	// almost no blue, so a per-channel ratio would turn the brass blue; it must come out grey.
	const uint32 Gold[] = {0xFFBC7B15};
	const uint32 Grey[] = {0xFF6E6E6E};
	TArray<FColor> Brass;
	Brass.Init(FColor(198, 178, 131, 255), 1);
	TintPixels(Brass, 1, 1, Uniform, Grey, Gold);
	TestTrue(TEXT("brass recoloured to grey comes out grey, not blue"),
		FMath::Abs(Brass[0].B - Brass[0].R) <= 8 && FMath::Abs(Brass[0].G - Brass[0].R) <= 8);

	// The buadren's drumhead (#3224): its purple ramp recoloured to the Black palette's near-black greys. At the
	// dark and pale ends of the ramp the hue change alone is well short of full, so the authored purple used to
	// survive; a palette that turns the entry neutral turns the texel neutral.
	const uint32 PurpleRamp[] = {0xFF140B14, 0xFF9F87A3};
	const uint32 BlackRamp[] = {0xFF080808, 0xFF4E4E4E};
	for (int32 Entry = 0; Entry < 2; ++Entry)
	{
		AcItemReplacement::FRegionMap Drumhead;
		Drumhead.Size = 1;
		Drumhead.Indices = {static_cast<uint16>(Entry)};
		TArray<FColor> Purple;
		Purple.Init(FColor(145, 79, 135, 255), 1);
		TintPixels(Purple, 1, 1, Drumhead, BlackRamp, PurpleRamp);
		const int32 Brightest = FMath::Max3(Purple[0].R, Purple[0].G, Purple[0].B);
		const int32 Darkest = FMath::Min3(Purple[0].R, Purple[0].G, Purple[0].B);
		TestTrue(FString::Printf(TEXT("purple recoloured to near-black grey comes out neutral (entry %d: %s)"), Entry,
			*Purple[0].ToString()), Brightest - Darkest <= 6 && Brightest < 110);
	}

	// A default that is grey but for a level or two of tint, recoloured to exact grey, has no hue to lose: the
	// authored colour keeps (nearly) its full saturation. The authored purple spans 66 levels.
	const uint32 TintedGrey[] = {0xFF808280};
	const uint32 ExactGrey[] = {0xFF808080};
	TArray<FColor> Detail;
	Detail.Init(FColor(145, 79, 135, 255), 1);
	TintPixels(Detail, 1, 1, Uniform, ExactGrey, TintedGrey);
	TestTrue(FString::Printf(TEXT("a near-grey default turned grey keeps the authored colour (%s)"),
		*Detail[0].ToString()), Detail[0].R - Detail[0].G >= 55 && Detail[0].B - Detail[0].G >= 45);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementListTest,
	"AcBridge.Items.ReplacementList",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The committed registrations: every listed item resolves by name and owns the payload it says it has (one with
// only a candidate under review, or listed retail-only, on this machine, has none); an elemental alias (Frost Spear reuses the spear)
// resolves by id but is not listed, so an inspector shows each payload once; an alias in another surface family
// carries its surface map.
bool FAcItemReplacementListTest::RunTest(const FString&)
{
	const TArray<AcItemReplacement::FRegisteredItem> Items = AcItemReplacement::ListItems();
	TestTrue(TEXT("items are registered"), Items.Num() > 0);
	for (const AcItemReplacement::FRegisteredItem& Item : Items)
	{
		TestEqual(*FString::Printf(TEXT("%s resolves by name"), *Item.Slug), AcItemReplacement::FindItem(Item.Slug), Item.SetupId);
		TestEqual(*FString::Printf(TEXT("%s has a payload exactly when it says so"), *Item.Slug),
			!AcItemReplacement::FindPayload(Item.SetupId).IsEmpty(), Item.bHasPayload);
		TestEqual(*FString::Printf(TEXT("%s has a candidate exactly when it says so"), *Item.Slug),
			!AcItemReplacement::FindCandidate(Item.SetupId).IsEmpty(), Item.bHasCandidate);
	}
	TestEqual(TEXT("the spear is its own base"), AcItemReplacement::FindItem(TEXT("spear")), 0x02000144u);
	TestEqual(TEXT("an alias resolves by id"), AcItemReplacement::FindItem(TEXT("0x0200056E")), 0x0200056Eu);
	TestFalse(TEXT("an alias is not listed"), Items.ContainsByPredicate([](const AcItemReplacement::FRegisteredItem& Item)
	{
		return Item.SetupId == 0x0200056E;
	}));
	TestNull(TEXT("an exact alias draws its base's surfaces"), AcItemReplacement::FindSurfaceMap(0x0200056E));
	TestNull(TEXT("a base draws its own surfaces"), AcItemReplacement::FindSurfaceMap(0x02000F13));
	// A Weeping axe variant draws the axe's geometry with the second surface family.
	const TMap<uint32, uint32>* WeepingAxe = AcItemReplacement::FindSurfaceMap(0x02000FC3);
	if (TestNotNull(TEXT("a Weeping variant carries its surface map"), WeepingAxe))
	{
		TestEqual(TEXT("the map names each of the variant's four surfaces"), WeepingAxe->Num(), 4);
		const uint32* Crystal = WeepingAxe->Find(0x08000590);
		TestTrue(TEXT("the variant's crystal stands for the base's"), Crystal && *Crystal == 0x08000AABu);
	}
	TestEqual(TEXT("an unknown name resolves to nothing"), AcItemReplacement::FindItem(TEXT("no-such-item")), 0u);
	return true;
}

#endif
