#include "AcCanyonStream.h"
#include "AcCanyonRelief.h"
#include "AcRegionalScenery.h"
#include "AcRegionalSceneryData.h"
#include "AcWorldStreamerHelpers.h"
#include "Async/Async.h"
#include "Engine/StaticMesh.h"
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
static constexpr const TCHAR* CanyonFieldNames[] = {TEXT("CanyonPaint"), TEXT("CanyonBanks"), TEXT("CanyonWeight")};

bool FAcCanyonStream::Open()
{
	Tier = MakeShared<FAcCanyonTier>();
	return Tier->Open(FPaths::ProjectContentDir() / TEXT("Mattekar/Rendition/BiomeCanyon/northern_direlands.accn"));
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
	Failed.Reset();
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
	for (const TCHAR* Level : {TEXT("Off"), TEXT("Low"), TEXT("High"), TEXT("Ultra")})
	{
		const FString Native = FString::Printf(TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_Common_%s"), Level);
		const FString Shared = FString::Printf(TEXT("%s/Shared/MI_Terrain_%s"), CanyonRoot, Level);
		UMaterialInterface* Original = LoadObject<UMaterialInterface>(nullptr, *Native);
		UMaterialInterface* Variant = LoadObject<UMaterialInterface>(nullptr, *Shared);
		if (!Original || !Variant)
		{
			return nullptr;
		}
		Region->TerrainVariants.Add(Original, Variant);
	}
	const FVector FrameOffset = FVector(Owner.GetWorld()->OriginLocation) - CanyonOriginCm;
	auto Rock = [&](const TCHAR* Suffix)
	{
		const FString Path = FString::Printf(TEXT("%s/Shared/MI_Rock_%s"), CanyonRoot, Suffix);
		UMaterialInterface* Template = LoadObject<UMaterialInterface>(nullptr, *Path);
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
		Region->CanyonPlateMaterial = Rock(TEXT("3"));
		Region->CanyonCliffMaterial = Rock(TEXT("N4"));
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
		const int32 KindIndex = Entry.Key / 16;
		const int32 Variant = Entry.Key % 16;
		const EAcCanyonKind Kind = static_cast<EAcCanyonKind>(KindIndex);
		const bool bShrub = Kind <= EAcCanyonKind::Rust;
		for (int32 Part = 0; Part < (bShrub ? 2 : 1); ++Part)
		{
			const FString MeshPath = Kind == EAcCanyonKind::Grass ? TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgDryGrass")
				: FString::Printf(TEXT("%s/Kit/SM_%s_%d_%d"), CanyonRoot, CanyonKindNames[KindIndex], Variant, Part);
			UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *MeshPath);
			if (!Mesh)
			{
				return nullptr;
			}
			FAcRegionalMeshGroup& Group = Cell.Groups.AddDefaulted_GetRef();
			Group.Mesh = Mesh;
			if (Kind == EAcCanyonKind::Grass)
			{
				Group.Materials.Add(LoadObject<UMaterialInterface>(nullptr,
					*FString::Printf(TEXT("%s/Kit/M_grass_0_0"), CanyonRoot)));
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
		It.RemoveCurrent();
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
