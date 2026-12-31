// Runtime-content proof harness: the RunAcRuntime*Proof entry points declared in the public
// AcRuntimeContentArchiveProof.h. Each opens a fixture archive, reads/decodes a record kind through
// the FAcRuntimeContentArchive object API, realizes it into transient UE objects, and reports a
// human-readable pass/fail in OutResult. Dev-only (WITH_DEV_AUTOMATION_TESTS); the AcBridgeEditor
// proof commandlet is the caller. Pure code motion split out of AcRuntimeContentArchive.cpp -- the
// archive-format primitives stay with the archive; behavior is unchanged.

#include "AcRuntimeContentArchiveProof.h"

#include "AcRuntimeContentArchive.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeTexture.h"
#include "AcRuntimeStaticMesh.h"
#include "AcRuntimeRigidAnimation.h"
#include "AcRuntimeSound.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshResources.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Local to this proof TU: archive.cpp has its own anonymous-namespace ReadLittle32, and the two
	// would collide when the module's unity build batches these files together, so name it distinctly.
	uint32 ProofReadLittle32(const uint8* Data)
	{
		return static_cast<uint32>(Data[0]) |
			(static_cast<uint32>(Data[1]) << 8) |
			(static_cast<uint32>(Data[2]) << 16) |
			(static_cast<uint32>(Data[3]) << 24);
	}
}

bool RunAcRuntimeContentArchiveProof(FString& OutResult)
{
	const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("runtime_content"),
		TEXT("fixtures"), TEXT("synthetic.accontent")));
	FString Error;
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive =
		FAcRuntimeContentArchive::Load(Fixture, Error);
	if (!Archive || Archive->GetRecordCount() != 5)
	{
		OutResult = FString::Printf(TEXT("FAIL load=%s"), *Error);
		return false;
	}
	TArray<uint8> Texture;
	FAcRuntimeTextureData TextureData;
	if (!Archive->Read(EAcRuntimeContentKind::Texture2D, 0x06000001, 0, Texture, Error) ||
		!FAcRuntimeTexture::Decode(Texture, TextureData, Error) ||
		TextureData.Width != 2 || TextureData.Height != 2 || TextureData.Mips.Num() != 1 ||
		TextureData.Mips[0].Bytes.Num() != 16)
	{
		OutResult = FString::Printf(TEXT("FAIL texture=%s bytes=%d"), *Error, Texture.Num());
		return false;
	}
	TArray<uint8> InvertedPaletteTexture;
	if (!Archive->Read(
			EAcRuntimeContentKind::Texture2D, 0x06000001, 0x84000003,
			InvertedPaletteTexture, Error) || InvertedPaletteTexture != Texture)
	{
		OutResult = FString::Printf(TEXT("FAIL high-variant=%s"), *Error);
		return false;
	}
	TArray<uint8> Mesh;
	FAcRuntimeStaticMeshData MeshData;
	if (!Archive->Read(EAcRuntimeContentKind::StaticMesh, 0x01000002, 7, Mesh, Error) ||
		!FAcRuntimeStaticMesh::Decode(Mesh, MeshData, Error) || MeshData.Vertices.Num() != 3 ||
		MeshData.Indices.Num() != 3 || MeshData.Sections.Num() != 1)
	{
		OutResult = FString::Printf(TEXT("FAIL mesh=%s bytes=%d"), *Error, Mesh.Num());
		return false;
	}
	TArray<uint8> Unsupported;
	if (!Archive->Read(
			EAcRuntimeContentKind::Unsupported, 0x01001646, 0, Unsupported, Error) ||
		Unsupported.Num() != 32 || FMemory::Memcmp(Unsupported.GetData(), "ACUR", 4) != 0 ||
		ProofReadLittle32(Unsupported.GetData() + 12) !=
			static_cast<uint32>(EAcRuntimeContentKind::StaticMesh) ||
		ProofReadLittle32(Unsupported.GetData() + 16) != 1)
	{
		OutResult = FString::Printf(TEXT("FAIL unsupported=%s bytes=%d"), *Error, Unsupported.Num());
		return false;
	}
	TArray<uint8> Corrupt;
	if (!FFileHelper::LoadFileToArray(Corrupt, *Fixture) || Corrupt.IsEmpty())
	{
		OutResult = TEXT("FAIL fixture-read");
		return false;
	}
	Corrupt.Last() ^= 1;
	const FString TempDir = FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("RuntimeContentArchiveProof"));
	IFileManager::Get().MakeDirectory(*TempDir, true);
	const FString CorruptPath = FPaths::Combine(TempDir, TEXT("corrupt.accontent"));
	if (!FFileHelper::SaveArrayToFile(Corrupt, *CorruptPath))
	{
		OutResult = TEXT("FAIL corrupt-write");
		return false;
	}
	// Load reads only the header and index, so the flipped byte surfaces when its record (the last,
	// Unsupported one) is read.
	Error.Reset();
	bool bRejected = false;
	{
		TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> CorruptArchive =
			FAcRuntimeContentArchive::Load(CorruptPath, Error);
		TArray<uint8> CorruptPayload;
		bRejected = CorruptArchive && !CorruptArchive->Read(
				EAcRuntimeContentKind::Unsupported, 0x01001646, 0, CorruptPayload, Error) &&
			Error.Contains(TEXT("SHA-256"));
	}
	IFileManager::Get().Delete(*CorruptPath, false, true, true);
	if (!bRejected)
	{
		OutResult = FString::Printf(TEXT("FAIL corrupt-accepted=%s"), *Error);
		return false;
	}
	OutResult = FString::Printf(TEXT("PASS records=5 high_variant=read unsupported=read texture_bytes=%d mesh_bytes=%d corrupt=rejected"),
		Texture.Num(), Mesh.Num());
	return true;
}

bool RunAcRuntimeTextureProof(
	const FString& ArchivePath, uint32 SourceId, FString& OutResult,
	UWorld* World, const FString* ReferenceBgraPath)
{
	const double StartSeconds = FPlatformTime::Seconds();
	FString Error;
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive =
		FAcRuntimeContentArchive::Load(ArchivePath, Error);
	const double MountedSeconds = FPlatformTime::Seconds();
	if (!Archive)
	{
		OutResult = FString::Printf(TEXT("FAIL load=%s"), *Error);
		return false;
	}
	TArray<uint8> Payload;
	if (!Archive->Read(EAcRuntimeContentKind::Texture2D, SourceId, 0, Payload, Error))
	{
		OutResult = FString::Printf(TEXT("FAIL read=%s"), *Error);
		return false;
	}
	const double ReadSeconds = FPlatformTime::Seconds();
	FAcRuntimeTextureData Data;
	if (!FAcRuntimeTexture::Decode(Payload, Data, Error))
	{
		OutResult = FString::Printf(TEXT("FAIL decode=%s"), *Error);
		return false;
	}
	UTexture2D* Texture = FAcRuntimeTexture::CreateTransient(Data, Error);
	if (Texture == nullptr || Texture->GetSizeX() != Data.Width ||
		Texture->GetSizeY() != Data.Height)
	{
		OutResult = FString::Printf(TEXT("FAIL create=%s"), *Error);
		return false;
	}
	TStrongObjectPtr<UTexture2D> TextureOwner(Texture);
	UMaterialInterface* Master = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentSurface.M_RuntimeContentSurface"));
	UMaterialInstanceDynamic* Material = Master == nullptr
		? nullptr
		: UMaterialInstanceDynamic::Create(Master, GetTransientPackage());
	if (Material == nullptr)
	{
		OutResult = TEXT("FAIL cooked runtime-content master is unavailable");
		return false;
	}
	TStrongObjectPtr<UMaterialInstanceDynamic> MaterialOwner(Material);
	Material->SetTextureParameterValue(TEXT("BaseColor"), Texture);
	Material->SetScalarParameterValue(TEXT("VFlip"), 1.0f);
	TStrongObjectPtr<UTexture2D> ReferenceTextureOwner;
	TStrongObjectPtr<UMaterialInstanceDynamic> ReferenceMaterialOwner;
	TStrongObjectPtr<UTexture2D> VisualActxTextureOwner;
	TStrongObjectPtr<UMaterialInstanceDynamic> VisualActxMaterialOwner;
	TStrongObjectPtr<UStaticMesh> PlaneMeshOwner;
	TStrongObjectPtr<AActor> PairActorOwner;
	int32 VisualComponents = 0;
	if (World != nullptr && ReferenceBgraPath != nullptr)
	{
		TArray<uint8> ReferenceBytes;
		const int64 ExpectedReferenceBytes =
			static_cast<int64>(Data.Width) * static_cast<int64>(Data.Height) * 4;
		if (!FFileHelper::LoadFileToArray(ReferenceBytes, **ReferenceBgraPath) ||
			ReferenceBytes.Num() != ExpectedReferenceBytes)
		{
			OutResult = TEXT("FAIL reference BGRA8 extent is invalid");
			return false;
		}
		FAcRuntimeTextureData ReferenceData;
		ReferenceData.Width = Data.Width;
		ReferenceData.Height = Data.Height;
		ReferenceData.bSrgb = Data.bSrgb;
		FAcRuntimeTextureMipData& ReferenceMip = ReferenceData.Mips.AddDefaulted_GetRef();
		ReferenceMip.Width = Data.Width;
		ReferenceMip.Height = Data.Height;
		ReferenceMip.Bytes = MoveTemp(ReferenceBytes);
		UTexture2D* ReferenceTexture = FAcRuntimeTexture::CreateTransient(ReferenceData, Error);
		UMaterialInstanceDynamic* ReferenceMaterial = ReferenceTexture == nullptr
			? nullptr : UMaterialInstanceDynamic::Create(Master, GetTransientPackage());
		if (ReferenceMaterial == nullptr)
		{
			OutResult = FString::Printf(TEXT("FAIL reference texture=%s"), *Error);
			return false;
		}
		ReferenceTextureOwner.Reset(ReferenceTexture);
		ReferenceMaterialOwner.Reset(ReferenceMaterial);
		ReferenceMaterial->SetTextureParameterValue(TEXT("BaseColor"), ReferenceTexture);
		ReferenceMaterial->SetScalarParameterValue(TEXT("VFlip"), 1.0f);
		FAcRuntimeTextureData VisualActxData = Data;
		VisualActxData.Mips.SetNum(1, EAllowShrinking::Yes);
		UTexture2D* VisualActxTexture = FAcRuntimeTexture::CreateTransient(VisualActxData, Error);
		UMaterialInstanceDynamic* VisualActxMaterial = VisualActxTexture == nullptr
			? nullptr : UMaterialInstanceDynamic::Create(Master, GetTransientPackage());
		if (VisualActxMaterial == nullptr)
		{
			OutResult = FString::Printf(TEXT("FAIL visual ACTX texture=%s"), *Error);
			return false;
		}
		VisualActxTextureOwner.Reset(VisualActxTexture);
		VisualActxMaterialOwner.Reset(VisualActxMaterial);
		VisualActxMaterial->SetTextureParameterValue(TEXT("BaseColor"), VisualActxTexture);
		VisualActxMaterial->SetScalarParameterValue(TEXT("VFlip"), 1.0f);

		FAcRuntimeStaticMeshData PlaneData;
		PlaneData.Sections.Add({0, 0, 6});
		PlaneData.Vertices = {
			{{0.0f, -90.0f, -90.0f}, {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f}},
			{{0.0f, -90.0f,  90.0f}, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}},
			{{0.0f,  90.0f,  90.0f}, {-1.0f, 0.0f, 0.0f}, {1.0f, 0.0f}},
			{{0.0f,  90.0f, -90.0f}, {-1.0f, 0.0f, 0.0f}, {1.0f, 1.0f}},
		};
		PlaneData.Indices = {0, 1, 2, 0, 2, 3};
		UStaticMesh* PlaneMesh = FAcRuntimeStaticMesh::CreateTransient(
			World, PlaneData, Master, Error);
		AActor* PairActor = PlaneMesh == nullptr ? nullptr : World->SpawnActor<AActor>();
		if (PairActor == nullptr)
		{
			OutResult = FString::Printf(TEXT("FAIL visual pair=%s"), *Error);
			return false;
		}
		PlaneMeshOwner.Reset(PlaneMesh);
		PairActorOwner.Reset(PairActor);
		PairActor->SetFlags(RF_Transient);
		PairActor->Tags.Add(TEXT("AcRuntimeContentProof"));
		USceneComponent* RootComponent = NewObject<USceneComponent>(
			PairActor, NAME_None, RF_Transient);
		PairActor->SetRootComponent(RootComponent);
		PairActor->AddInstanceComponent(RootComponent);
		RootComponent->RegisterComponentWithWorld(World);
		for (int32 Side = 0; Side < 2; ++Side)
		{
			UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(
				PairActor, NAME_None, RF_Transient);
			Component->SetupAttachment(RootComponent);
			Component->SetRelativeLocation(FVector(0.0, Side == 0 ? -100.0 : 100.0, 0.0));
			Component->SetStaticMesh(PlaneMesh);
			Component->SetMaterial(0, Side == 0 ? ReferenceMaterial : VisualActxMaterial);
			PairActor->AddInstanceComponent(Component);
			Component->RegisterComponentWithWorld(World);
			VisualComponents += Component->IsRegistered() ? 1 : 0;
		}
		const FVector CameraLocation(-450.0, 0.0, 0.0);
		ACameraActor* Camera = World->SpawnActor<ACameraActor>(
			CameraLocation, (FVector::ZeroVector - CameraLocation).Rotation());
		APlayerController* Controller = World->GetFirstPlayerController();
		if (Camera == nullptr || Controller == nullptr)
		{
			OutResult = TEXT("FAIL visual proof camera or player controller is unavailable");
			return false;
		}
		else
		{
			Camera->SetFlags(RF_Transient);
			Camera->Tags.Add(TEXT("AcRuntimeContentCamera"));
			UCameraComponent* CameraComponent = Camera->GetCameraComponent();
			FPostProcessSettings& PostProcess = CameraComponent->PostProcessSettings;
			CameraComponent->PostProcessBlendWeight = 1.0f;
			PostProcess.bOverride_AutoExposureMethod = true;
			PostProcess.AutoExposureMethod = AEM_Manual;
			PostProcess.bOverride_AutoExposureBias = true;
			// Match Mattekar's calibrated product camera instead of adapting exposure
			// independently for this proof.
			PostProcess.AutoExposureBias = -4.0f;
			PostProcess.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
			PostProcess.AutoExposureApplyPhysicalCameraExposure = false;
			Controller->SetViewTarget(Camera);
		}
	}
	const double CreatedSeconds = FPlatformTime::Seconds();
	CollectGarbage(RF_NoFlags, true);
	UTexture* BoundTexture = nullptr;
	if (!TextureOwner.IsValid() || !MaterialOwner.IsValid() ||
		!MaterialOwner->GetTextureParameterValue(
			FHashedMaterialParameterInfo(TEXT("BaseColor")), BoundTexture) ||
		BoundTexture != TextureOwner.Get() ||
		(ReferenceBgraPath != nullptr && (!ReferenceTextureOwner.IsValid() ||
		 !ReferenceMaterialOwner.IsValid() || !VisualActxTextureOwner.IsValid() ||
		 !VisualActxMaterialOwner.IsValid() || !PlaneMeshOwner.IsValid() ||
		 !PairActorOwner.IsValid() || VisualComponents != 2)))
	{
		OutResult = TEXT("FAIL transient texture ownership did not survive full GC");
		return false;
	}
	OutResult = FString::Printf(
		TEXT("PASS source=0x%08X size=%dx%d payload=%d mount_ms=%.3f read_ms=%.3f ")
		TEXT("create_mid_ms=%.3f full_gc=survived visual_pair=%d components=%d"),
		SourceId, Data.Width, Data.Height, Payload.Num(),
		(MountedSeconds - StartSeconds) * 1000.0,
		(ReadSeconds - MountedSeconds) * 1000.0,
		(CreatedSeconds - ReadSeconds) * 1000.0,
		ReferenceBgraPath != nullptr ? 1 : 0, VisualComponents);
	return true;
}

bool RunAcRuntimeStaticMeshProof(
	const FString& ArchivePath, uint32 SourceId, FString& OutResult,
	const FString* CookedAssetPath, UWorld* World)
{
	const double StartSeconds = FPlatformTime::Seconds();
	FString Error;
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive =
		FAcRuntimeContentArchive::Load(ArchivePath, Error);
	const double MountedSeconds = FPlatformTime::Seconds();
	if (!Archive)
	{
		OutResult = FString::Printf(TEXT("FAIL load=%s"), *Error);
		return false;
	}
	TArray<uint8> Payload;
	if (!Archive->Read(EAcRuntimeContentKind::StaticMesh, SourceId, 0, Payload, Error))
	{
		OutResult = FString::Printf(TEXT("FAIL read=%s"), *Error);
		return false;
	}
	const double ReadSeconds = FPlatformTime::Seconds();
	FAcRuntimeStaticMeshData Data;
	if (!FAcRuntimeStaticMesh::Decode(Payload, Data, Error))
	{
		OutResult = FString::Printf(TEXT("FAIL decode=%s"), *Error);
		return false;
	}
	UMaterialInterface* Master = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentSurface.M_RuntimeContentSurface"));
	UStaticMesh* Mesh = Master == nullptr ? nullptr
		: FAcRuntimeStaticMesh::CreateTransient(World, Data, Master, Error);
	if (Mesh == nullptr || Mesh->GetRenderData() == nullptr ||
		Mesh->GetRenderData()->LODResources.IsEmpty())
	{
		OutResult = FString::Printf(TEXT("FAIL create=%s"), *Error);
		return false;
	}
	TStrongObjectPtr<UStaticMesh> MeshOwner(Mesh);
	const FStaticMeshLODResources& Lod = Mesh->GetRenderData()->LODResources[0];
	UBodySetup* BodySetup = Mesh->GetBodySetup();
	if (BodySetup == nullptr)
	{
		OutResult = TEXT("FAIL transient static mesh has no body setup");
		return false;
	}
	BodySetup->CreatePhysicsMeshes();
	FTriMeshCollisionData CollisionData;
	const bool bCollisionReadable = Mesh->GetPhysicsTriMeshData(
		&CollisionData, /*bInUseAllTriData=*/true) &&
		CollisionData.Vertices.Num() > 0 && CollisionData.Indices.Num() > 0 &&
		!BodySetup->TriMeshGeometries.IsEmpty();
	const double CreatedSeconds = FPlatformTime::Seconds();
	CollectGarbage(RF_NoFlags, true);
	if (!MeshOwner.IsValid() || MeshOwner->GetRenderData() == nullptr ||
		MeshOwner->GetRenderData()->LODResources.IsEmpty())
	{
		OutResult = TEXT("FAIL transient static mesh ownership did not survive full GC");
		return false;
	}
	bool bCountsMatch = bCollisionReadable && Lod.GetNumVertices() == Data.Indices.Num() &&
		Lod.GetNumTriangles() == Data.Indices.Num() / 3 &&
		Lod.Sections.Num() == Data.Sections.Num();
	FString Parity = TEXT("unchecked");
	if (CookedAssetPath != nullptr)
	{
		UStaticMesh* Cooked = LoadObject<UStaticMesh>(nullptr, **CookedAssetPath);
		if (Cooked == nullptr || Cooked->GetRenderData() == nullptr ||
			Cooked->GetRenderData()->LODResources.IsEmpty())
		{
			OutResult = TEXT("FAIL cooked comparison asset is unavailable");
			return false;
		}
		const FStaticMeshLODResources& CookedLod = Cooked->GetRenderData()->LODResources[0];
		const float BoundsDelta = FMath::Abs(
			Cooked->GetBounds().SphereRadius - Mesh->GetBounds().SphereRadius);
		bCountsMatch = bCountsMatch && CookedLod.GetNumTriangles() == Lod.GetNumTriangles() &&
			CookedLod.Sections.Num() == Lod.Sections.Num() && BoundsDelta <= 0.1f;
		Parity = FString::Printf(TEXT("triangles=%d sections=%d bounds_delta=%.4f"),
			CookedLod.GetNumTriangles(), CookedLod.Sections.Num(), BoundsDelta);
	}
	OutResult = FString::Printf(
		TEXT("%s source=0x%08X vertices=%d triangles=%d sections=%d payload=%d ")
		TEXT("mount_ms=%.3f read_ms=%.3f build_ms=%.3f bounds_radius=%.3f parity=[%s] ")
		TEXT("distance_field=%d card_representation=%d collision_readable=%d full_gc=survived"),
		bCountsMatch ? TEXT("PASS") : TEXT("FAIL counts"), SourceId,
		Lod.GetNumVertices(), Lod.GetNumTriangles(), Lod.Sections.Num(), Payload.Num(),
		(MountedSeconds - StartSeconds) * 1000.0,
		(ReadSeconds - MountedSeconds) * 1000.0,
		(CreatedSeconds - ReadSeconds) * 1000.0, Mesh->GetBounds().SphereRadius, *Parity,
		Lod.DistanceFieldData != nullptr ? 1 : 0,
		Lod.CardRepresentationData != nullptr ? 1 : 0,
		bCollisionReadable ? 1 : 0);
	return bCountsMatch;
}

bool RunAcRuntimeBoundStaticMeshProof(
	const FString& ArchivePath, uint32 SourceId, FString& OutResult,
	UWorld* World)
{
	const double StartSeconds = FPlatformTime::Seconds();
	FString Error;
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive =
		FAcRuntimeContentArchive::Load(ArchivePath, Error);
	const double MountedSeconds = FPlatformTime::Seconds();
	if (!Archive)
	{
		OutResult = FString::Printf(TEXT("FAIL load=%s"), *Error);
		return false;
	}
	TArray<uint8> MeshPayload;
	FAcRuntimeStaticMeshData MeshData;
	if (!Archive->Read(EAcRuntimeContentKind::StaticMesh, SourceId, 0, MeshPayload, Error) ||
		!FAcRuntimeStaticMesh::Decode(MeshPayload, MeshData, Error))
	{
		OutResult = FString::Printf(TEXT("FAIL mesh=%s"), *Error);
		return false;
	}
	const double ReadSeconds = FPlatformTime::Seconds();
	TArray<TStrongObjectPtr<UMaterialInstanceDynamic>> MaterialOwners;
	TArray<TStrongObjectPtr<UTexture2D>> TextureOwners;
	TArray<UMaterialInterface*> Materials;
	MaterialOwners.Reserve(MeshData.Sections.Num());
	TextureOwners.Reserve(MeshData.Sections.Num());
	Materials.Reserve(MeshData.Sections.Num());
	TStaticArray<int32, 4> BlendCounts = {0, 0, 0, 0};
	int32 TexturedBindings = 0;
	for (const FAcRuntimeStaticMeshSection& Section : MeshData.Sections)
	{
		TArray<uint8> BindingPayload;
		FAcRuntimeMaterialBindingData Binding;
		FAcRuntimeMaterialInstance Instance;
		if (!Archive->Read(
				EAcRuntimeContentKind::MaterialBinding,
				Section.SurfaceId,
				0,
				BindingPayload,
				Error) ||
			!FAcRuntimeMaterialBinding::Decode(BindingPayload, Binding, Error) ||
			Binding.SurfaceId != Section.SurfaceId ||
			!FAcRuntimeMaterialBinding::CreateTransient(
				Archive.ToSharedRef(), Binding, Instance, Error))
		{
			OutResult = FString::Printf(
				TEXT("FAIL surface=0x%08X binding=%s"), Section.SurfaceId, *Error);
			return false;
		}
		MaterialOwners.Emplace(Instance.Material);
		Materials.Add(Instance.Material);
		if (Instance.Texture != nullptr)
		{
			TextureOwners.Emplace(Instance.Texture);
			++TexturedBindings;
		}
		++BlendCounts[static_cast<uint32>(Binding.BlendMode)];
	}
	UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(World, MeshData, Materials, Error);
	if (Mesh == nullptr)
	{
		OutResult = FString::Printf(TEXT("FAIL build=%s"), *Error);
		return false;
	}
	TStrongObjectPtr<UStaticMesh> MeshOwner(Mesh);
	TStrongObjectPtr<AActor> ActorOwner;
	int32 RegisteredComponents = 0;
	if (World != nullptr)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Component = Actor == nullptr
			? nullptr : NewObject<UStaticMeshComponent>(Actor, NAME_None, RF_Transient);
		if (Component == nullptr)
		{
			OutResult = TEXT("FAIL bound mesh actor or component allocation failed");
			return false;
		}
		ActorOwner.Reset(Actor);
		Actor->SetFlags(RF_Transient);
		Actor->Tags.Add(TEXT("AcRuntimeContentProof"));
		Actor->SetRootComponent(Component);
		Actor->AddInstanceComponent(Component);
		Component->SetStaticMesh(Mesh);
		const FBoxSphereBounds Bounds = Mesh->GetBounds();
		const float Radius = FMath::Max(Bounds.SphereRadius, 1.0f);
		const float UniformScale = 250.0f / Radius;
		Component->SetRelativeScale3D(FVector(UniformScale));
		Component->SetRelativeLocation(-UniformScale * FVector(Bounds.Origin));
		Component->RegisterComponentWithWorld(World);
		RegisteredComponents = Component->IsRegistered() ? 1 : 0;
		const FVector Extent = Bounds.BoxExtent;
		FVector ViewAxis = FVector::ForwardVector;
		if (Extent.Y <= Extent.X && Extent.Y <= Extent.Z)
		{
			ViewAxis = FVector::RightVector;
		}
		else if (Extent.Z <= Extent.X && Extent.Z <= Extent.Y)
		{
			ViewAxis = FVector::UpVector;
		}
		const FVector CameraLocation = -ViewAxis * 650.0;
		ACameraActor* Camera = World->SpawnActor<ACameraActor>(
			CameraLocation, (FVector::ZeroVector - CameraLocation).Rotation());
		APlayerController* Controller = World->GetFirstPlayerController();
		if (Camera == nullptr || Controller == nullptr)
		{
			OutResult = TEXT("FAIL bound mesh camera or player controller is unavailable");
			return false;
		}
		Camera->SetFlags(RF_Transient);
		Camera->Tags.Add(TEXT("AcRuntimeContentCamera"));
		UCameraComponent* CameraComponent = Camera->GetCameraComponent();
		CameraComponent->ProjectionMode = ECameraProjectionMode::Orthographic;
		CameraComponent->OrthoWidth = 550.0f;
		FPostProcessSettings& PostProcess = CameraComponent->PostProcessSettings;
		CameraComponent->PostProcessBlendWeight = 1.0f;
		PostProcess.bOverride_AutoExposureMethod = true;
		PostProcess.AutoExposureMethod = AEM_Manual;
		PostProcess.bOverride_AutoExposureBias = true;
		PostProcess.AutoExposureBias = -1.0f;
		PostProcess.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
		PostProcess.AutoExposureApplyPhysicalCameraExposure = false;
		Controller->SetViewTarget(Camera);
	}
	const double CreatedSeconds = FPlatformTime::Seconds();
	CollectGarbage(RF_NoFlags, true);
	if (!MeshOwner.IsValid() || MaterialOwners.Num() != MeshData.Sections.Num() ||
		MaterialOwners.ContainsByPredicate([](const TStrongObjectPtr<UMaterialInstanceDynamic>& Owner)
		{
			return !Owner.IsValid();
		}) ||
		TextureOwners.ContainsByPredicate([](const TStrongObjectPtr<UTexture2D>& Owner)
		{
			return !Owner.IsValid();
		}) ||
		(World != nullptr && (!ActorOwner.IsValid() || RegisteredComponents != 1)))
	{
		OutResult = TEXT("FAIL bound runtime material ownership did not survive full GC");
		return false;
	}
	const FStaticMeshLODResources& Lod = Mesh->GetRenderData()->LODResources[0];
	const bool bPassed = Mesh->GetStaticMaterials().Num() == MeshData.Sections.Num() &&
		Lod.Sections.Num() == MeshData.Sections.Num();
	OutResult = FString::Printf(
		TEXT("%s source=0x%08X sections=%d bindings=%d textured=%d ")
		TEXT("opaque=%d masked=%d translucent=%d additive=%d payload=%d ")
		TEXT("mount_ms=%.3f read_ms=%.3f create_ms=%.3f full_gc=survived components=%d"),
		bPassed ? TEXT("PASS") : TEXT("FAIL material slots"), SourceId,
		MeshData.Sections.Num(), MaterialOwners.Num(), TexturedBindings,
		BlendCounts[0], BlendCounts[1], BlendCounts[2], BlendCounts[3], MeshPayload.Num(),
		(MountedSeconds - StartSeconds) * 1000.0,
		(ReadSeconds - MountedSeconds) * 1000.0,
		(CreatedSeconds - ReadSeconds) * 1000.0,
		RegisteredComponents);
	return bPassed;
}

bool RunAcRuntimeRigidAnimationProof(
	const FString& ArchivePath, uint32 SetupId, uint32 MotionKey, FString& OutResult,
	UWorld* World)
{
	const double StartSeconds = FPlatformTime::Seconds();
	FString Error;
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive =
		FAcRuntimeContentArchive::Load(ArchivePath, Error);
	const double MountedSeconds = FPlatformTime::Seconds();
	if (!Archive)
	{
		OutResult = FString::Printf(TEXT("FAIL load=%s"), *Error);
		return false;
	}
	TArray<uint8> RigPayload;
	TArray<uint8> AnimationPayload;
	FAcRuntimeRigidRigData Rig;
	FAcRuntimeRigidAnimationData Animation;
	if (!Archive->Read(EAcRuntimeContentKind::Skeleton, SetupId, 0, RigPayload, Error) ||
		!FAcRuntimeRigidAnimation::DecodeRig(RigPayload, Rig, Error) ||
		!Archive->Read(EAcRuntimeContentKind::Animation,
			SetupId, MotionKey, AnimationPayload, Error) ||
		!FAcRuntimeRigidAnimation::DecodeAnimation(AnimationPayload, Animation, Error) ||
		Rig.SetupId != SetupId || Animation.SetupId != SetupId ||
		Animation.MotionKey != MotionKey)
	{
		OutResult = FString::Printf(TEXT("FAIL decode=%s"), *Error);
		return false;
	}
	if (AnimationPayload.Num() < 96)
	{
		OutResult = TEXT("FAIL ACAN cycle is too short for the negative-duration proof");
		return false;
	}
	TArray<uint8> NegativeDurationPayload = AnimationPayload;
	const float TinyHeaderDuration = 1.0e-8f;
	const float HugeFramesPerSecond = 1.0e9f;
	const float NegativeSegmentDuration = -1.0e-8f;
	FMemory::Memcpy(NegativeDurationPayload.GetData() + 40,
		&TinyHeaderDuration, sizeof(float));
	FMemory::Memcpy(NegativeDurationPayload.GetData() + 80,
		&HugeFramesPerSecond, sizeof(float));
	FMemory::Memcpy(NegativeDurationPayload.GetData() + 88,
		&NegativeSegmentDuration, sizeof(float));
	FAcRuntimeRigidAnimationData RejectedNegativeDuration;
	FString NegativeDurationError;
	if (FAcRuntimeRigidAnimation::DecodeAnimation(
			NegativeDurationPayload, RejectedNegativeDuration, NegativeDurationError))
	{
		OutResult = TEXT("FAIL ACAN accepted a negative segment duration within tolerance");
		return false;
	}
	Animation.PartCount = Rig.Parts.Num();
	Animation.BindPose.Reserve(Rig.Parts.Num());
	int64 ClipPayloadBytes = 0;
	for (const FAcRuntimeRigidPart& Part : Rig.Parts)
	{
		Animation.BindPose.Add(Part.BindTransform);
	}
	for (const FAcRuntimeRigidAnimationData::FSegment& Segment : Animation.Segments)
	{
		if (Animation.Clips.Contains(Segment.AnimationId)) continue;
		TArray<uint8> ClipPayload;
		FAcRuntimeRigidAnimationData::FClip Clip;
		if (!Archive->Read(EAcRuntimeContentKind::Animation,
				Segment.AnimationId, 0, ClipPayload, Error) ||
			!FAcRuntimeRigidAnimation::DecodeClip(ClipPayload, Clip, Error) ||
			Clip.AnimationId != Segment.AnimationId)
		{
			OutResult = FString::Printf(
				TEXT("FAIL clip=0x%08X decode=%s"), Segment.AnimationId, *Error);
			return false;
		}
		ClipPayloadBytes += ClipPayload.Num();
		Animation.Clips.Add(Clip.AnimationId, MoveTemp(Clip));
	}
	const double DecodedSeconds = FPlatformTime::Seconds();
	TArray<FTransform3f> FirstPose;
	TArray<FTransform3f> SecondPose;
	TArray<FTransform3f> LoopStartPose;
	TArray<FTransform3f> LoopEndPose;
	if (!FAcRuntimeRigidAnimation::Evaluate(
			Animation, Animation.DurationSeconds * 0.25f, FirstPose, Error) ||
		!FAcRuntimeRigidAnimation::Evaluate(
			Animation, Animation.DurationSeconds * 0.75f, SecondPose, Error) ||
		!FAcRuntimeRigidAnimation::Evaluate(Animation, 0.0f, LoopStartPose, Error) ||
		!FAcRuntimeRigidAnimation::Evaluate(
			Animation, Animation.DurationSeconds, LoopEndPose, Error))
	{
		OutResult = FString::Printf(TEXT("FAIL evaluate=%s"), *Error);
		return false;
	}
	float MaxTranslationDelta = 0.0f;
	float MaxRotationDeltaDegrees = 0.0f;
	for (int32 Part = 0; Part < Rig.Parts.Num(); ++Part)
	{
		MaxTranslationDelta = FMath::Max(MaxTranslationDelta,
			FVector3f::Distance(
				FirstPose[Part].GetTranslation(), SecondPose[Part].GetTranslation()));
		MaxRotationDeltaDegrees = FMath::Max(MaxRotationDeltaDegrees,
			FMath::RadiansToDegrees(FirstPose[Part].GetRotation().AngularDistance(
				SecondPose[Part].GetRotation())));
	}
	if (MaxTranslationDelta <= 0.01f && MaxRotationDeltaDegrees <= 0.01f)
	{
		OutResult = TEXT("FAIL authored cycle did not produce distinct evaluated poses");
		return false;
	}
	float LoopTranslationError = 0.0f;
	float LoopRotationErrorDegrees = 0.0f;
	for (int32 Part = 0; Part < Rig.Parts.Num(); ++Part)
	{
		LoopTranslationError = FMath::Max(LoopTranslationError,
			FVector3f::Distance(LoopStartPose[Part].GetTranslation(),
				LoopEndPose[Part].GetTranslation()));
		LoopRotationErrorDegrees = FMath::Max(LoopRotationErrorDegrees,
			FMath::RadiansToDegrees(LoopStartPose[Part].GetRotation().AngularDistance(
				LoopEndPose[Part].GetRotation())));
	}
	// A stepped seam (IsLoopSeamContinuous) deliberately ends on its last frame, like retail.
	if (FAcRuntimeRigidAnimation::IsLoopSeamContinuous(Animation) &&
		(LoopTranslationError > 1.0e-4f || LoopRotationErrorDegrees > 0.05f))
	{
		OutResult = FString::Printf(
			TEXT("FAIL looping cycle seam translation=%.6f rotation_deg=%.6f"),
			LoopTranslationError, LoopRotationErrorDegrees);
		return false;
	}
	const FAcRuntimeRigidAnimationData::FSegment& SourceCheck = Animation.Segments[0];
	const FAcRuntimeRigidAnimationData::FClip* SourceClip =
		Animation.Clips.Find(SourceCheck.AnimationId);
	TArray<FTransform3f> AuthoredPose;
	if (SourceClip == nullptr || !FAcRuntimeRigidAnimation::Evaluate(
			Animation, SourceCheck.StartSeconds, AuthoredPose, Error))
	{
		OutResult = FString::Printf(TEXT("FAIL source-time=%s"), *Error);
		return false;
	}
	const int32 SourceFrame = SourceCheck.bReverse
		? SourceCheck.HighFrame : SourceCheck.LowFrame;
	float SourceTranslationError = 0.0f;
	float SourceRotationErrorDegrees = 0.0f;
	for (int32 Part = 0; Part < SourceClip->PartCount; ++Part)
	{
		const FTransform3f& Expected =
			SourceClip->Samples[SourceFrame * SourceClip->PartCount + Part];
		SourceTranslationError = FMath::Max(SourceTranslationError,
			FVector3f::Distance(AuthoredPose[Part].GetTranslation(), Expected.GetTranslation()));
		SourceRotationErrorDegrees = FMath::Max(SourceRotationErrorDegrees,
			FMath::RadiansToDegrees(AuthoredPose[Part].GetRotation().AngularDistance(
				Expected.GetRotation())));
	}
	if (SourceTranslationError > 1.0e-4f || SourceRotationErrorDegrees > 0.05f)
	{
		OutResult = FString::Printf(
			TEXT("FAIL source-time translation=%.6f rotation_deg=%.6f"),
			SourceTranslationError, SourceRotationErrorDegrees);
		return false;
	}

	UMaterialInterface* Master = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentSurface.M_RuntimeContentSurface"));
	if (Master == nullptr)
	{
		OutResult = TEXT("FAIL cooked runtime-content master is unavailable");
		return false;
	}
	TSet<uint32> BuiltIds;
	TMap<uint32, UStaticMesh*> BuiltMeshes;
	TArray<TStrongObjectPtr<UStaticMesh>> MeshOwners;
	int32 RenderableParts = 0;
	int32 TriangleCount = 0;
	for (const FAcRuntimeRigidPart& Part : Rig.Parts)
	{
		if (Part.GfxId == 0) continue;
		++RenderableParts;
		if (BuiltIds.Contains(Part.GfxId)) continue;
		TArray<uint8> MeshPayload;
		FAcRuntimeStaticMeshData MeshData;
		if (!Archive->Read(EAcRuntimeContentKind::StaticMesh,
				Part.GfxId, 0, MeshPayload, Error) ||
			!FAcRuntimeStaticMesh::Decode(MeshPayload, MeshData, Error))
		{
			OutResult = FString::Printf(TEXT("FAIL part=0x%08X decode=%s"), Part.GfxId, *Error);
			return false;
		}
		UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(World, MeshData, Master, Error);
		if (Mesh == nullptr)
		{
			OutResult = FString::Printf(TEXT("FAIL part=0x%08X build=%s"), Part.GfxId, *Error);
			return false;
		}
		TriangleCount += MeshData.Indices.Num() / 3;
		BuiltIds.Add(Part.GfxId);
		BuiltMeshes.Add(Part.GfxId, Mesh);
		MeshOwners.Emplace(Mesh);
	}
	TStrongObjectPtr<AActor> RigActorOwner;
	int32 RegisteredComponents = 0;
	FBox RigBounds(ForceInit);
	if (World != nullptr)
	{
		AActor* RigActor = World->SpawnActor<AActor>();
		if (RigActor == nullptr)
		{
			OutResult = TEXT("FAIL runtime rigid actor could not be spawned");
			return false;
		}
		RigActor->SetFlags(RF_Transient);
		RigActor->Tags.Add(TEXT("AcRuntimeContentProof"));
		RigActorOwner.Reset(RigActor);
		USceneComponent* RootComponent = NewObject<USceneComponent>(
			RigActor, TEXT("RuntimeContentRoot"), RF_Transient);
		RigActor->SetRootComponent(RootComponent);
		RigActor->AddInstanceComponent(RootComponent);
		RootComponent->RegisterComponentWithWorld(World);
		FAcRuntimeTextureData ProofTextureData;
		ProofTextureData.Width = 2;
		ProofTextureData.Height = 2;
		ProofTextureData.bSrgb = true;
		FAcRuntimeTextureMipData& ProofMip = ProofTextureData.Mips.AddDefaulted_GetRef();
		ProofMip.Width = 2;
		ProofMip.Height = 2;
		ProofMip.Bytes = {
			0x30, 0x90, 0xe0, 0xff, 0x30, 0x90, 0xe0, 0xff,
			0x30, 0x90, 0xe0, 0xff, 0x30, 0x90, 0xe0, 0xff};
		UTexture2D* ProofTexture = FAcRuntimeTexture::CreateTransient(ProofTextureData, Error);
		UMaterialInstanceDynamic* ProofMaterial = ProofTexture == nullptr
			? nullptr : UMaterialInstanceDynamic::Create(Master, RigActor);
		if (ProofMaterial == nullptr)
		{
			OutResult = FString::Printf(TEXT("FAIL proof material=%s"), *Error);
			return false;
		}
		ProofMaterial->SetTextureParameterValue(TEXT("BaseColor"), ProofTexture);
		ProofMaterial->SetScalarParameterValue(TEXT("VFlip"), 1.0f);
		for (int32 PartIndex = 0; PartIndex < Rig.Parts.Num(); ++PartIndex)
		{
			const FAcRuntimeRigidPart& Part = Rig.Parts[PartIndex];
			UStaticMesh* const* Mesh = BuiltMeshes.Find(Part.GfxId);
			if (Mesh == nullptr) continue;
			UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(
				RigActor, NAME_None, RF_Transient);
			Component->SetMobility(EComponentMobility::Movable);
			Component->SetupAttachment(RootComponent);
			Component->SetStaticMesh(*Mesh);
			for (int32 MaterialIndex = 0;
				MaterialIndex < (*Mesh)->GetStaticMaterials().Num(); ++MaterialIndex)
			{
				Component->SetMaterial(MaterialIndex, ProofMaterial);
			}
			const FTransform3f& Pose = SecondPose[PartIndex];
			Component->SetRelativeTransform(FTransform(
				FQuat(Pose.GetRotation()), FVector(Pose.GetTranslation()),
				FVector(Part.Scale)));
			RigActor->AddInstanceComponent(Component);
			Component->RegisterComponentWithWorld(World);
			Component->UpdateBounds();
			if (!Component->IsRegistered())
			{
				OutResult = TEXT("FAIL runtime rigid part component did not register");
				return false;
			}
			RigBounds += Component->Bounds.GetBox();
			++RegisteredComponents;
		}
		const FVector Center = RigBounds.IsValid ? RigBounds.GetCenter() : FVector::ZeroVector;
		const double Extent = RigBounds.IsValid
			? RigBounds.GetExtent().GetMax() : 100.0;
		const double CameraDistance = FMath::Max(Extent * 3.0, 250.0);
		const FVector CameraLocation = Center + FVector(
			-CameraDistance, -CameraDistance * 0.35, CameraDistance * 0.12);
		ACameraActor* Camera = World->SpawnActor<ACameraActor>(
			CameraLocation, (Center - CameraLocation).Rotation());
		APlayerController* Controller = World->GetFirstPlayerController();
		if (Camera != nullptr && Controller != nullptr)
		{
			Camera->SetFlags(RF_Transient);
			Camera->Tags.Add(TEXT("AcRuntimeContentCamera"));
			Controller->SetViewTarget(Camera);
		}
	}
	const double BuiltSeconds = FPlatformTime::Seconds();
	CollectGarbage(RF_NoFlags, true);
	for (const TStrongObjectPtr<UStaticMesh>& Owner : MeshOwners)
	{
		if (!Owner.IsValid() || Owner->GetRenderData() == nullptr ||
			Owner->GetRenderData()->LODResources.IsEmpty())
		{
			OutResult = TEXT("FAIL transient rigid part ownership did not survive full GC");
			return false;
		}
	}
	if (World != nullptr && (!RigActorOwner.IsValid() ||
		RegisteredComponents != RenderableParts))
	{
		OutResult = TEXT("FAIL transient rigid component ownership did not survive full GC");
		return false;
	}
	OutResult = FString::Printf(
		TEXT("PASS setup=0x%08X motion=0x%08X parts=%d renderable_parts=%d unique_meshes=%d ")
		TEXT("components=%d triangles=%d segments=%d shared_clips=%d duration=%.3f payload=%lld bounds_extent=%.3f ")
		TEXT("mount_ms=%.3f decode_ms=%.3f ")
		TEXT("build_ms=%.3f pose_translation_delta=%.3f pose_rotation_delta_deg=%.3f ")
		TEXT("loop_translation_error=%.6f loop_rotation_error_deg=%.6f ")
		TEXT("source_translation_error=%.6f source_rotation_error_deg=%.6f ")
		TEXT("full_gc=survived representation=rigid-parts acan=2"),
		SetupId, MotionKey, Rig.Parts.Num(), RenderableParts, MeshOwners.Num(),
		RegisteredComponents, TriangleCount,
		Animation.Segments.Num(), Animation.Clips.Num(), Animation.DurationSeconds,
		static_cast<int64>(RigPayload.Num()) + AnimationPayload.Num() + ClipPayloadBytes,
		RigBounds.IsValid ? RigBounds.GetExtent().GetMax() : 0.0,
		(MountedSeconds - StartSeconds) * 1000.0,
		(DecodedSeconds - MountedSeconds) * 1000.0,
		(BuiltSeconds - DecodedSeconds) * 1000.0,
		MaxTranslationDelta, MaxRotationDeltaDegrees,
		LoopTranslationError, LoopRotationErrorDegrees,
		SourceTranslationError, SourceRotationErrorDegrees);
	return true;
}

bool RunAcRuntimeSoundProof(
	const FString& ArchivePath, uint32 SourceId, FString& OutResult)
{
	const double StartSeconds = FPlatformTime::Seconds();
	FString Error;
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive =
		FAcRuntimeContentArchive::Load(ArchivePath, Error);
	const double MountedSeconds = FPlatformTime::Seconds();
	if (!Archive)
	{
		OutResult = FString::Printf(TEXT("FAIL load=%s"), *Error);
		return false;
	}
	TArray<uint8> Payload;
	if (!Archive->Read(EAcRuntimeContentKind::Sound, SourceId, 0, Payload, Error))
	{
		OutResult = FString::Printf(TEXT("FAIL read=%s"), *Error);
		return false;
	}
	const double ReadSeconds = FPlatformTime::Seconds();
	FAcRuntimeSoundData Data;
	if (!FAcRuntimeSound::Decode(Payload, Data, Error))
	{
		OutResult = FString::Printf(TEXT("FAIL decode=%s"), *Error);
		return false;
	}
	if (Data.WaveId != SourceId)
	{
		OutResult = FString::Printf(
			TEXT("FAIL wave_id_mismatch record=0x%08X source=0x%08X"), Data.WaveId, SourceId);
		return false;
	}

	UAcRuntimeSoundWave* Wave = NewObject<UAcRuntimeSoundWave>(GetTransientPackage());
	Wave->InitializeFromRuntimeData(Data);
	TStrongObjectPtr<UAcRuntimeSoundWave> WaveOwner(Wave);
	const double BuiltSeconds = FPlatformTime::Seconds();

	// Render the wave twice through two independent generators created from the SAME wave. Each
	// generator drives the exact mixer entry points (CreateSoundGenerator -> GetNextBuffer ->
	// OnGenerateAudio/IsFinished), so both reproducing the full decoded PCM proves the wave is
	// re-triggerable by concurrent voices, not a single-consumer FIFO. Deterministic: needs no
	// audio device, so it is valid in a Development game target (where the editor cannot verify).
	const int32 ExpectedSamples = Data.FrameCount * Data.NumChannels;
	auto RenderFully = [&Wave, ExpectedSamples](TArray<float>& Out) -> bool
	{
		ISoundGeneratorPtr Generator = Wave->CreateSoundGenerator(FSoundGeneratorInitParams());
		if (!Generator.IsValid())
		{
			return false;
		}
		Out.Reset(ExpectedSamples);
		TArray<float> Chunk;
		Chunk.SetNumUninitialized(1024);
		int32 Guard = 0;
		while (!Generator->IsFinished() && Guard++ <= ExpectedSamples + 4096)
		{
			const int32 Got = Generator->GetNextBuffer(Chunk.GetData(), Chunk.Num(), false);
			if (Got <= 0)
			{
				break;
			}
			Out.Append(Chunk.GetData(), Got);
		}
		return true;
	};
	TArray<float> RenderA;
	TArray<float> RenderB;
	const bool bRenderedA = RenderFully(RenderA);
	const bool bRenderedB = RenderFully(RenderB);

	bool bMatch = bRenderedA && bRenderedB &&
		RenderA.Num() == ExpectedSamples && RenderB.Num() == ExpectedSamples;
	float Peak = 0.0f;
	if (bMatch)
	{
		for (int32 Index = 0; Index < ExpectedSamples; ++Index)
		{
			const float Reference = static_cast<float>(Data.Pcm[Index]) / 32768.0f;
			if (!FMath::IsNearlyEqual(RenderA[Index], Reference, 1.0e-6f) ||
				!FMath::IsNearlyEqual(RenderB[Index], Reference, 1.0e-6f))
			{
				bMatch = false;
				break;
			}
			Peak = FMath::Max(Peak, FMath::Abs(Reference));
		}
	}
	// A runtime wave whose entire decode is silence is a defect (retail waves are real audio).
	const bool bNonSilent = Peak > 0.0f;

	CollectGarbage(RF_NoFlags, true);
	const bool bSurvived = WaveOwner.IsValid() && WaveOwner->GetRuntimePcm().IsValid() &&
		WaveOwner->GetRuntimeFrameCount() == Data.FrameCount;

	const bool bPassed = bMatch && bNonSilent && bSurvived;
	OutResult = FString::Printf(
		TEXT("%s source=0x%08X sample_rate=%d channels=%d frames=%d payload=%d ")
		TEXT("rendered_a=%d rendered_b=%d retriggerable=%d peak=%.4f procedural=%d full_gc=%s ")
		TEXT("mount_ms=%.3f read_ms=%.3f build_ms=%.3f"),
		bPassed ? TEXT("PASS") : TEXT("FAIL"), SourceId, Data.SampleRate, Data.NumChannels,
		Data.FrameCount, Payload.Num(), RenderA.Num(), RenderB.Num(), bMatch ? 1 : 0, Peak,
		Wave->bProcedural ? 1 : 0, bSurvived ? TEXT("survived") : TEXT("lost"),
		(MountedSeconds - StartSeconds) * 1000.0,
		(ReadSeconds - MountedSeconds) * 1000.0,
		(BuiltSeconds - ReadSeconds) * 1000.0);
	return bPassed;
}

#endif
