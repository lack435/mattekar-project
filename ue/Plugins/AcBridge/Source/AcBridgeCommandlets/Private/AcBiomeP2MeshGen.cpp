#include "AcBiomeP2MeshGen.h"

#include "AcBiomeP2AssetGenShared.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "UObject/Package.h"

#include <openssl/sha.h>

namespace AcBiomeP2AssetGenPrivate
{
	constexpr float FineCellHalfExtentMeters = 3.0f;
	constexpr float MaximumFinePlacementScale = 1.10f;
	constexpr float MaximumAuthoredRadiusMeters =
		FineCellHalfExtentMeters / MaximumFinePlacementScale;
	constexpr float MaximumBedrockCapRadiusMeters = 4.5f;
	constexpr float MaximumAuthoredHeightMeters = 1.0f;

	struct FAuthoredMeshPayload
	{
		TArray<FVector3f> Vertices;
		TArray<FIntVector> Triangles;
		TArray<FVector4f> Colors;
		TArray<FVector2f> Uvs;
		FVector3f BoundsMinCm = FVector3f::ZeroVector;
		FVector3f BoundsMaxCm = FVector3f::ZeroVector;
	};

	static bool JsonNumber(const TSharedPtr<FJsonValue>& Value, double& Out)
	{
		return Value.IsValid() && Value->Type == EJson::Number &&
			Value->TryGetNumber(Out) && FMath::IsFinite(Out);
	}

	static bool JsonRow(
		const TSharedPtr<FJsonValue>& Value, int32 Width, TArray<double>& Out)
	{
		if (!Value.IsValid() || Value->Type != EJson::Array) { return false; }
		const TArray<TSharedPtr<FJsonValue>>& Row = Value->AsArray();
		if (Row.Num() != Width) { return false; }
		Out.Reset(Width);
		for (const TSharedPtr<FJsonValue>& Item : Row)
		{
			double Number = 0.0;
			if (!JsonNumber(Item, Number)) { return false; }
			Out.Add(Number);
		}
		return true;
	}

	static bool JsonVector3Field(
		const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FVector3f& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Object.IsValid() || !Object->TryGetArrayField(Field, Values) || Values == nullptr)
		{
			return false;
		}
		if (Values->Num() != 3) { return false; }
		double Row[3]{};
		for (int32 Index = 0; Index < 3; ++Index)
		{
			if (!JsonNumber((*Values)[Index], Row[Index])) { return false; }
		}
		Out = FVector3f(
			static_cast<float>(Row[0]), static_cast<float>(Row[1]),
			static_cast<float>(Row[2]));
		return true;
	}

	static bool ValidateProvenance(
		const FString& PayloadPath, const TCHAR* ExpectedAssetId,
		const FString& PayloadSha256, const FAuthoredMeshPayload& Payload,
		double ExpectedAuthoredRevision, FString& OutError)
	{
		FString ProvenancePath = PayloadPath;
		if (!ProvenancePath.RemoveFromEnd(TEXT(".mesh.json")))
		{
			OutError = FString::Printf(TEXT("authored payload path has no mesh suffix: %s"),
				*PayloadPath);
			return false;
		}
		ProvenancePath += TEXT(".provenance.json");
		FString Json;
		if (!FFileHelper::LoadFileToString(Json, *ProvenancePath))
		{
			OutError = FString::Printf(TEXT("missing authored provenance: %s"), *ProvenancePath);
			return false;
		}
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			OutError = FString::Printf(TEXT("invalid authored provenance JSON: %s"),
				*ProvenancePath);
			return false;
		}
		FString AssetId;
		FString Status;
		FString License;
		double Revision = 0.0;
		const TSharedPtr<FJsonObject>* Promotion = nullptr;
		const TSharedPtr<FJsonObject>* Geometry = nullptr;
		const TSharedPtr<FJsonObject>* Bounds = nullptr;
		const TSharedPtr<FJsonObject>* Integration = nullptr;
		if (!Root->TryGetStringField(TEXT("asset_id"), AssetId) ||
			AssetId != ExpectedAssetId ||
			!Root->TryGetStringField(TEXT("status"), Status) || Status != TEXT("integrated") ||
			!Root->TryGetStringField(TEXT("spdx_license"), License) || License != TEXT("MIT") ||
			!Root->TryGetNumberField(TEXT("authored_revision"), Revision) ||
			Revision != ExpectedAuthoredRevision ||
			!Root->TryGetObjectField(TEXT("promotion"), Promotion) || Promotion == nullptr ||
			!Root->TryGetObjectField(TEXT("geometry"), Geometry) || Geometry == nullptr ||
			!(*Geometry)->TryGetObjectField(TEXT("bounds"), Bounds) || Bounds == nullptr ||
			!Root->TryGetObjectField(TEXT("integration"), Integration) || Integration == nullptr)
		{
			OutError = FString::Printf(TEXT("authored provenance contract mismatch: %s"),
				*ProvenancePath);
			return false;
		}
		FString PromotionSchema;
		FString PromotionSha;
		FString Collision;
		FVector3f DeclaredMinMeters;
		FVector3f DeclaredMaxMeters;
		if (!(*Promotion)->TryGetStringField(TEXT("schema"), PromotionSchema) ||
			PromotionSchema != TEXT("mattekar.authored-static-mesh.v1") ||
			!(*Promotion)->TryGetStringField(TEXT("sha256"), PromotionSha) ||
			PromotionSha.ToLower() != PayloadSha256 ||
			!(*Integration)->TryGetStringField(TEXT("generated_collision"), Collision) ||
			Collision != TEXT("None") ||
			!JsonVector3Field(*Bounds, TEXT("min_m"), DeclaredMinMeters) ||
			!JsonVector3Field(*Bounds, TEXT("max_m"), DeclaredMaxMeters))
		{
			OutError = FString::Printf(TEXT("authored provenance values mismatch: %s"),
				*ProvenancePath);
			return false;
		}
		const FVector3f DeclaredMinCm = DeclaredMinMeters * 100.0f;
		const FVector3f DeclaredMaxCm = DeclaredMaxMeters * 100.0f;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (!FMath::IsNearlyEqual(DeclaredMinCm[Axis], Payload.BoundsMinCm[Axis], 0.001f) ||
				!FMath::IsNearlyEqual(DeclaredMaxCm[Axis], Payload.BoundsMaxCm[Axis], 0.001f))
			{
				OutError = FString::Printf(TEXT("authored provenance bounds mismatch: %s"),
					*ProvenancePath);
				return false;
			}
		}
		return true;
	}

	static bool LoadAuthoredMeshPayload(
		const TCHAR* SourceDirectory, const TCHAR* SourceFile,
		const TCHAR* ExpectedAssetId, double ExpectedAuthoredRevision,
		FAuthoredMeshPayload& OutPayload, FString& OutError)
	{
		OutPayload = {};
		OutError.Reset();
		const FString Path = FPaths::Combine(
			FPaths::ProjectDir(), TEXT("SourceArt"), TEXT("Mattekar"),
			TEXT("Rendition"), TEXT("Biome"), SourceDirectory, SourceFile);
		TArray<uint8> PayloadBytes;
		if (!FFileHelper::LoadFileToArray(PayloadBytes, *Path) || PayloadBytes.IsEmpty())
		{
			OutError = FString::Printf(TEXT("missing authored mesh payload: %s"), *Path);
			return false;
		}
		uint8 Digest[SHA256_DIGEST_LENGTH]{};
		if (SHA256(PayloadBytes.GetData(), static_cast<size_t>(PayloadBytes.Num()), Digest) == nullptr)
		{
			OutError = FString::Printf(TEXT("cannot hash authored mesh payload: %s"), *Path);
			return false;
		}
		const FString PayloadSha256 = BytesToHex(Digest, SHA256_DIGEST_LENGTH).ToLower();
		FString Json;
		if (!FFileHelper::LoadFileToString(Json, *Path))
		{
			OutError = FString::Printf(TEXT("missing authored mesh payload: %s"), *Path);
			return false;
		}
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			OutError = FString::Printf(TEXT("invalid authored mesh JSON: %s"), *Path);
			return false;
		}
		FString Schema;
		FString AssetId;
		FString License;
		FString Units;
		FString Coordinates;
		double Revision = 0.0;
		const TArray<TSharedPtr<FJsonValue>>* Vertices = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Triangles = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Colors = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Uvs = nullptr;
		if (!Root->TryGetStringField(TEXT("schema"), Schema) ||
			Schema != TEXT("mattekar.authored-static-mesh.v1") ||
			!Root->TryGetStringField(TEXT("asset_id"), AssetId) ||
			AssetId != ExpectedAssetId ||
			!Root->TryGetStringField(TEXT("spdx_license"), License) || License != TEXT("MIT") ||
			!Root->TryGetStringField(TEXT("units"), Units) || Units != TEXT("meters") ||
			!Root->TryGetStringField(TEXT("coordinate_system"), Coordinates) ||
			Coordinates != TEXT("BlenderZUpRightHanded") ||
			!Root->TryGetNumberField(TEXT("authored_revision"), Revision) ||
			Revision != ExpectedAuthoredRevision ||
			!Root->TryGetArrayField(TEXT("vertices"), Vertices) || Vertices == nullptr ||
			!Root->TryGetArrayField(TEXT("triangles"), Triangles) || Triangles == nullptr ||
			!Root->TryGetArrayField(TEXT("colors"), Colors) || Colors == nullptr ||
			!Root->TryGetArrayField(TEXT("uvs"), Uvs) || Uvs == nullptr ||
			Vertices->IsEmpty() || Vertices->Num() > 20000 ||
			Triangles->IsEmpty() || Triangles->Num() > 30000 ||
			Colors->Num() != Vertices->Num() || Uvs->Num() != Vertices->Num())
		{
			OutError = FString::Printf(TEXT("authored mesh contract mismatch: %s"), *Path);
			return false;
		}

		TArray<double> Row;
		OutPayload.Vertices.Reserve(Vertices->Num());
		OutPayload.Colors.Reserve(Colors->Num());
		OutPayload.Uvs.Reserve(Uvs->Num());
		const float Limit = TNumericLimits<float>::Max();
		OutPayload.BoundsMinCm = FVector3f(Limit, Limit, Limit);
		OutPayload.BoundsMaxCm = FVector3f(-Limit, -Limit, -Limit);
		for (int32 Index = 0; Index < Vertices->Num(); ++Index)
		{
			if (!JsonRow((*Vertices)[Index], 3, Row))
			{
				OutError = FString::Printf(TEXT("invalid authored vertex row %d: %s"), Index, *Path);
				return false;
			}
			const float SourceX = static_cast<float>(Row[0]);
			const float SourceY = static_cast<float>(Row[1]);
			const float SourceZ = static_cast<float>(Row[2]);
			const bool bTerrainScaleBedrockCap =
				FCString::Strcmp(ExpectedAssetId, TEXT("tundra-embedded-slate")) == 0 ||
				FCString::Strcmp(ExpectedAssetId, TEXT("tundra-scree-cluster")) == 0;
			const float RadiusLimit = bTerrainScaleBedrockCap
				? MaximumBedrockCapRadiusMeters : MaximumAuthoredRadiusMeters;
			if (FMath::Sqrt(SourceX * SourceX + SourceY * SourceY) > RadiusLimit)
			{
				OutError = FString::Printf(
					TEXT("authored mesh exceeds its placement radius limit at vertex %d: %s"),
					Index, *Path);
				return false;
			}
			if (SourceZ > MaximumAuthoredHeightMeters)
			{
				OutError = FString::Printf(
					TEXT("authored mesh exceeds its fine-dressing height limit at vertex %d: %s"),
					Index, *Path);
				return false;
			}
			const FVector3f Position(
				SourceX * 100.0f,
				-SourceY * 100.0f,
				SourceZ * 100.0f);
			if (!FMath::IsFinite(Position.X) || !FMath::IsFinite(Position.Y) ||
				!FMath::IsFinite(Position.Z))
			{
				OutError = FString::Printf(TEXT("non-finite authored vertex %d: %s"), Index, *Path);
				return false;
			}
			OutPayload.Vertices.Add(Position);
			OutPayload.BoundsMinCm.X = FMath::Min(OutPayload.BoundsMinCm.X, SourceX * 100.0f);
			OutPayload.BoundsMinCm.Y = FMath::Min(OutPayload.BoundsMinCm.Y, SourceY * 100.0f);
			OutPayload.BoundsMinCm.Z = FMath::Min(OutPayload.BoundsMinCm.Z, SourceZ * 100.0f);
			OutPayload.BoundsMaxCm.X = FMath::Max(OutPayload.BoundsMaxCm.X, SourceX * 100.0f);
			OutPayload.BoundsMaxCm.Y = FMath::Max(OutPayload.BoundsMaxCm.Y, SourceY * 100.0f);
			OutPayload.BoundsMaxCm.Z = FMath::Max(OutPayload.BoundsMaxCm.Z, SourceZ * 100.0f);
			if (!JsonRow((*Colors)[Index], 4, Row))
			{
				OutError = FString::Printf(TEXT("invalid authored color row %d: %s"), Index, *Path);
				return false;
			}
			const FVector4f Color(
				static_cast<float>(Row[0]), static_cast<float>(Row[1]),
				static_cast<float>(Row[2]), static_cast<float>(Row[3]));
			if (!FMath::IsFinite(Color.X) || !FMath::IsFinite(Color.Y) ||
				!FMath::IsFinite(Color.Z) || !FMath::IsFinite(Color.W))
			{
				OutError = FString::Printf(TEXT("non-finite authored color row %d: %s"), Index, *Path);
				return false;
			}
			OutPayload.Colors.Add(Color);
			if (!JsonRow((*Uvs)[Index], 2, Row))
			{
				OutError = FString::Printf(TEXT("invalid authored UV row %d: %s"), Index, *Path);
				return false;
			}
			const FVector2f Uv(static_cast<float>(Row[0]), static_cast<float>(Row[1]));
			if (!FMath::IsFinite(Uv.X) || !FMath::IsFinite(Uv.Y))
			{
				OutError = FString::Printf(TEXT("non-finite authored UV row %d: %s"), Index, *Path);
				return false;
			}
			OutPayload.Uvs.Add(Uv);
		}
		OutPayload.Triangles.Reserve(Triangles->Num());
		for (int32 TriangleIndex = 0; TriangleIndex < Triangles->Num(); ++TriangleIndex)
		{
			if (!JsonRow((*Triangles)[TriangleIndex], 3, Row))
			{
				OutError = FString::Printf(TEXT("invalid authored triangle row %d: %s"),
					TriangleIndex, *Path);
				return false;
			}
			FIntVector Triangle;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const double Number = Row[Corner];
				if (Number != FMath::TruncToDouble(Number) || Number < 0.0 ||
					Number >= static_cast<double>(Vertices->Num()))
				{
					OutError = FString::Printf(
						TEXT("authored mesh triangle %d corner %d out of range: %s"),
						TriangleIndex, Corner, *Path);
					return false;
				}
				Triangle[Corner] = static_cast<int32>(Number);
			}
			if (Triangle.X == Triangle.Y || Triangle.Y == Triangle.Z || Triangle.Z == Triangle.X)
			{
				OutError = FString::Printf(
					TEXT("authored mesh degenerate triangle %d: %s"), TriangleIndex, *Path);
				return false;
			}
			OutPayload.Triangles.Add(Triangle);
		}
		return ValidateProvenance(
			Path, ExpectedAssetId, PayloadSha256, OutPayload,
			ExpectedAuthoredRevision, OutError);
	}

	UStaticMesh* BuildAuthoredMesh(
		const TCHAR* AssetName, UMaterialInterface* Material,
		const TCHAR* SourceDirectory, const TCHAR* SourceFile,
		const TCHAR* ExpectedAssetId, double ExpectedAuthoredRevision,
		const FVector3f& ImportScale, bool bPreserveLinearShaderColors)
	{
		FAuthoredMeshPayload Payload;
		FString Error;
		if (!LoadAuthoredMeshPayload(
				SourceDirectory, SourceFile, ExpectedAssetId,
				ExpectedAuthoredRevision, Payload, Error))
		{
			UE_LOG(LogAcBiomeP2AssetGen, Error, TEXT("%s"), *Error);
			return nullptr;
		}
		const FString PackageName = FString(AssetRoot) + TEXT("/") + AssetName;
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(
			nullptr, *(PackageName + TEXT(".") + AssetName));
		UPackage* Package = Mesh ? Mesh->GetPackage() : CreatePackage(*PackageName);
		if (Package == nullptr) { return nullptr; }
		const bool bCreated = Mesh == nullptr;
		if (Mesh == nullptr)
		{
			Mesh = NewObject<UStaticMesh>(
				Package, AssetName, RF_Public | RF_Standalone | RF_Transactional);
		}
		if (Mesh == nullptr) { return nullptr; }

		FMeshDescription Description;
		FStaticMeshAttributes Attributes(Description);
		Attributes.Register();
		auto Positions = Attributes.GetVertexPositions();
		auto Normals = Attributes.GetVertexInstanceNormals();
		auto Tangents = Attributes.GetVertexInstanceTangents();
		auto BinormalSigns = Attributes.GetVertexInstanceBinormalSigns();
		auto Colors = Attributes.GetVertexInstanceColors();
		auto Uvs = Attributes.GetVertexInstanceUVs();
		auto SlotNames = Attributes.GetPolygonGroupMaterialSlotNames();
		Uvs.SetNumChannels(1);
		const FPolygonGroupID Group = Description.CreatePolygonGroup();
		SlotNames[Group] = TEXT("foliage");
		TArray<FVertexID> VertexIds;
		VertexIds.Reserve(Payload.Vertices.Num());
		for (const FVector3f& Position : Payload.Vertices)
		{
			const FVertexID Vertex = Description.CreateVertex();
			Positions[Vertex] = Position * ImportScale;
			VertexIds.Add(Vertex);
		}
		for (const FIntVector& Triangle : Payload.Triangles)
		{
			// Keep Blender's index order after reflecting Y. UE's mesh-description
			// normal is Cross(P2-P0, P1-P0), already the reverse of Blender's cross.
			// Swapping indices as well would turn closed meshes inside-out.
			const int32 SourceIndices[] = {Triangle.X, Triangle.Y, Triangle.Z};
			TArray<FVertexInstanceID, TFixedAllocator<3>> Instances;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 SourceIndex = SourceIndices[Corner];
				const FVertexInstanceID Instance =
					Description.CreateVertexInstance(VertexIds[SourceIndex]);
				Normals[Instance] = FVector3f(0, 0, 1);
				Tangents[Instance] = FVector3f(1, 0, 0);
				BinormalSigns[Instance] = 1.0f;
				Colors[Instance] = Payload.Colors[SourceIndex];
				if (bPreserveLinearShaderColors)
				{
					// MeshBuilder encodes these attributes to sRGB bytes, but VertexColor
					// reads raw UNORM channels. Cancel that transfer for linear authored art.
					const FColor ShaderBytes = FLinearColor(Payload.Colors[SourceIndex]).ToFColor(false);
					Colors[Instance] = FVector4f(FLinearColor::FromSRGBColor(ShaderBytes));
				}
				Uvs.Set(Instance, 0, Payload.Uvs[SourceIndex]);
				Instances.Add(Instance);
			}
			Description.CreateTriangle(Group, Instances);
		}

		FStaticMeshOperations::ComputeTriangleTangentsAndNormals(Description);
		FStaticMeshOperations::ComputeTangentsAndNormals(
			Description, EComputeNTBsFlags::Normals | EComputeNTBsFlags::Tangents |
				EComputeNTBsFlags::UseMikkTSpace | EComputeNTBsFlags::IgnoreDegenerateTriangles);
		Mesh->GetStaticMaterials().Reset();
		// The full build measures the slot's texture-streaming density from these UVs.
		Mesh->GetStaticMaterials().Add(FStaticMaterial(Material, TEXT("foliage")));
		UStaticMesh::FBuildMeshDescriptionsParams Params;
		Params.bMarkPackageDirty = true;
		Params.bBuildSimpleCollision = false;
		Params.bCommitMeshDescription = true;
		Params.bFastBuild = false;
		Params.bAllowCpuAccess = false;
		const TArray<const FMeshDescription*> Descriptions = {&Description};
		if (!Mesh->BuildFromMeshDescriptions(Descriptions, Params)) { return nullptr; }
		const FString AssetId(ExpectedAssetId);
		// About 300-triangle stands reach the reducer's 64-triangle floor at LOD2; a fourth model
		// would duplicate it.
		const bool bThreeLods = AssetId == TEXT("forest-short-grass") ||
			AssetId == TEXT("forest-spreading-grass") || AssetId == TEXT("forest-bent-grass");
		// #3839: spreading, bent and dense grass, creeping weed and white flowers were the
		// single-LOD ground cover still drawing full detail out to the tier's fade distance.
		if (bThreeLods || AssetId == TEXT("holtburg-fine-grass") ||
			AssetId.StartsWith(TEXT("holtburg-lawn-clump-")) ||
			AssetId == TEXT("holtburg-dry-grass") ||
			AssetId == TEXT("forest-micro-composite") ||
			AssetId == TEXT("forest-micro-composite-b") ||
			AssetId == TEXT("forest-dense-grass") ||
			AssetId == TEXT("holtburg-creeping-weed") ||
			AssetId == TEXT("holtburg-white-flowers"))
		{
			// Keep the promoted close-view mesh intact. Dense ground-cover placements
			// otherwise submit every blade and leaf at full detail hundreds of metres away.
			// Always derive reductions from LOD 0, including on reimport.
			constexpr float Fractions[] = {1.0f, 0.5f, 0.2f, 0.08f};
			constexpr float Screens[] = {1.0f, 0.06f, 0.025f, 0.012f};
			const int32 NumberOfModels = bThreeLods ? 3 : UE_ARRAY_COUNT(Fractions);
			Mesh->SetNumSourceModels(NumberOfModels);
			Mesh->SetAutoComputeLODScreenSize(false);
			for (int32 Lod = 0; Lod < NumberOfModels; ++Lod)
			{
				FStaticMeshSourceModel& Model = Mesh->GetSourceModel(Lod);
				Model.BuildSettings = Mesh->GetSourceModel(0).BuildSettings;
				Model.ReductionSettings.BaseLODModel = 0;
				Model.ReductionSettings.PercentTriangles = Fractions[Lod];
				Model.ScreenSize = Screens[Lod];
			}
		}
		Mesh->PostEditChange();
		if (bCreated) { FAssetRegistryModule::AssetCreated(Mesh); }
		return SaveAsset(*Package, *Mesh) ? Mesh : nullptr;
	}
}
