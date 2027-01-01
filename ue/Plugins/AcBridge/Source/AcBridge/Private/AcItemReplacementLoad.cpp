#include "AcItemReplacement.h"

#include "AcBridgeLog.h"
#include "AcCreaturePilotMaterial.h"
#include "AcHoltburgDetailMesh.h"
#include "AcItemReplacementPrivate.h"
#include "AcRuntimeStaticMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MeshDescription.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PhysicsEngine/BodySetup.h"
#include "Tasks/Task.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"
#include "UObject/WeakObjectPtrTemplates.h"

// Loading a Remastered item's payload and building its mesh (ADR 0045). A payload's first sight used to read and
// parse its ~1 MB mesh.json and fast-build its mesh on the game thread, ~140-220 ms an item (#4526). The parse, the
// mesh descriptions and render data and the maps' files now run on workers; the game thread resolves the finishes
// (Classic material bindings) between, and at the end creates the textures, materials and mesh within a slice.

namespace
{
// A read payload: its CPU meshes, finest first, grouped into sections by finish (SplitByFinish); per LOD the
// retail surface of each triangle (ReadPayload); and the finish of each surface that has one of its own.
struct FAcItemPayload
{
	TArray<FAcRuntimeStaticMeshData> Lods;
	TArray<TArray<uint32>> TriangleSurfaces;
	TMap<uint32, AcItemReplacement::FFinish> Finishes;
};

// A payload as its worker reads it, before the finishes group its triangles.
struct FAcPayloadRead
{
	TArray<FAcRuntimeStaticMeshData> Lods;
	TArray<TArray<uint32>> TriangleSurfaces;
	FString Error;
	bool bRead = false;
};

// A payload's mesh as its worker prepares it: the render data of every LOD and each LOD's maps.
struct FAcMeshPrep
{
	AcHoltburgDetailMesh::FRenderData RenderData;
	TArray<FName> SlotNames;
	TArray<FAcCreaturePilotMaterialMaps> Maps;
	FString Error;
};
}

// Any thread: Directory's mesh.json, read and parsed.
static FAcPayloadRead AcReadPayloadFile(const FString& Directory)
{
	FAcPayloadRead Read;
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *FPaths::Combine(Directory, TEXT("mesh.json"))))
	{
		Read.Error = TEXT("missing mesh.json");
		return Read;
	}
	Read.bRead = AcItemReplacement::ReadPayload(Json, Read.Lods, Read.TriangleSurfaces, Read.Error);
	return Read;
}

// Game thread: a read payload's finishes (its base Setup's Classic material bindings) and its sections by finish.
static TSharedPtr<FAcItemPayload> AcFinishPayload(const FString& Directory, FAcPayloadRead& Read)
{
	if (!Read.bRead)
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("AC_ITEM_REPLACEMENT %s: %s"), *Directory, *Read.Error);
		return nullptr;
	}
	TSharedPtr<FAcItemPayload> Payload = MakeShared<FAcItemPayload>();
	Payload->Lods = MoveTemp(Read.Lods);
	Payload->TriangleSurfaces = MoveTemp(Read.TriangleSurfaces);
	Payload->Finishes = AcItemPayloadFinishes(Directory, Payload->TriangleSurfaces);
	for (int32 Lod = 0; Lod < Payload->Lods.Num(); ++Lod)
	{
		AcItemReplacement::SplitByFinish(Payload->Lods[Lod], Payload->TriangleSurfaces[Lod], Payload->Finishes);
	}
	return Payload;
}

// Read payloads by directory, shared by every world; a null entry is one that failed.
static TMap<FString, TSharedPtr<FAcItemPayload>>& AcItemPayloads()
{
	static TMap<FString, TSharedPtr<FAcItemPayload>> Payloads;
	return Payloads;
}

// Payloads whose mesh.json a worker is reading.
static TMap<FString, UE::Tasks::TTask<FAcPayloadRead>>& AcPayloadReads()
{
	static TMap<FString, UE::Tasks::TTask<FAcPayloadRead>> Reads;
	return Reads;
}

// Directory's payload once read; a read in flight is finished here, else it is read now, on the calling thread.
static const FAcItemPayload* AcFindItemPayload(const FString& Directory)
{
	TMap<FString, TSharedPtr<FAcItemPayload>>& Payloads = AcItemPayloads();
	if (const TSharedPtr<FAcItemPayload>* Cached = Payloads.Find(Directory))
	{
		return Cached->Get();
	}
	FAcPayloadRead Read;
	UE::Tasks::TTask<FAcPayloadRead> Task;
	if (AcPayloadReads().RemoveAndCopyValue(Directory, Task))
	{
		Read = MoveTemp(Task.GetResult());
	}
	else
	{
		Read = AcReadPayloadFile(Directory);
	}
	return Payloads.Add(Directory, AcFinishPayload(Directory, Read)).Get();
}

bool AcItemReplacement::RequestPayload(const FString& Directory, bool& bOutPending)
{
	bOutPending = false;
	TMap<FString, TSharedPtr<FAcItemPayload>>& Payloads = AcItemPayloads();
	if (const TSharedPtr<FAcItemPayload>* Cached = Payloads.Find(Directory))
	{
		return Cached->IsValid();
	}
	UE::Tasks::TTask<FAcPayloadRead>* Task = AcPayloadReads().Find(Directory);
	if (!Task)
	{
		AcPayloadReads().Add(Directory, UE::Tasks::Launch(UE_SOURCE_LOCATION, [Directory]()
		{
			return AcReadPayloadFile(Directory);
		}));
		bOutPending = true;
		return false;
	}
	if (!Task->IsCompleted())
	{
		bOutPending = true;
		return false;
	}
	return AcFindItemPayload(Directory) != nullptr;
}

AcItemReplacement::FFinish AcItemReplacement::FindPayloadFinish(const FString& Directory, uint32 SurfaceId)
{
	const FAcItemPayload* Payload = SurfaceId != 0 ? AcFindItemPayload(Directory) : nullptr;
	const FFinish* Finish = Payload ? Payload->Finishes.Find(SurfaceId) : nullptr;
	return Finish ? *Finish : FFinish{};
}

bool AcItemReplacement::FindLodSlots(const FString& Directory, int32 Lod, int32& OutFirst, int32& OutCount)
{
	OutFirst = 0;
	OutCount = 0;
	const FAcItemPayload* Payload = AcFindItemPayload(Directory);
	if (!Payload || !Payload->Lods.IsValidIndex(Lod))
	{
		return false;
	}
	for (int32 Earlier = 0; Earlier < Lod; ++Earlier)
	{
		OutFirst += Payload->Lods[Earlier].Sections.Num();
	}
	OutCount = Payload->Lods[Lod].Sections.Num();
	return true;
}

const TArray<FAcRuntimeStaticMeshData>* AcItemReplacement::FindPayloadLods(const FString& Directory)
{
	const FAcItemPayload* Payload = AcFindItemPayload(Directory);
	return Payload ? &Payload->Lods : nullptr;
}

const FAcRuntimeStaticMeshData* AcItemReplacement::FindPayloadMesh(const FString& Directory, int32 Lod)
{
	const TArray<FAcRuntimeStaticMeshData>* Lods = FindPayloadLods(Directory);
	return Lods && Lods->IsValidIndex(Lod) ? &(*Lods)[Lod] : nullptr;
}

const TArray<uint32>* AcItemReplacement::FindPayloadTriangleSurfaces(const FString& Directory, int32 Lod)
{
	const FAcItemPayload* Payload = AcFindItemPayload(Directory);
	return Payload && Payload->TriangleSurfaces.IsValidIndex(Lod) ? &Payload->TriangleSurfaces[Lod] : nullptr;
}

// The Remastered look's seeds from the retail surface, tuned in the item studio beside Classic: how strongly a
// crystal or glowing part glows per unit of retail luminosity (retail adds luminosity x its texture, up to 16, and
// clamps; a modest HDR glow with bloom reads better), and how much of the retail opacity a crystal keeps face-on
// (its Fresnel edges rise to near-solid, so the face can be clearer than retail's flat tint).
static constexpr float AcGlowPerLuminosity = 4.0f;
static constexpr float AcCrystalFaceOpacityShare = 0.8f;
static const TCHAR* AcItemCrystalMaster = TEXT("/Game/Mattekar/RuntimeContent/M_ItemCrystal.M_ItemCrystal");

// A payload LOD's material Plain in a section's finish: Plain itself, an emitting copy of it (FullBright, at
// Classic's own emission; Glow, at AcGlowPerLuminosity's), or M_ItemCrystal with Plain's maps (Crystal; Plain
// again when that master is missing).
static UMaterialInterface* AcFinishedMaterial(UMaterialInstanceDynamic& Plain, const AcItemReplacement::FFinish& Finish)
{
	using AcItemReplacement::EFinish;
	if (Finish.Kind == EFinish::Plain)
	{
		return &Plain;
	}
	const float Glow = Finish.Kind == EFinish::FullBright ? Finish.Luminosity : AcGlowPerLuminosity * Finish.Luminosity;
	if (Finish.Kind == EFinish::FullBright || Finish.Kind == EFinish::Glow)
	{
		UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Plain.Parent, GetTransientPackage());
		Material->SetFlags(RF_Transient);
		Material->CopyMaterialUniformParameters(&Plain);
		Material->SetScalarParameterValue(TEXT("GlowScale"), Glow);
		return Material;
	}
	UMaterialInterface* Master = LoadObject<UMaterialInterface>(nullptr, AcItemCrystalMaster);
	if (!Master)
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("AC_ITEM_REPLACEMENT %s is missing; crystals draw plain"),
			AcItemCrystalMaster);
		return &Plain;
	}
	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Master, GetTransientPackage());
	Material->SetFlags(RF_Transient);
	for (const TCHAR* Name : {TEXT("BaseColor"), TEXT("NormalMap"), TEXT("RoughnessMap"), TEXT("MetallicMap")})
	{
		UTexture* Texture = nullptr;
		if (Plain.GetTextureParameterValue(FMaterialParameterInfo(Name), Texture) && Texture)
		{
			Material->SetTextureParameterValue(Name, Texture);
		}
	}
	Material->SetScalarParameterValue(TEXT("FaceOpacity"), AcCrystalFaceOpacityShare * Finish.Opacity);
	Material->SetScalarParameterValue(TEXT("GlowScale"), Glow);
	return Material;
}

static bool AcUsesAmuletCollar(const FString& Directory)
{
	return FPaths::GetCleanFilename(Directory) == TEXT("amulet-collar");
}

// Any thread: the mesh of a read payload, ready to create: each LOD's render data (its own unwrap, one slot per
// section, slots LOD by LOD, as FindLodSlots counts them) and each LOD's maps (lod<N>/ beside the detail maps).
static FAcMeshPrep AcPrepareMesh(const FString& Directory, const FAcItemPayload& Payload)
{
	FAcMeshPrep Prep;
	TArray<FMeshDescription> Descriptions;
	Descriptions.SetNum(Payload.Lods.Num());
	TArray<const FMeshDescription*> DescriptionPointers;
	TArray<int32> FirstSlots;
	for (int32 Lod = 0; Lod < Payload.Lods.Num(); ++Lod)
	{
		const FAcRuntimeStaticMeshData& Data = Payload.Lods[Lod];
		FAcRuntimeStaticMesh::BuildDescription(Data, Lod, Descriptions[Lod]);
		DescriptionPointers.Add(&Descriptions[Lod]);
		FirstSlots.Add(Prep.SlotNames.Num());
		for (const FAcRuntimeStaticMeshSection& Section : Data.Sections)
		{
			Prep.SlotNames.Add(FAcRuntimeStaticMesh::SlotName(Lod, Section.SurfaceId));
		}
		FAcCreaturePilotMaterialMaps& Maps = Prep.Maps.AddDefaulted_GetRef();
		FString Error;
		if (!AcReadCreaturePilotMaterialMaps(AcItemReplacement::LodDirectory(Directory, Lod), Maps, Error))
		{
			Prep.Error = FString::Printf(TEXT("LOD%d: %s"), Lod, *Error);
			return Prep;
		}
	}
	Prep.RenderData = AcHoltburgDetailMesh::BuildRenderData(DescriptionPointers, FirstSlots, Prep.SlotNames.Num());
	if (!Prep.RenderData.IsValid())
	{
		Prep.Error = TEXT("the mesh's render data did not build");
		return Prep;
	}
	// Hold the inspected collar until the wire relief is subpixel (about 3.75 m at 105 degrees).
	const float BudgetScreenSize = AcUsesAmuletCollar(Directory) ? 0.15f : AcItemBudgetLodScreenSize;
	for (int32 Lod = 1; Lod < Payload.Lods.Num(); ++Lod)
	{
		Prep.RenderData.Mesh->ScreenSize[Lod].Default = BudgetScreenSize;
	}
	return Prep;
}

// Game thread: the mesh over Prep, outered to Owner's world, each slot in its section's finish. Null (logged) when a
// material or the mesh cannot be made.
static UStaticMesh* AcCreateMesh(const UObject& Owner, const FString& Directory, const FAcItemPayload& Payload,
	FAcMeshPrep& Prep)
{
	if (!Prep.Error.IsEmpty())
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("AC_ITEM_REPLACEMENT %s: %s"), *Directory, *Prep.Error);
		return nullptr;
	}
	TArray<UMaterialInterface*> Materials;
	// The collar's single Classic surface covers both the gold and the drop.
	// Only this payload packs six quartz windows in its atlas. Keep the same
	// maps, material slots and loot recolour path on both LODs.
	UMaterialInterface* Quartz = nullptr;
	if (AcUsesAmuletCollar(Directory))
	{
		Quartz = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Mattekar/RuntimeContent/M_ItemQuartz.M_ItemQuartz"));
	}
	for (int32 Lod = 0; Lod < Payload.Lods.Num(); ++Lod)
	{
		FString Error;
		UMaterialInstanceDynamic* Material = AcCreateCreaturePilotMaterial(Prep.Maps[Lod], Error);
		if (!Material)
		{
			UE_LOG(LogAcObjectMirror, Warning, TEXT("AC_ITEM_REPLACEMENT %s LOD%d: %s"), *Directory, Lod, *Error);
			return nullptr;
		}
		if (Quartz)
		{
			UMaterialInstanceDynamic* Collar = UMaterialInstanceDynamic::Create(Quartz, GetTransientPackage());
			Collar->SetFlags(RF_Transient);
			Collar->CopyMaterialUniformParameters(Material);
			Material = Collar;
		}
		for (const FAcRuntimeStaticMeshSection& Section : Payload.Lods[Lod].Sections)
		{
			const AcItemReplacement::FFinish* Finish = Payload.Finishes.Find(Section.SurfaceId);
			Materials.Add(AcFinishedMaterial(*Material, Finish ? *Finish : AcItemReplacement::FFinish{}));
		}
	}
	UStaticMesh* Mesh = AcHoltburgDetailMesh::Create(FAcRuntimeStaticMesh::RuntimeMeshOuter(&Owner),
		MoveTemp(Prep.RenderData), Materials, true, Prep.SlotNames);
	UBodySetup* BodySetup = Mesh ? Mesh->GetBodySetup() : nullptr;
	if (!BodySetup)
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("AC_ITEM_REPLACEMENT %s: the mesh did not build"), *Directory);
		return nullptr;
	}
	// As FAcRuntimeStaticMesh::CreateTransient configures its meshes: complex-as-simple, both faces.
	BodySetup->CollisionTraceFlag = CTF_UseComplexAsSimple;
	BodySetup->bDoubleSidedGeometry = true;
	FString Triangles;
	for (const FAcRuntimeStaticMeshData& Data : Payload.Lods)
	{
		Triangles += FString::Printf(TEXT("%s%d"), Triangles.IsEmpty() ? TEXT("") : TEXT("/"), Data.Indices.Num() / 3);
	}
	UE_LOG(LogAcObjectMirror, Log, TEXT("AC_ITEM_REPLACEMENT loaded %s (%d LOD(s), %s triangles)"), *Directory,
		Payload.Lods.Num(), *Triangles);
	return Mesh;
}

struct FAcItemMeshEntry
{
	TWeakObjectPtr<UStaticMesh> Mesh;
	bool bFailed = false;
};

// Meshes are outered to their world, so each world keeps its own entries; a world that has gone away drops its
// entries the next time a new world asks.
static TMap<FObjectKey, TMap<FString, FAcItemMeshEntry>>& AcItemMeshesByWorld()
{
	static TMap<FObjectKey, TMap<FString, FAcItemMeshEntry>> MeshesByWorld;
	return MeshesByWorld;
}

static FAcItemMeshEntry& AcItemMeshEntry(const UObject& Owner, const FString& Directory)
{
	TMap<FObjectKey, TMap<FString, FAcItemMeshEntry>>& MeshesByWorld = AcItemMeshesByWorld();
	const FObjectKey World(Owner.GetWorld());
	if (!MeshesByWorld.Contains(World))
	{
		for (auto It = MeshesByWorld.CreateIterator(); It; ++It)
		{
			if (!It.Key().ResolveObjectPtr())
			{
				It.RemoveCurrent();
			}
		}
	}
	return MeshesByWorld.FindOrAdd(World).FindOrAdd(Directory);
}

// Meshes a worker is preparing, by directory: the payload they read (kept alive while they run) and the work.
struct FAcMeshPrepTask
{
	TSharedPtr<const FAcItemPayload> Payload;
	UE::Tasks::TTask<FAcMeshPrep> Task;
};

static TMap<FString, FAcMeshPrepTask>& AcMeshPreps()
{
	static TMap<FString, FAcMeshPrepTask> Preps;
	return Preps;
}

// The game thread creates at least one prepared mesh a frame and more only within this slice: creating one uploads
// its maps and render data (#4526).
static constexpr double AcMeshCreateSliceSeconds = 0.002;

static double& AcMeshCreateSecondsThisFrame()
{
	static uint64 Frame = 0;
	static double Seconds = 0.0;
	if (Frame != GFrameCounter)
	{
		Frame = GFrameCounter;
		Seconds = 0.0;
	}
	return Seconds;
}

void AcItemReplacement::ForgetPayload(const FString& Directory)
{
	// A raw pointer into a payload is only held while an outfit or mesh builds, within one frame: retire it for the
	// rest of this frame, and free what an earlier frame's reload retired. A read or mesh in flight finishes into
	// nothing.
	static TArray<TPair<uint64, TSharedPtr<FAcItemPayload>>> Retired;
	Retired.RemoveAll([](const TPair<uint64, TSharedPtr<FAcItemPayload>>& Entry) { return Entry.Key != GFrameCounter; });
	TSharedPtr<FAcItemPayload> Payload;
	if (AcItemPayloads().RemoveAndCopyValue(Directory, Payload) && Payload)
	{
		Retired.Emplace(GFrameCounter, MoveTemp(Payload));
	}
	AcPayloadReads().Remove(Directory);
	AcMeshPreps().Remove(Directory);
	for (TPair<FObjectKey, TMap<FString, FAcItemMeshEntry>>& World : AcItemMeshesByWorld())
	{
		World.Value.Remove(Directory);
	}
	ForgetPayloadMaps(Directory);
}

void AcForgetPayloads()
{
	TSet<FString> Directories;
	AcItemPayloads().GetKeys(Directories);
	const auto Add = [&Directories](const auto& ByDirectory)
	{
		for (const auto& Entry : ByDirectory)
		{
			Directories.Add(Entry.Key);
		}
	};
	Add(AcPayloadReads());
	Add(AcMeshPreps());
	for (const TPair<FObjectKey, TMap<FString, FAcItemMeshEntry>>& World : AcItemMeshesByWorld())
	{
		Add(World.Value);
	}
	for (const FString& Directory : Directories)
	{
		AcItemReplacement::ForgetPayload(Directory);
	}
}

UStaticMesh* AcItemReplacement::FindMesh(const UObject& Owner, const FString& Directory)
{
	FAcItemMeshEntry& Entry = AcItemMeshEntry(Owner, Directory);
	if (Entry.Mesh.IsValid() || Entry.bFailed)
	{
		return Entry.Mesh.Get();
	}
	Entry = {nullptr, true};
	const FAcItemPayload* Payload = AcFindItemPayload(Directory);
	if (!Payload)
	{
		return nullptr;
	}
	FAcMeshPrepTask Running;
	FAcMeshPrep Prep = AcMeshPreps().RemoveAndCopyValue(Directory, Running) ? MoveTemp(Running.Task.GetResult())
		: AcPrepareMesh(Directory, *Payload);
	UStaticMesh* Mesh = AcCreateMesh(Owner, Directory, *Payload, Prep);
	Entry = {Mesh, Mesh == nullptr};
	return Mesh;
}

UStaticMesh* AcItemReplacement::RequestMesh(const UObject& Owner, const FString& Directory, bool& bOutPending)
{
	bOutPending = false;
	FAcItemMeshEntry& Entry = AcItemMeshEntry(Owner, Directory);
	if (Entry.Mesh.IsValid() || Entry.bFailed)
	{
		return Entry.Mesh.Get();
	}
	bool bPayloadPending = false;
	if (!RequestPayload(Directory, bPayloadPending))
	{
		bOutPending = bPayloadPending;
		Entry.bFailed = !bPayloadPending;
		return nullptr;
	}
	TMap<FString, FAcMeshPrepTask>& Preps = AcMeshPreps();
	FAcMeshPrepTask* Running = Preps.Find(Directory);
	if (!Running)
	{
		TSharedPtr<FAcItemPayload> Payload = AcItemPayloads().FindRef(Directory);
		Running = &Preps.Add(Directory, {Payload, UE::Tasks::Launch(UE_SOURCE_LOCATION, [Directory, Payload]()
		{
			return AcPrepareMesh(Directory, *Payload);
		})});
	}
	double& Spent = AcMeshCreateSecondsThisFrame();
	if (!Running->Task.IsCompleted() || Spent >= AcMeshCreateSliceSeconds)
	{
		bOutPending = true;
		return nullptr;
	}
	const double Start = FPlatformTime::Seconds();
	FAcMeshPrepTask Prepared;
	Preps.RemoveAndCopyValue(Directory, Prepared);
	FAcMeshPrep& Prep = Prepared.Task.GetResult();
	UStaticMesh* Mesh = AcCreateMesh(Owner, Directory, *Prepared.Payload, Prep);
	Entry = {Mesh, Mesh == nullptr};
	// The first creation of a frame always goes ahead; at least the time it took counts against the slice.
	Spent += FMath::Max(FPlatformTime::Seconds() - Start, 0.0);
	return Mesh;
}

// How many put-away looks a world keeps: a carried set of weapons, shields and casters swapped between, at ~5 MB of
// maps and render data each.
static constexpr int32 AcRetainedLookCount = 16;

using FAcRetainedLook = TArray<TWeakObjectPtr<UObject>>;

// The retained looks by world, oldest first. Their objects are held by the world's ExtraReferencedObjects, so they
// go with it.
static TMap<FObjectKey, TArray<FAcRetainedLook>>& AcRetainedLooksByWorld()
{
	static TMap<FObjectKey, TArray<FAcRetainedLook>> LooksByWorld;
	return LooksByWorld;
}

void AcItemReplacement::RetainLook(const UObject& Owner, TConstArrayView<UObject*> Look)
{
	UWorld* World = Owner.GetWorld();
	if (!World || Look.IsEmpty())
	{
		return;
	}
	TMap<FObjectKey, TArray<FAcRetainedLook>>& LooksByWorld = AcRetainedLooksByWorld();
	const FObjectKey WorldKey(World);
	if (!LooksByWorld.Contains(WorldKey))
	{
		for (auto It = LooksByWorld.CreateIterator(); It; ++It)
		{
			if (!It.Key().ResolveObjectPtr())
			{
				It.RemoveCurrent();
			}
		}
	}
	TArray<FAcRetainedLook>& Looks = LooksByWorld.FindOrAdd(WorldKey);
	const auto Release = [World](const FAcRetainedLook& Retained)
	{
		for (const TWeakObjectPtr<UObject>& Object : Retained)
		{
			if (UObject* Live = Object.Get())
			{
				World->ExtraReferencedObjects.RemoveSingle(Live);
			}
		}
	};
	// The same look put away again moves to the newest place.
	const int32 Existing = Looks.IndexOfByPredicate([Look](const FAcRetainedLook& Retained)
	{
		if (Retained.Num() != Look.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < Look.Num(); ++Index)
		{
			if (Retained[Index].Get() != Look[Index])
			{
				return false;
			}
		}
		return true;
	});
	if (Existing != INDEX_NONE)
	{
		Release(Looks[Existing]);
		Looks.RemoveAt(Existing);
	}
	FAcRetainedLook& Retained = Looks.AddDefaulted_GetRef();
	for (UObject* Object : Look)
	{
		Retained.Add(Object);
		if (Object)
		{
			World->ExtraReferencedObjects.Add(Object);
		}
	}
	while (Looks.Num() > AcRetainedLookCount)
	{
		Release(Looks[0]);
		Looks.RemoveAt(0);
	}
}
