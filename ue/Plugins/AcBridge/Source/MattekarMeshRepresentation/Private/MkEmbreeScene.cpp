// Runtime distance-field prototype (issue #1009).
//
// Vendored + un-gated from engine/Engine/Source/Developer/MeshUtilities/Private/
// MeshRepresentationCommon.cpp. Namespaced (MattekarMeshRep) and static-scoped so it cannot
// collide with the stock editor MeshUtilities module. USE_EMBREE is always 1 here (the Embree
// third-party dependency defines it on Win64), so the editor-only #if USE_EMBREE guards that
// wrapped this code are dropped. Nanite Parts/Nodes handling and the cook-memory estimators are
// removed; the runtime corpus feeds a single FSourceMeshDataForDerivedDataTask.

#include "MkEmbreeScene.h"

#include "HAL/PlatformMemory.h"
#include "HAL/LowLevelMemTracker.h"
#include "MaterialShared.h" // IsTranslucentBlendMode
#include "StaticMeshResources.h"

DEFINE_LOG_CATEGORY(LogMattekarMeshRep);

namespace MattekarMeshRep
{

static FVector3f UniformSampleHemisphere(FVector2D Uniforms)
{
	Uniforms = Uniforms * 2.0f - 1.0f;

	if (Uniforms == FVector2D::ZeroVector)
	{
		return FVector3f::ZeroVector;
	}

	float R;
	float Theta;

	if (FMath::Abs(Uniforms.X) > FMath::Abs(Uniforms.Y))
	{
		R = Uniforms.X;
		Theta = (float)PI / 4 * (Uniforms.Y / Uniforms.X);
	}
	else
	{
		R = Uniforms.Y;
		Theta = (float)PI / 2 - (float)PI / 4 * (Uniforms.X / Uniforms.Y);
	}

	const float U = R * FMath::Cos(Theta);
	const float V = R * FMath::Sin(Theta);
	const float R2 = R * R;

	return FVector3f(U * FMath::Sqrt(2 - R2), V * FMath::Sqrt(2 - R2), 1.0f - R2);
}

void GenerateStratifiedUniformHemisphereSamples(int32 NumSamples, FRandomStream& RandomStream, TArray<FVector3f>& Samples)
{
	const int32 NumSamplesDim = FMath::TruncToInt(FMath::Sqrt((float)NumSamples));

	Samples.Empty(NumSamplesDim * NumSamplesDim);

	for (int32 IndexX = 0; IndexX < NumSamplesDim; IndexX++)
	{
		for (int32 IndexY = 0; IndexY < NumSamplesDim; IndexY++)
		{
			const float U1 = RandomStream.GetFraction();
			const float U2 = RandomStream.GetFraction();

			const float Fraction1 = (IndexX + U1) / (float)NumSamplesDim;
			const float Fraction2 = (IndexY + U2) / (float)NumSamplesDim;

			FVector3f Tmp = UniformSampleHemisphere(FVector2D(Fraction1, Fraction2));

			Samples.Add(FVector3f(Tmp));
		}
	}
}

static void EmbreeFilterFunc(const struct RTCFilterFunctionNArguments* args)
{
	const FEmbreeGeometryAsset* GeometryAsset = (const FEmbreeGeometryAsset*)args->geometryUserPtr;
	FEmbreeTriangleDesc Desc = GeometryAsset->TriangleDescs[RTCHitN_primID(args->hit, 1, 0)];

#if USE_EMBREE_MAJOR_VERSION >= 4
	FEmbreeRayQueryContext& EmbreeContext = *static_cast<FEmbreeRayQueryContext*>(args->context);
#else
	FEmbreeIntersectionContext& EmbreeContext = *static_cast<FEmbreeIntersectionContext*>(args->context);
#endif
	EmbreeContext.ElementIndex = Desc.ElementIndex;

	const RTCHit& EmbreeHit = *(RTCHit*)args->hit;
	if (EmbreeContext.SkipPrimId != RTC_INVALID_GEOMETRY_ID && EmbreeContext.SkipPrimId == EmbreeHit.primID)
	{
		args->valid[0] = 0;
	}
}

static void EmbreeErrorFunc(void* /*userPtr*/, RTCError code, const char* str)
{
	FString ErrorString;
	TArray<TCHAR, FString::AllocatorType>& ErrorStringArray = ErrorString.GetCharArray();
	ErrorStringArray.Empty();

	int32 StrLen = FCStringAnsi::Strlen(str);
	int32 Length = FUTF8ToTCHAR_Convert::ConvertedLength(str, StrLen);
	ErrorStringArray.AddUninitialized(Length + 1);
	FUTF8ToTCHAR_Convert::Convert(ErrorStringArray.GetData(), ErrorStringArray.Num(), reinterpret_cast<const ANSICHAR*>(str), StrLen);
	ErrorStringArray[Length] = TEXT('\0');

	UE_LOG(LogMattekarMeshRep, Error, TEXT("Embree error: %s Code=%u"), *ErrorString, (uint32)code);
}

LLM_DEFINE_TAG(MattekarEmbree);

static bool EmbreeMemoryMonitor(void* /*userPtr*/, ssize_t bytes, bool /*post*/)
{
	LLM_SCOPE_BYTAG(MattekarEmbree);
	LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelChangeInMemoryUse(ELLMTracker::Default, static_cast<int64>(bytes)));
	return true;
}

void SetupEmbreeScene(FString MeshName, bool bGenerateAsIfTwoSided, FEmbreeScene& OutEmbreeScene)
{
	OutEmbreeScene.MeshName = MeshName;
	OutEmbreeScene.bGenerateAsIfTwoSided = bGenerateAsIfTwoSided;

	OutEmbreeScene.Device = rtcNewDevice(nullptr);
	rtcSetDeviceErrorFunction(OutEmbreeScene.Device, EmbreeErrorFunc, nullptr);
	LLM_IF_ENABLED(rtcSetDeviceMemoryMonitorFunction(OutEmbreeScene.Device, EmbreeMemoryMonitor, &OutEmbreeScene));

	RTCError ReturnErrorNewDevice = rtcGetDeviceError(OutEmbreeScene.Device);
	if (ReturnErrorNewDevice == RTC_ERROR_OUT_OF_MEMORY)
	{
		UE_LOG(LogMattekarMeshRep, Warning, TEXT("Failed to create Embree device for %s (OUT_OF_MEMORY)."), *MeshName);
		FPlatformMemory::OnOutOfMemory(0, 16);
	}
	if (ReturnErrorNewDevice != RTC_ERROR_NONE)
	{
		UE_LOG(LogMattekarMeshRep, Warning, TEXT("Failed to create Embree device for %s. Code: %d"), *MeshName, (int32)ReturnErrorNewDevice);
		return;
	}

	OutEmbreeScene.Scene = rtcNewScene(OutEmbreeScene.Device);
	rtcSetSceneFlags(OutEmbreeScene.Scene, RTC_SCENE_FLAG_NONE);

	RTCError ReturnErrorNewScene = rtcGetDeviceError(OutEmbreeScene.Device);
	if (ReturnErrorNewScene == RTC_ERROR_OUT_OF_MEMORY)
	{
		UE_LOG(LogMattekarMeshRep, Warning, TEXT("Failed to create Embree scene for %s (OUT_OF_MEMORY)."), *MeshName);
		FPlatformMemory::OnOutOfMemory(0, 16);
	}
	if (ReturnErrorNewScene != RTC_ERROR_NONE)
	{
		UE_LOG(LogMattekarMeshRep, Warning, TEXT("Failed to create Embree scene for %s. Code: %d"), *MeshName, (int32)ReturnErrorNewScene);
		rtcReleaseDevice(OutEmbreeScene.Device);
		return;
	}
}

void DeleteEmbreeScene(FEmbreeScene& EmbreeScene)
{
	for (FEmbreeGeometryAsset& Asset : EmbreeScene.GeometryAssets)
	{
		if (Asset.Scene != nullptr)
		{
			rtcReleaseScene(Asset.Scene);
		}
	}

	if (EmbreeScene.Scene != nullptr)
	{
		rtcReleaseScene(EmbreeScene.Scene);
	}
	if (EmbreeScene.Device != nullptr)
	{
		rtcReleaseDevice(EmbreeScene.Device);
	}

	EmbreeScene = FEmbreeScene();
}

bool AddMeshDataToEmbreeScene(FEmbreeScene& EmbreeScene, const FMeshDataForDerivedDataTask& MeshData, bool bIncludeTranslucentTriangles)
{
	if ((MeshData.SourceMeshData == nullptr || !MeshData.SourceMeshData->IsValid()) && MeshData.LODModel == nullptr)
	{
		UE_LOG(LogMattekarMeshRep, Warning, TEXT("Provided MeshData for %s doesn't contain any data."), *EmbreeScene.MeshName);
		return false;
	}

	const FEmbreeGeometryAsset* GeometryAsset = EmbreeScene.AddGeometryAsset(MeshData.SourceMeshData, MeshData.LODModel, MeshData.SectionData, bIncludeTranslucentTriangles, false);
	if (GeometryAsset == nullptr)
	{
		return false;
	}

	EmbreeScene.AddGeometry(GeometryAsset);
	return true;
}

const FEmbreeGeometryAsset* FEmbreeScene::AddGeometryAsset(
	const FSourceMeshDataForDerivedDataTask* SourceMeshData,
	const FStaticMeshLODResources* LODModel,
	TConstArrayView<FSignedDistanceFieldBuildSectionData> SectionData,
	bool bIncludeTranslucentTriangles,
	bool bInstantiable)
{
	check((SourceMeshData != nullptr && SourceMeshData->IsValid()) || (LODModel != nullptr));

	const uint32 NumVertices = (SourceMeshData && SourceMeshData->IsValid()) ? SourceMeshData->GetNumVertices() : LODModel->VertexBuffers.PositionVertexBuffer.GetNumVertices();
	const uint32 NumIndices = (SourceMeshData && SourceMeshData->IsValid()) ? SourceMeshData->GetNumIndices() : LODModel->IndexBuffer.GetNumIndices();
	const int32 NumTriangles = NumIndices / 3;

	const FStaticMeshSectionArray& Sections = (SourceMeshData && SourceMeshData->IsValid()) ? SourceMeshData->Sections : LODModel->Sections;

	TArray<int32> FilteredTriangles;
	FilteredTriangles.Empty(NumTriangles);

	for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
	{
		FVector3f V0, V1, V2;

		if (SourceMeshData && SourceMeshData->IsValid())
		{
			const uint32 I0 = SourceMeshData->TriangleIndices[TriangleIndex * 3 + 0];
			const uint32 I1 = SourceMeshData->TriangleIndices[TriangleIndex * 3 + 1];
			const uint32 I2 = SourceMeshData->TriangleIndices[TriangleIndex * 3 + 2];

			V0 = SourceMeshData->VertexPositions[I0];
			V1 = SourceMeshData->VertexPositions[I1];
			V2 = SourceMeshData->VertexPositions[I2];
		}
		else
		{
			const FIndexArrayView Indices = LODModel->IndexBuffer.GetArrayView();
			const uint32 I0 = Indices[TriangleIndex * 3 + 0];
			const uint32 I1 = Indices[TriangleIndex * 3 + 1];
			const uint32 I2 = Indices[TriangleIndex * 3 + 2];

			V0 = LODModel->VertexBuffers.PositionVertexBuffer.VertexPosition(I0);
			V1 = LODModel->VertexBuffers.PositionVertexBuffer.VertexPosition(I1);
			V2 = LODModel->VertexBuffers.PositionVertexBuffer.VertexPosition(I2);
		}

		const FVector3f TriangleNormal = ((V1 - V2) ^ (V0 - V2));
		const bool bDegenerateTriangle = TriangleNormal.SizeSquared() < SMALL_NUMBER;
		if (!bDegenerateTriangle)
		{
			bool bIncludeTriangle = false;

			for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); SectionIndex++)
			{
				const FStaticMeshSection& Section = Sections[SectionIndex];

				if ((uint32)(TriangleIndex * 3) >= Section.FirstIndex && (uint32)(TriangleIndex * 3) < Section.FirstIndex + Section.NumTriangles * 3)
				{
					if (SectionData.IsValidIndex(SectionIndex))
					{
						const bool bIsOpaqueOrMasked = !IsTranslucentBlendMode(SectionData[SectionIndex].BlendMode);
						bIncludeTriangle = (bIsOpaqueOrMasked || bIncludeTranslucentTriangles) && SectionData[SectionIndex].bAffectDistanceFieldLighting;
					}

					break;
				}
			}

			if (bIncludeTriangle)
			{
				FilteredTriangles.Add(TriangleIndex);
			}
		}
	}

	FEmbreeGeometryAsset& GeometryAsset = *new FEmbreeGeometryAsset;

	const int32 NumBufferVerts = 1; // embree reads and discards 4 bytes off the end of the vertex array
	GeometryAsset.VertexArray.Empty(NumVertices + NumBufferVerts);
	GeometryAsset.VertexArray.AddUninitialized(NumVertices + NumBufferVerts);

	const int32 NumFilteredIndices = FilteredTriangles.Num() * 3;
	GeometryAsset.IndexArray.Empty(NumFilteredIndices);
	GeometryAsset.IndexArray.AddUninitialized(NumFilteredIndices);

	GeometryAsset.TriangleDescs.Empty(FilteredTriangles.Num());

	FVector3f* EmbreeVertices = GeometryAsset.VertexArray.GetData();
	uint32* EmbreeIndices = GeometryAsset.IndexArray.GetData();

	for (int32 FilteredTriangleIndex = 0; FilteredTriangleIndex < FilteredTriangles.Num(); FilteredTriangleIndex++)
	{
		uint32 I0, I1, I2;
		FVector3f V0, V1, V2;

		const int32 TriangleIndex = FilteredTriangles[FilteredTriangleIndex];
		if (SourceMeshData && SourceMeshData->IsValid())
		{
			I0 = SourceMeshData->TriangleIndices[TriangleIndex * 3 + 0];
			I1 = SourceMeshData->TriangleIndices[TriangleIndex * 3 + 1];
			I2 = SourceMeshData->TriangleIndices[TriangleIndex * 3 + 2];

			V0 = SourceMeshData->VertexPositions[I0];
			V1 = SourceMeshData->VertexPositions[I1];
			V2 = SourceMeshData->VertexPositions[I2];
		}
		else
		{
			const FIndexArrayView Indices = LODModel->IndexBuffer.GetArrayView();
			I0 = Indices[TriangleIndex * 3 + 0];
			I1 = Indices[TriangleIndex * 3 + 1];
			I2 = Indices[TriangleIndex * 3 + 2];

			V0 = LODModel->VertexBuffers.PositionVertexBuffer.VertexPosition(I0);
			V1 = LODModel->VertexBuffers.PositionVertexBuffer.VertexPosition(I1);
			V2 = LODModel->VertexBuffers.PositionVertexBuffer.VertexPosition(I2);
		}

		bool bTriangleIsTwoSided = false;

		for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); SectionIndex++)
		{
			const FStaticMeshSection& Section = Sections[SectionIndex];

			if ((uint32)(TriangleIndex * 3) >= Section.FirstIndex && (uint32)(TriangleIndex * 3) < Section.FirstIndex + Section.NumTriangles * 3)
			{
				if (SectionData.IsValidIndex(SectionIndex))
				{
					bTriangleIsTwoSided = SectionData[SectionIndex].bTwoSided;
				}

				break;
			}
		}

		EmbreeIndices[FilteredTriangleIndex * 3 + 0] = I0;
		EmbreeIndices[FilteredTriangleIndex * 3 + 1] = I1;
		EmbreeIndices[FilteredTriangleIndex * 3 + 2] = I2;

		EmbreeVertices[I0] = V0;
		EmbreeVertices[I1] = V1;
		EmbreeVertices[I2] = V2;

		FEmbreeTriangleDesc Desc;
		Desc.ElementIndex = bGenerateAsIfTwoSided || bTriangleIsTwoSided ? 1 : 0;
		GeometryAsset.TriangleDescs.Add(Desc);
	}

	GeometryAsset.NumVertices = NumVertices;
	GeometryAsset.NumTriangles = FilteredTriangles.Num();

	GeometryAsset.SectionNumTriangles = 0;
	GeometryAsset.SectionNumTwoSidedTriangles = 0;

	for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); SectionIndex++)
	{
		const FStaticMeshSection& Section = Sections[SectionIndex];

		if (SectionData.IsValidIndex(SectionIndex))
		{
			GeometryAsset.SectionNumTriangles += Section.NumTriangles;

			if (SectionData[SectionIndex].bTwoSided)
			{
				GeometryAsset.SectionNumTwoSidedTriangles += Section.NumTriangles;
			}
		}
	}

	if (bInstantiable)
	{
		RTCGeometry ImplGeometry = rtcNewGeometry(Device, RTC_GEOMETRY_TYPE_TRIANGLE);

		rtcSetSharedGeometryBuffer(ImplGeometry, RTC_BUFFER_TYPE_VERTEX, 0, RTC_FORMAT_FLOAT3, EmbreeVertices, 0, sizeof(FVector3f), GeometryAsset.NumVertices);
		rtcSetSharedGeometryBuffer(ImplGeometry, RTC_BUFFER_TYPE_INDEX, 0, RTC_FORMAT_UINT3, EmbreeIndices, 0, sizeof(uint32) * 3, GeometryAsset.NumTriangles);

		rtcSetGeometryUserData(ImplGeometry, &GeometryAsset);
		rtcSetGeometryIntersectFilterFunction(ImplGeometry, EmbreeFilterFunc);

		rtcCommitGeometry(ImplGeometry);

		GeometryAsset.Scene = rtcNewScene(Device);
		rtcAttachGeometry(GeometryAsset.Scene, ImplGeometry);
		rtcReleaseGeometry(ImplGeometry);
		rtcCommitScene(GeometryAsset.Scene);

		RTCError ReturnError = rtcGetDeviceError(Device);
		if (ReturnError != RTC_ERROR_NONE)
		{
			UE_LOG(LogMattekarMeshRep, Warning, TEXT("Failed to create instantiable Embree geometry for %s. Code: %d"), *MeshName, (int32)ReturnError);
			return nullptr;
		}
	}

	GeometryAssets.Add(&GeometryAsset);
	return &GeometryAsset;
}

const FEmbreeGeometry* FEmbreeScene::AddGeometry(const FEmbreeGeometryAsset* GeometryAsset)
{
	const FVector3f* VerticesData = GeometryAsset->VertexArray.GetData();
	const uint32* IndicesData = GeometryAsset->IndexArray.GetData();

	RTCGeometry ImplGeometry = rtcNewGeometry(Device, RTC_GEOMETRY_TYPE_TRIANGLE);

	rtcSetSharedGeometryBuffer(ImplGeometry, RTC_BUFFER_TYPE_VERTEX, 0, RTC_FORMAT_FLOAT3, VerticesData, 0, sizeof(FVector3f), GeometryAsset->NumVertices);
	rtcSetSharedGeometryBuffer(ImplGeometry, RTC_BUFFER_TYPE_INDEX, 0, RTC_FORMAT_UINT3, IndicesData, 0, sizeof(uint32) * 3, GeometryAsset->NumTriangles);

	rtcSetGeometryUserData(ImplGeometry, (void*)GeometryAsset);
	rtcSetGeometryIntersectFilterFunction(ImplGeometry, EmbreeFilterFunc);

	rtcCommitGeometry(ImplGeometry);

	uint32 GeometryId = rtcAttachGeometry(Scene, ImplGeometry);
	rtcReleaseGeometry(ImplGeometry);

	RTCError ReturnError = rtcGetDeviceError(Device);
	if (ReturnError != RTC_ERROR_NONE)
	{
		UE_LOG(LogMattekarMeshRep, Warning, TEXT("Failed to add geometry to Embree scene for %s. Code: %d"), *MeshName, (int32)ReturnError);
		return nullptr;
	}

	FEmbreeGeometry& Geometry = *new FEmbreeGeometry;
	Geometry.Asset = GeometryAsset;
	Geometry.GeometryId = GeometryId;

	Geometries.Add(&Geometry);
	return &Geometry;
}

void FEmbreeScene::Commit()
{
	NumTrianglesTotal = 0;

	uint32 SectionNumTwoSidedTriangles = 0;
	uint32 SectionNumTriangles = 0;

	for (FEmbreeGeometry& Geometry : Geometries)
	{
		NumTrianglesTotal += Geometry.Asset->NumTriangles;
		SectionNumTwoSidedTriangles += Geometry.Asset->SectionNumTwoSidedTriangles;
		SectionNumTriangles += Geometry.Asset->SectionNumTriangles;
	}

	bMostlyTwoSided = SectionNumTwoSidedTriangles * 4 >= SectionNumTriangles || bGenerateAsIfTwoSided;

	rtcCommitScene(Scene);

	RTCError ReturnError = rtcGetDeviceError(Device);
	if (ReturnError != RTC_ERROR_NONE)
	{
		UE_LOG(LogMattekarMeshRep, Warning, TEXT("Failed to commit Embree scene for %s. Code: %d"), *MeshName, (int32)ReturnError);
		return;
	}
}

} // namespace MattekarMeshRep
