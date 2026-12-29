#include "AcCanyonStream.h"
#include "AcCanyonRelief.h"
#include "AcGroundWindow.h"
#include "AcRegionalScenery.h"
#include "AcRegionalSceneryData.h"
#include "AcWorldStreamerHelpers.h"
#include "Async/Async.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"
#include "UObject/UObjectGlobals.h"

static constexpr TCHAR CanyonRoot[] = TEXT("/Game/Mattekar/Rendition/WorldArt/NorthernDirelands");
static const FVector CanyonOriginCm(595200.0, -2438400.0, 0.0);
static constexpr const TCHAR* CanyonKindNames[] = {
	TEXT("gold"), TEXT("olive"), TEXT("sage"), TEXT("rust"), TEXT("rosette"), TEXT("wood"),
	TEXT("lichen"), TEXT("gravel"), TEXT("grass"), TEXT("chips")
};
/** The two rocks the cliffs wear. */
static constexpr TCHAR CanyonPlateRock[] = TEXT("3");
static constexpr TCHAR CanyonCliffRock[] = TEXT("N4");
static constexpr const TCHAR* CanyonFieldNames[] = {TEXT("CanyonPaint"), TEXT("CanyonBanks"), TEXT("CanyonWeight")};
static constexpr const TCHAR* CanyonTerrainLevels[] = {TEXT("Off"), TEXT("Low"), TEXT("High"), TEXT("Ultra")};

static FString CanyonNativeTerrainPath(bool bVolcanic, const TCHAR* Level)
{
	return FString::Printf(TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_%s_%s"),
		bVolcanic ? TEXT("Common") : TEXT("NoVolcanic"), Level);
}

static FString CanyonTerrainPath(bool bVolcanic, const TCHAR* Level)
{
	return FString::Printf(TEXT("%s/Shared/MI_Terrain_%s%s"), CanyonRoot, bVolcanic ? TEXT("") : TEXT("NoVolcanic_"), Level);
}

static FString CanyonRockPath(const TCHAR* Suffix)
{
	return FString::Printf(TEXT("%s/Shared/MI_Rock_%s"), CanyonRoot, Suffix);
}

static FString CanyonGrassMaterialPath()
{
	return FString::Printf(TEXT("%s/Kit/M_grass_0_0"), CanyonRoot);
}

/** Group is a kind * 16 + a variant. */
static FString CanyonMeshPath(int32 Group, int32 Part)
{
	return static_cast<EAcCanyonKind>(Group / 16) == EAcCanyonKind::Grass
		? TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgDryGrass")
		: FString::Printf(TEXT("%s/Kit/SM_%s_%d_%d"), CanyonRoot, CanyonKindNames[Group / 16], Group % 16, Part);
}

static int32 CountCanyonMeshParts(int32 Group)
{
	return static_cast<EAcCanyonKind>(Group / 16) <= EAcCanyonKind::Rust ? 2 : 1;
}

bool FAcCanyonStream::Open()
{
	Tier = MakeShared<FAcCanyonTier>();
	return Tier->Open(FPaths::ProjectContentDir() / TEXT("Mattekar/Rendition/BiomeCanyon/northern_direlands.accn"));
}

TArray<FSoftObjectPath> FAcCanyonStream::ListReliefMaterials()
{
	TArray<FSoftObjectPath> Materials;
	for (const TCHAR* Suffix : {CanyonPlateRock, CanyonCliffRock})
	{
		const FString Package = CanyonRockPath(Suffix);
		Materials.Emplace(Package + TEXT(".") + FPaths::GetBaseFilename(Package));
	}
	return Materials;
}

FSoftObjectPath FAcCanyonStream::FindGround(uint32 Word, const FSoftObjectPath& Native) const
{
	const auto AsObject = [](const FString& Package)
	{
		return FSoftObjectPath(Package + TEXT(".") + FPaths::GetBaseFilename(Package));
	};
	if (Covers(Word))
	{
		for (const TCHAR* Level : CanyonTerrainLevels)
		{
			for (const bool bVolcanic : {true, false})
			{
				if (AsObject(CanyonNativeTerrainPath(bVolcanic, Level)) == Native)
				{
					return AsObject(CanyonTerrainPath(bVolcanic, Level));
				}
			}
		}
	}
	return FSoftObjectPath();
}

bool FAcCanyonStream::IsPending(uint32 Word) const
{
	return Tier->Contains(Word) && !Installed.Contains(Word) && !Failed.Contains(Word);
}

void FAcCanyonStream::Clear(UAcRegionalScenerySubsystem& Owner)
{
	for (const auto& Entry : Installed)
	{
		if (UAcRegionalSceneryData* Region = Entry.Value.Get())
		{
			Owner.RemoveRegion(*Region);
		}
	}
	Installed.Reset();
	Loads.Reset();
	Kits.Reset();
	Failed.Reset();
}

bool FAcCanyonStream::IsKitLoaded(uint32 Word, const FPrepared& Prepared)
{
	if (const TSharedPtr<FStreamableHandle>* Kit = Kits.Find(Word))
	{
		// What could not be loaded, Realize finds out.
		return !Kit->IsValid() || !(*Kit)->IsLoadingInProgress();
	}
	TArray<FSoftObjectPath> Assets;
	const auto Add = [&Assets](const FString& Package)
	{
		Assets.Emplace(FString::Printf(TEXT("%s.%s"), *Package, *FPaths::GetBaseFilename(Package)));
	};
	for (const TCHAR* Level : CanyonTerrainLevels)
	{
		for (const bool bVolcanic : {true, false})
		{
			Add(CanyonNativeTerrainPath(bVolcanic, Level));
			Add(CanyonTerrainPath(bVolcanic, Level));
		}
	}
	for (const TCHAR* Suffix : {TEXT("4"), CanyonPlateRock, CanyonCliffRock})
	{
		Add(CanyonRockPath(Suffix));
	}
	Add(CanyonGrassMaterialPath());
	for (const TPair<int32, TArray<FTransform>>& Group : Prepared.Groups)
	{
		for (int32 Part = 0; Part < CountCanyonMeshParts(Group.Key); ++Part)
		{
			Add(CanyonMeshPath(Group.Key, Part));
		}
	}
	Kits.Add(Word, UAssetManager::GetStreamableManager().RequestAsyncLoad(MoveTemp(Assets)));
	return false;
}

void FAcCanyonStream::ApplyFields(UMaterialInstanceDynamic& Material, const UAcRegionalSceneryData& Region)
{
	if (Region.CanyonFields.Num() == UE_ARRAY_COUNT(CanyonFieldNames))
	{
		for (int32 Index = 0; Index < Region.CanyonFields.Num(); ++Index)
		{
			Material.SetTextureParameterValue(CanyonFieldNames[Index], Region.CanyonFields[Index]);
		}
		Material.SetVectorParameterValue(TEXT("CanyonFieldBounds"), Region.CanyonFieldBounds);
	}
}

UAcRegionalSceneryData* FAcCanyonStream::Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, FPrepared& Prepared)
{
	UAcRegionalSceneryData* Region = NewObject<UAcRegionalSceneryData>(&Owner);
	Region->MaterialOriginCm = CanyonOriginCm;
	FAcRegionalSceneryCell& Cell = Region->Cells.AddDefaulted_GetRef();
	Cell.OriginCm = FVector((Word >> 8) * 19200.0, -(double(Word & 255) + 1.0) * 19200.0, 0.0);
	Cell.Landblocks.Add(Word);
	Region->GrassMasks.Add(Word).Exclusion = MoveTemp(Prepared.Grass);
	const FVector Relative = (Cell.OriginCm - CanyonOriginCm) * 0.01;
	constexpr int32 Width = FAcCanyonTile::Resolution + 4;
	Region->CanyonFieldBounds = FLinearColor(Relative.X - 3.0, Relative.Y - 3.0, Width * 1.5f, Width * 1.5f);
	for (const TArray<uint8>* Pixels : {&Prepared.Fields.Paint, &Prepared.Fields.Banks, &Prepared.Fields.Weight})
	{
		UTexture2D* Texture = AcWorldStreamerPrivate::MakeControlTexture(Width, Pixels->GetData(), Pixels->Num() / (Width * Width), false);
		if (!Texture)
		{
			return nullptr;
		}
		Region->CanyonFields.Add(Texture);
	}
	for (const TCHAR* Level : CanyonTerrainLevels)
	{
		for (const bool bVolcanic : {true, false})
		{
			UMaterialInterface* Original = LoadObject<UMaterialInterface>(nullptr, *CanyonNativeTerrainPath(bVolcanic, Level));
			UMaterialInterface* Variant = LoadObject<UMaterialInterface>(nullptr, *CanyonTerrainPath(bVolcanic, Level));
			if (!Original || !Variant)
			{
				return nullptr;
			}
			Region->TerrainVariants.Add(Original, Variant);
		}
	}
	const FVector FrameOffset = FVector(Owner.GetWorld()->OriginLocation) - CanyonOriginCm;
	auto Rock = [&](const TCHAR* Suffix)
	{
		UMaterialInterface* Template = LoadObject<UMaterialInterface>(nullptr, *CanyonRockPath(Suffix));
		UMaterialInstanceDynamic* Material = Template ? UMaterialInstanceDynamic::Create(Template, Region) : nullptr;
		if (Material)
		{
			ApplyFields(*Material, *Region);
			Material->SetVectorParameterValue(TEXT("FrameOffset"), FLinearColor(FrameOffset.X, FrameOffset.Y, FrameOffset.Z, 1.0f));
			Region->DetailFrameMaterials.Add(Material);
		}
		return Material;
	};
	UMaterialInstanceDynamic* Chips = Rock(TEXT("4"));
	if (Prepared.Relief && !Prepared.Relief->IsEmpty())
	{
		Region->CanyonPlateMaterial = Rock(CanyonPlateRock);
		Region->CanyonCliffMaterial = Rock(CanyonCliffRock);
		if (!Region->CanyonPlateMaterial || !Region->CanyonCliffMaterial)
		{
			return nullptr;
		}
		Region->CanyonRelief = MoveTemp(Prepared.Relief);
	}
	if (!Chips)
	{
		return nullptr;
	}
	for (auto& Entry : Prepared.Groups)
	{
		const EAcCanyonKind Kind = static_cast<EAcCanyonKind>(Entry.Key / 16);
		const bool bShrub = Kind <= EAcCanyonKind::Rust;
		for (int32 Part = 0; Part < CountCanyonMeshParts(Entry.Key); ++Part)
		{
			UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *CanyonMeshPath(Entry.Key, Part));
			if (!Mesh)
			{
				return nullptr;
			}
			FAcRegionalMeshGroup& Group = Cell.Groups.AddDefaulted_GetRef();
			Group.Mesh = Mesh;
			if (Kind == EAcCanyonKind::Grass)
			{
				Group.Materials.Add(LoadObject<UMaterialInterface>(nullptr, *CanyonGrassMaterialPath()));
			}
			else if (Kind == EAcCanyonKind::Chips)
			{
				Group.Materials.Add(Chips);
			}
			Group.CullDistanceCm = bShrub ? (Part == 0 ? 45000 : 8000) : 22000;
			if (Kind == EAcCanyonKind::Gravel) { Group.CullDistanceCm = 31000; }
			if (Kind == EAcCanyonKind::Chips) { Group.CullDistanceCm = 14000; }
			if (Kind == EAcCanyonKind::Grass) { Group.CullDistanceCm = 16000; }
			if (bShrub && Part == 0)
			{
				Group.Instances = Entry.Value;
			}
			else
			{
				Group.Instances = MoveTemp(Entry.Value);
			}
		}
	}
	return Region;
}

void FAcCanyonStream::Update(UAcRegionalScenerySubsystem& Owner, const UAcWorldStreamer& Streamer,
	const TSet<uint32>& Resident, uint32 PlayerWord)
{
	for (auto It = Installed.CreateIterator(); It; ++It)
	{
		if (!Resident.Contains(It.Key()))
		{
			if (UAcRegionalSceneryData* Region = It.Value().Get())
			{
				Owner.RemoveRegion(*Region);
			}
			It.RemoveCurrent();
		}
	}
	for (auto It = Loads.CreateIterator(); It; ++It)
	{
		if (!It.Value().IsReady())
		{
			continue;
		}
		const uint32 Word = It.Key();
		const TSharedPtr<FPrepared> Result = It.Value().Get();
		if (AcGroundWindow::IsScene() && Result && Resident.Contains(Word) && !IsKitLoaded(Word, *Result))
		{
			continue;
		}
		It.RemoveCurrent();
		// Held until what is realized below refers to it.
		TSharedPtr<FStreamableHandle> Kit;
		Kits.RemoveAndCopyValue(Word, Kit);
		if (Resident.Contains(Word))
		{
			if (UAcRegionalSceneryData* Region = Result ? Realize(Owner, Word, *Result) : nullptr)
			{
				Owner.AddRegion(*Region);
				Installed.Add(Word, Region);
			}
			else
			{
				UE_LOG(LogTemp, Warning, TEXT("Could not realize Northern Direlands landblock %04X"), Word);
				Failed.Add(Word);
			}
			break;
		}
	}
	if (Loads.Num() >= 4)
	{
		return;
	}
	TArray<uint32> Wanted;
	for (uint32 Word : Resident)
	{
		if (IsPending(Word) && !Loads.Contains(Word))
		{
			Wanted.Add(Word);
		}
	}
	const auto Distance = [PlayerWord](uint32 Word)
	{
		return FMath::Square(int32(Word >> 8) - int32(PlayerWord >> 8))
			+ FMath::Square(int32(Word & 255) - int32(PlayerWord & 255));
	};
	if (!Wanted.IsEmpty())
	{
		// Ground stands farther out than its cliffs do.
		Owner.RequestReliefPipelines();
	}
	Wanted.Sort([&Distance](uint32 A, uint32 B) { return Distance(A) < Distance(B); });
	for (uint32 Word : Wanted)
	{
		FAcCanyonGround Ground;
		if (!Ground.Load(Streamer, Word))
		{
			continue;
		}
		Loads.Add(Word, Async(EAsyncExecution::ThreadPool, [Archive = Tier, Word, Ground]()
		{
			TSharedPtr<FPrepared> Result = MakeShared<FPrepared>();
			FAcCanyonTile Source;
			if (!Archive->Read(Word, Source) || !Archive->ReadFieldsWithBorder(Word, Source, Result->Fields))
			{
				return TSharedPtr<FPrepared>();
			}
			Result->Relief = MakeShared<FAcCanyonRelief>();
			Result->Relief->Build(Word, Ground, Source, Result->Fields);
			Result->Grass = AcCanyonGrassExclusion(Source);
			for (const FAcCanyonPlacement& Placement : Source.Placements)
			{
				FTransform Transform = FTransform::Identity;
				if (Ground.Fit(Placement, Transform))
				{
					Result->Groups.FindOrAdd(int32(Placement.Kind) * 16 + Placement.Variant).Add(Transform);
				}
			}
			return Result;
		}));
		if (Loads.Num() >= 4)
		{
			break;
		}
	}
}
