#include "AcMeshTextureDensity.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetManifestLoaders.h"
#include "AcRuntimeStaticMesh.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshAttributes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMeshTextureDensityTest,
	"Mattekar.Rendering.TextureStreamingDensity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Adds a 100 cm square at X offset Left to Group, its UVs spanning UVRepeats units on each axis.
static void AddSquare(FMeshDescription& Description, FPolygonGroupID Group, float Left, float UVRepeats)
{
	FStaticMeshAttributes Attributes(Description);
	TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
	TVertexInstanceAttributesRef<FVector2f> Texcoords = Attributes.GetVertexInstanceUVs();
	const FVector2f Corners[4] = {FVector2f(0, 0), FVector2f(1, 0), FVector2f(1, 1), FVector2f(0, 1)};
	TArray<FVertexInstanceID> Instances;
	for (const FVector2f& Corner : Corners)
	{
		const FVertexID Vertex = Description.CreateVertex();
		Positions[Vertex] = FVector3f(Left + Corner.X * 100.0f, Corner.Y * 100.0f, 0.0f);
		const FVertexInstanceID Instance = Description.CreateVertexInstance(Vertex);
		Texcoords.Set(Instance, 0, Corner * UVRepeats);
		Instances.Add(Instance);
	}
	const FVertexInstanceID First[3] = {Instances[0], Instances[1], Instances[2]};
	const FVertexInstanceID Second[3] = {Instances[0], Instances[2], Instances[3]};
	Description.CreateTriangle(Group, First);
	Description.CreateTriangle(Group, Second);
}

bool FAcMeshTextureDensityTest::RunTest(const FString& Parameters)
{
	// The streamer asks each texture for slot density x component scale texels per unit of screen
	// size; a placeholder 1.0 left authored 2K textures on runtime-built meshes at 64-128 px (#3671).
	FMeshDescription Description;
	FStaticMeshAttributes Attributes(Description);
	Attributes.Register();
	Attributes.GetVertexInstanceUVs().SetNumChannels(1);
	const FPolygonGroupID Mapped = Description.CreatePolygonGroup();
	const FPolygonGroupID Tiled = Description.CreatePolygonGroup();
	AddSquare(Description, Mapped, 0.0f, 1.0f);
	AddSquare(Description, Tiled, 200.0f, 2.0f);

	float WeightedDensity = 0.0f;
	float Weight = 0.0f;
	AcMeshTextureDensity::Accumulate(Description, Mapped.GetValue(), WeightedDensity, Weight);
	FMeshUVChannelInfo Info = AcMeshTextureDensity::Measured(WeightedDensity, Weight);
	TestTrue(TEXT("a measured slot is initialized"), Info.bInitialized);
	TestFalse(TEXT("a measured slot is not an override"), Info.bOverrideDensities);
	TestEqual(TEXT("one UV unit across 100 cm measures 100 cm per UV"), Info.LocalUVDensities[0], 100.0f, 0.01f);
	WeightedDensity = 0.0f;
	Weight = 0.0f;
	AcMeshTextureDensity::Accumulate(Description, Tiled.GetValue(), WeightedDensity, Weight);
	TestEqual(TEXT("each group measures alone"),
		AcMeshTextureDensity::Measured(WeightedDensity, Weight).LocalUVDensities[0], 50.0f, 0.01f);
	WeightedDensity = 0.0f;
	Weight = 0.0f;
	AcMeshTextureDensity::Accumulate(Description, INDEX_NONE, WeightedDensity, Weight);
	TestEqual(TEXT("every group together averages by sqrt(area) weight"),
		AcMeshTextureDensity::Measured(WeightedDensity, Weight).LocalUVDensities[0], 75.0f, 0.01f);
	WeightedDensity = 0.0f;
	Weight = 0.0f;
	AcMeshTextureDensity::Accumulate(Description, 7, WeightedDensity, Weight);
	Info = AcMeshTextureDensity::Measured(WeightedDensity, Weight);
	TestTrue(TEXT("an unknown group still yields an initialized slot"), Info.bInitialized);
	TestEqual(TEXT("an unknown group measures nothing"), Info.LocalUVDensities[0], 0.0f);

	Info = AcMeshTextureDensity::Projected(1200.0f);
	TestTrue(TEXT("a projection is an override"), Info.bOverrideDensities && Info.bInitialized);
	for (int32 Channel = 0; Channel < MAX_TEXCOORDS; ++Channel)
	{
		TestEqual(FString::Printf(TEXT("channel %d takes the projection's repeat"), Channel), Info.LocalUVDensities[Channel], 1200.0f);
	}

	// A runtime ACSM mesh: each section's slot carries that section's own measurement.
	FAcRuntimeStaticMeshData Data;
	for (int32 Number = 0; Number < 2; ++Number)
	{
		FAcRuntimeStaticMeshSection& Section = Data.Sections.AddDefaulted_GetRef();
		Section.SurfaceId = 0x08000001u + Number;
		Section.FirstIndex = Number * 6;
		Section.IndexCount = 6;
		const float Repeats = Number == 0 ? 1.0f : 4.0f;
		const int32 Base = Data.Vertices.Num();
		for (const FVector2f& Corner : {FVector2f(0, 0), FVector2f(1, 0), FVector2f(1, 1), FVector2f(0, 1)})
		{
			FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
			Vertex.Position = FVector3f(Number * 200.0f + Corner.X * 100.0f, Corner.Y * 100.0f, 0.0f);
			Vertex.Normal = FVector3f(0.0f, 0.0f, 1.0f);
			Vertex.Uv = Corner * Repeats;
		}
		Data.Indices.Append({static_cast<uint32>(Base), static_cast<uint32>(Base + 2), static_cast<uint32>(Base + 1),
			static_cast<uint32>(Base), static_cast<uint32>(Base + 3), static_cast<uint32>(Base + 2)});
	}
	FString Error;
	UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, UMaterial::GetDefaultMaterial(MD_Surface), Error);
	if (!TestNotNull(TEXT("runtime static mesh builds"), Mesh)) { return false; }
	TestEqual(TEXT("the first section's slot measures its own UVs"),
		Mesh->GetStaticMaterials()[0].UVChannelData.LocalUVDensities[0], 100.0f, 0.01f);
	TestEqual(TEXT("the second section's slot measures its own UVs"),
		Mesh->GetStaticMaterials()[1].UVChannelData.LocalUVDensities[0], 25.0f, 0.01f);

	// The terrain splat's repeat: the finest tile_scale_m however the manifest nests it.
	const FString Manifest = TEXT("{\"tundra\":{\"maps\":{\"tile_scale_m\":24,\"macro_scale_m\":96}},")
		TEXT("\"volcanic\":{\"materials\":{\"ash\":{\"maps\":{\"tile_scale_m\":9}},\"lava\":{\"maps\":{\"tile_scale_m\":22}}}},")
		TEXT("\"turf\":{\"maps\":{\"tile_scale_m\":0}}}");
	TSharedPtr<FJsonObject> Root;
	if (!TestTrue(TEXT("manifest parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Manifest), Root) && Root.IsValid())) { return false; }
	TestEqual(TEXT("the finest positive tile scale wins"), AcAssetLibraryPrivate::FinestTileScaleMeters(*Root), 9.0);
	TestEqual(TEXT("a manifest without layers has none"),
		AcAssetLibraryPrivate::FinestTileScaleMeters(FJsonObject()), 0.0);
	return true;
}
#endif
