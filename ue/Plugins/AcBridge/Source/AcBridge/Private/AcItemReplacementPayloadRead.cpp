// Reading an authored item payload's mesh.json (AcItemReplacement::ReadPayload): every LOD's mesh with its section
// surfaces and per-triangle tags. Moved verbatim from AcItemReplacement.cpp.
#include "AcItemReplacementPrivate.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static constexpr const TCHAR* AcItemPayloadFormat = TEXT("mattekar-authored-item-1");
static constexpr const TCHAR* AcItemLodPayloadFormat = TEXT("mattekar-authored-item-2");
// item-2 plus, per LOD, the triangles that are gems and the retail surface each gem replaces.
static constexpr const TCHAR* AcItemGemPayloadFormat = TEXT("mattekar-authored-item-3");
// item-2 plus, per LOD, the retail surface every triangle stands in for, which picks its finish and recolour range.
static constexpr const TCHAR* AcItemSurfacePayloadFormat = TEXT("mattekar-authored-item-4");

static bool AcRowNumbers(const TSharedPtr<FJsonValue>& Value, int32 Count, double* Out)
{
	const TArray<TSharedPtr<FJsonValue>>* Row = nullptr;
	if (!Value->TryGetArray(Row) || Row->Num() != Count)
	{
		return false;
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (!(*Row)[Index]->TryGetNumber(Out[Index]) || !FMath::IsFinite(Out[Index]))
		{
			return false;
		}
	}
	return true;
}

// One mesh's vertex rows and triangle indices (an item-1 document, or one entry of an item-2 lods array).
static bool AcReadPayloadMesh(const FJsonObject& Object, FAcRuntimeStaticMeshData& OutMesh)
{
	const TArray<TSharedPtr<FJsonValue>>* Vertices = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Indices = nullptr;
	if (!Object.TryGetArrayField(TEXT("vertices"), Vertices) || !Object.TryGetArrayField(TEXT("indices"), Indices) ||
		Vertices->Num() < 3 || Vertices->Num() > 200000 || Indices->IsEmpty() || Indices->Num() > 1200000 ||
		Indices->Num() % 3 != 0)
	{
		return false;
	}
	FAcRuntimeStaticMeshData Parsed;
	Parsed.Vertices.Reserve(Vertices->Num());
	for (const TSharedPtr<FJsonValue>& Item : *Vertices)
	{
		double Values[8];
		if (!AcRowNumbers(Item, 8, Values))
		{
			return false;
		}
		FAcRuntimeStaticMeshVertex Vertex;
		Vertex.Position = FVector3f(Values[0], Values[1], Values[2]);
		Vertex.Normal = FVector3f(Values[3], Values[4], Values[5]);
		Vertex.Uv = FVector2f(Values[6], Values[7]);
		if (Vertex.Position.GetAbsMax() > 100000.0f || !FMath::IsNearlyEqual(Vertex.Normal.SizeSquared(), 1.0f, 0.02f))
		{
			return false;
		}
		Parsed.Vertices.Add(Vertex);
	}
	Parsed.Indices.Reserve(Indices->Num());
	for (const TSharedPtr<FJsonValue>& Item : *Indices)
	{
		double Index = 0;
		if (!Item->TryGetNumber(Index) || Index != FMath::FloorToDouble(Index) || Index < 0 || Index >= Parsed.Vertices.Num())
		{
			return false;
		}
		Parsed.Indices.Add(static_cast<uint32>(Index));
	}
	Parsed.Sections.Add({0, 0, static_cast<uint32>(Parsed.Indices.Num())});
	OutMesh = MoveTemp(Parsed);
	return true;
}

// A LOD's surface tags under Key (item-3 "gems", item-4 "surfaces"): per triangle of a mesh with TriangleCount
// triangles, the retail surface it stands in for (0 for an untagged one); empty when the list is. Each entry names
// a distinct surface and at least one triangle, and no triangle is listed twice. bEveryTriangle (item-4) requires
// every triangle to be listed.
static bool AcReadPayloadTags(const FJsonObject& Object, const TCHAR* Key, int32 TriangleCount, bool bEveryTriangle,
	TArray<uint32>& OutSurfaces)
{
	const TArray<TSharedPtr<FJsonValue>>* Gems = nullptr;
	if (!Object.TryGetArrayField(Key, Gems))
	{
		return false;
	}
	TArray<uint32> Surfaces;
	TSet<uint32> Seen;
	for (const TSharedPtr<FJsonValue>& Gem : *Gems)
	{
		const TSharedPtr<FJsonObject>* GemObject = nullptr;
		FString SurfaceText;
		const TArray<TSharedPtr<FJsonValue>>* Triangles = nullptr;
		uint32 SurfaceId = 0;
		if (!Gem->TryGetObject(GemObject) || (*GemObject)->Values.Num() != 2 ||
			!(*GemObject)->TryGetStringField(TEXT("surface"), SurfaceText) || !AcParseSurfaceId(SurfaceText, SurfaceId) ||
			!(*GemObject)->TryGetArrayField(TEXT("triangles"), Triangles) || Triangles->IsEmpty())
		{
			return false;
		}
		bool bAlreadySeen = false;
		Seen.Add(SurfaceId, &bAlreadySeen);
		if (bAlreadySeen)
		{
			return false;
		}
		if (Surfaces.IsEmpty())
		{
			Surfaces.Init(0, TriangleCount);
		}
		for (const TSharedPtr<FJsonValue>& Item : *Triangles)
		{
			double Triangle = 0;
			if (!Item->TryGetNumber(Triangle) || Triangle != FMath::FloorToDouble(Triangle) || Triangle < 0 ||
				Triangle >= TriangleCount || Surfaces[static_cast<int32>(Triangle)] != 0)
			{
				return false;
			}
			Surfaces[static_cast<int32>(Triangle)] = SurfaceId;
		}
	}
	if (bEveryTriangle && (Surfaces.Num() != TriangleCount || Surfaces.Contains(0u)))
	{
		return false;
	}
	OutSurfaces = MoveTemp(Surfaces);
	return true;
}

bool AcItemReplacement::ReadPayload(const FString& Json, TArray<FAcRuntimeStaticMeshData>& OutLods,
	TArray<TArray<uint32>>& OutTriangleSurfaces, FString& OutError)
{
	OutLods.Reset();
	OutTriangleSurfaces.Reset();
	OutError = TEXT("invalid authored item payload");
	TSharedPtr<FJsonObject> Root;
	FString Format;
	if (Json.Len() > 64 * 1024 * 1024 || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) ||
		!Root || !Root->TryGetStringField(TEXT("format"), Format))
	{
		return false;
	}
	TArray<FAcRuntimeStaticMeshData> Lods;
	TArray<TArray<uint32>> TriangleSurfaces;
	if (Format == AcItemPayloadFormat)
	{
		if (Root->Values.Num() != 3 || !AcReadPayloadMesh(*Root, Lods.AddDefaulted_GetRef()))
		{
			return false;
		}
		TriangleSurfaces.AddDefaulted();
	}
	else if (Format == AcItemLodPayloadFormat || Format == AcItemGemPayloadFormat || Format == AcItemSurfacePayloadFormat)
	{
		// Exactly the detail mesh, then the budget mesh; item-3 adds each LOD's gems, item-4 every triangle's surface.
		const bool bSurfaces = Format == AcItemSurfacePayloadFormat;
		const bool bGems = bSurfaces || Format == AcItemGemPayloadFormat;
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		if (Root->Values.Num() != 2 || !Root->TryGetArrayField(TEXT("lods"), Entries) || Entries->Num() != 2)
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Entry : *Entries)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FAcRuntimeStaticMeshData& Lod = Lods.AddDefaulted_GetRef();
			TArray<uint32>& Surfaces = TriangleSurfaces.AddDefaulted_GetRef();
			if (!Entry->TryGetObject(Object) || (*Object)->Values.Num() != (bGems ? 3 : 2) ||
				!AcReadPayloadMesh(**Object, Lod) ||
				(bGems && !AcReadPayloadTags(**Object, bSurfaces ? TEXT("surfaces") : TEXT("gems"), Lod.Indices.Num() / 3,
					bSurfaces, Surfaces)))
			{
				return false;
			}
		}
	}
	else
	{
		return false;
	}
	OutLods = MoveTemp(Lods);
	OutTriangleSurfaces = MoveTemp(TriangleSurfaces);
	OutError.Reset();
	return true;
}
