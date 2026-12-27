#include "AcTundraStream.h"
#include "AcRegionalPageFile.h"
#include "AcRegionalScenery.h"
#include "AcRegionalSceneryData.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"
#include "Materials/MaterialInterface.h"
#include "Math/RotationMatrix.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"

static constexpr const TCHAR* TundraMeshes[] = {
	TEXT("SM_TundraEmbeddedSlate"), TEXT("SM_TundraScreeCluster"), TEXT("SM_TundraLooseGravel"),
	TEXT("SM_TundraJuniperMat"), TEXT("SM_TundraRibbonGrass"), TEXT("SM_TundraCushionGrass"),
	TEXT("SM_TundraForkedLichen"), TEXT("SM_TundraPaleLichen"), TEXT("SM_TundraBranchLichen"),
	TEXT("SM_TundraPocketWillow"), TEXT("SM_TundraPocketThicket"), TEXT("SM_TundraMossMat"),
	TEXT("SM_TundraTrailingWillow"), TEXT("SM_TundraHollowSedge"), TEXT("SM_TundraFloweringCotton")
};
static constexpr int32 FirstCoverMesh = 6;

static FSoftObjectPath TundraAssetPath(const FString& Folder, const FString& Name)
{
	return FSoftObjectPath(FString::Printf(TEXT("%s/%s.%s"), *Folder, *Name, *Name));
}

bool FAcTundraStream::Open()
{
	const FString Path = FPaths::ProjectContentDir() / TEXT("Mattekar/Rendition/BiomeTundra/outcrops.actu");
	uint32 Magic = 0;
	// The nightly checks the 32-byte recipe and world source identity in the header.
	File = FAcRegionalPageFile::Open(Path, Magic);
	const bool bHasCover = Magic == 0x32544341u;
	if (!File || (!bHasCover && Magic != 0x31544341u))
	{
		UE_LOG(LogTemp, Warning, TEXT("Missing or invalid tundra outcrop tier: %s"), *Path);
		return false;
	}
	FArchive& Reader = File->GetArchive();
	while (Reader.Tell() < Reader.TotalSize())
	{
		uint16 Word = 0;
		uint16 Count = 0;
		uint32 MaskSize = 0;
		uint32 PaintSize = 0;
		uint32 CoverCount = 0;
		FPage Page;
		Reader << Word << Page.MaterialOrigin.X << Page.MaterialOrigin.Y << Count << MaskSize;
		if (bHasCover)
		{
			Reader << PaintSize << CoverCount;
		}
		const int64 End = Reader.Tell() + MaskSize + PaintSize + int64(Count) * 41 + int64(CoverCount) * 17;
		if (Reader.IsError() || End > Reader.TotalSize() || (!MaskSize && !PaintSize) ||
			(Count && !MaskSize) || (CoverCount && !PaintSize) || Pages.Contains(Word))
		{
			return false;
		}
		Page.MaskOffset = Reader.Tell();
		Page.MaskSize = MaskSize;
		Page.PaintSize = PaintSize;
		Page.CoverCount = CoverCount;
		Page.PieceCount = Count;
		Pages.Add(Word, Page);
		Reader.Seek(End);
	}
	const FString Root = TEXT("/Game/Mattekar/Rendition/WorldArt/Tundra");
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(TundraMeshes); ++Index)
	{
		KitPaths.Add(TundraAssetPath(Index < 3 || Index >= FirstCoverMesh ? Root / TEXT("Kit") : TEXT("/Game/Mattekar/Rendition/Biome/P2"), TundraMeshes[Index]));
	}
	for (const TCHAR* Quality : {TEXT("Off"), TEXT("Low"), TEXT("High"), TEXT("Ultra")})
	{
		for (const TCHAR* Family : {TEXT("Common"), TEXT("NoVolcanic")})
		{
			const FString Suffix = FString::Printf(TEXT("%s_%s"), Family, Quality);
			KitPaths.Add(TundraAssetPath(TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants"), TEXT("MI_AcSurfaceTerrain_") + Suffix));
			KitPaths.Add(TundraAssetPath(Root / TEXT("Shared"), TEXT("MI_TundraTerrain_") + Suffix));
			KitPaths.Add(TundraAssetPath(Root / TEXT("Shared"), TEXT("MI_TundraPaint_") + Suffix));
		}
	}
	return true;
}

UAcRegionalSceneryData* FAcTundraStream::Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, const FPage& Page, const TArray<uint8>& Bytes)
{
	UAcRegionalSceneryData* Region = NewObject<UAcRegionalSceneryData>(&Owner);
	Region->MaterialOriginCm = Page.MaterialOrigin;
	if (Page.MaskSize)
	{
		Region->TundraContactMask = FImageUtils::ImportBufferAsTexture2D(
			TArrayView64<const uint8>(Bytes.GetData(), Page.MaskSize));
		if (!Region->TundraContactMask || Region->TundraContactMask->GetSizeX() != 128 || Region->TundraContactMask->GetSizeY() != 128)
		{
			return nullptr;
		}
	}
	if (Page.PaintSize)
	{
		Region->TundraSlatePaint = FImageUtils::ImportBufferAsTexture2D(
			TArrayView64<const uint8>(Bytes.GetData() + Page.MaskSize, Page.PaintSize));
		if (!Region->TundraSlatePaint || Region->TundraSlatePaint->GetSizeX() != 130 || Region->TundraSlatePaint->GetSizeY() != 130)
		{
			return nullptr;
		}
	}
	for (int32 Index = UE_ARRAY_COUNT(TundraMeshes); Index < KitPaths.Num(); Index += 3)
	{
		UMaterialInterface* Native = Cast<UMaterialInterface>(KitPaths[Index].ResolveObject());
		UMaterialInterface* Variant = Cast<UMaterialInterface>(KitPaths[Index + (Page.PaintSize ? 2 : 1)].ResolveObject());
		if (!Native || !Variant)
		{
			return nullptr;
		}
		Region->TerrainVariants.Add(Native, Variant);
	}
	FAcRegionalSceneryCell& Cell = Region->Cells.AddDefaulted_GetRef();
	Cell.Landblocks.Add(Word);
	Cell.OriginCm = FVector((Word >> 8) * 19200.0, -double(Word & 255) * 19200.0, 0.0);
	FMemoryReader Reader(Bytes);
	Reader.Seek(Page.GetImageBytes());
	TMap<uint8, int32> Groups;
	for (int32 Index = 0; Index < Page.PieceCount; ++Index)
	{
		uint8 MeshIndex = 0;
		FVector3f Position = FVector3f::ZeroVector;
		FVector3f Forward = FVector3f::ZeroVector;
		FVector3f Up = FVector3f::ZeroVector;
		float Scale = 0.0f;
		Reader << MeshIndex << Position.X << Position.Y << Position.Z << Forward.X << Forward.Y << Forward.Z
			<< Up.X << Up.Y << Up.Z << Scale;
		if (MeshIndex >= FirstCoverMesh || Position.ContainsNaN() || Forward.ContainsNaN() || Up.ContainsNaN()
			|| !FMath::IsFinite(Scale) || Scale <= 0 || FVector3f::CrossProduct(Forward, Up).IsNearlyZero())
		{
			return nullptr;
		}
		int32* GroupIndex = Groups.Find(MeshIndex);
		if (!GroupIndex)
		{
			UStaticMesh* Mesh = Cast<UStaticMesh>(KitPaths[MeshIndex].ResolveObject());
			if (!Mesh)
			{
				return nullptr;
			}
			GroupIndex = &Groups.Add(MeshIndex, Cell.Groups.Num());
			FAcRegionalMeshGroup& Group = Cell.Groups.AddDefaulted_GetRef();
			Group.Mesh = Mesh;
			Group.CullDistanceCm = 24000;
		}
		Cell.Groups[*GroupIndex].Instances.Emplace(FRotationMatrix::MakeFromXZ(FVector(Forward), FVector(Up)).ToQuat(),
			FVector(Position), FVector(Scale));
	}
	for (int32 Index = 0; Index < Page.CoverCount; ++Index)
	{
		uint8 Kind = 0;
		uint16 East = 0, North = 0, Yaw = 0, Size = 0;
		int16 SlopeX = 0, SlopeY = 0;
		float Z = 0.0f;
		Reader << Kind << East << North << Z << SlopeX << SlopeY << Yaw << Size;
		const int32 MeshIndex = FirstCoverMesh + Kind;
		if (MeshIndex >= UE_ARRAY_COUNT(TundraMeshes) || !Size || !FMath::IsFinite(Z) || East > 38400 || North > 38400)
		{
			return nullptr;
		}
		int32* GroupIndex = Groups.Find(MeshIndex);
		if (!GroupIndex)
		{
			UStaticMesh* Mesh = Cast<UStaticMesh>(KitPaths[MeshIndex].ResolveObject());
			if (!Mesh)
			{
				return nullptr;
			}
			GroupIndex = &Groups.Add(MeshIndex, Cell.Groups.Num());
			FAcRegionalMeshGroup& Group = Cell.Groups.AddDefaulted_GetRef();
			Group.Mesh = Mesh;
			Group.CullDistanceCm = 24000;
			Group.bCastShadow = Kind == 3 || Kind == 4 || Kind == 6;
			Group.bCastContactShadow = false;
		}
		const double Angle = Yaw * (UE_DOUBLE_TWO_PI / 65536.0);
		const double X = FMath::Cos(Angle), Y = FMath::Sin(Angle);
		const double Dx = SlopeX / 4096.0, Dy = SlopeY / 4096.0;
		const FQuat Rotation = FRotationMatrix::MakeFromXZ(FVector(X, -Y, Dx*X + Dy*Y), FVector(-Dx, Dy, 1)).ToQuat();
		const double Scale = Size / 4096.0;
		const double Height = Cell.Groups[*GroupIndex].bCastShadow ? 0.68 : 0.85;
		Cell.Groups[*GroupIndex].Instances.Emplace(Rotation, FVector(East * 0.5, North * -0.5, Z), FVector(Scale, Scale, Scale * Height));
	}
	return Region;
}

FSoftObjectPath FAcTundraStream::FindGround(uint32 Word, const FSoftObjectPath& Native) const
{
	const FPage* Page = Pages.Find(Word);
	for (int32 Index = UE_ARRAY_COUNT(TundraMeshes); Page && Index + 2 < KitPaths.Num(); Index += 3)
	{
		if (KitPaths[Index] == Native)
		{
			return KitPaths[Index + (Page->PaintSize ? 2 : 1)];
		}
	}
	return FSoftObjectPath();
}

bool FAcTundraStream::IsPending(uint32 Word) const
{
	const FPage* Page = Pages.Find(Word);
	return Page && !Page->Installed.IsValid() && !Page->bFailed;
}

void FAcTundraStream::Clear(UAcRegionalScenerySubsystem& Owner)
{
	for (auto& [Word, Page] : Pages)
	{
		if (UAcRegionalSceneryData* Region = Page.Installed.Get())
		{
			Owner.RemoveRegion(*Region);
		}
		Page.Installed.Reset();
		Page.Read = {};
		Page.bFailed = false;
	}
	KitLoad.Reset();
}

void FAcTundraStream::Update(UAcRegionalScenerySubsystem& Owner, const TSet<uint32>& Resident)
{
	bool bKitWanted = false;
	int32 Budget = 2;
	int32 Reads = 0;
	for (auto& [Word, Page] : Pages)
	{
		if (!Resident.Contains(Word))
		{
			if (UAcRegionalSceneryData* Region = Page.Installed.Get())
			{
				Owner.RemoveRegion(*Region);
				Page.Installed.Reset();
			}
			Page.Read = {};
			continue;
		}
		bKitWanted = true;
		if (Page.Installed.IsValid() || Page.bFailed)
		{
			continue;
		}
		if (!KitLoad)
		{
			KitLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(KitPaths);
		}
		const bool bRead = File->PollPage(Page.Read, Page.MaskOffset, Page.GetBytes(), Reads);
		if (!bRead || Budget == 0 || (KitLoad && !KitLoad->HasLoadCompleted()))
		{
			continue;
		}
		--Budget;
		const TArray<uint8> Bytes = MoveTemp(Page.Read.GetResult());
		Page.Read = {};
		if (UAcRegionalSceneryData* Region = Bytes.IsEmpty() ? nullptr : Realize(Owner, Word, Page, Bytes))
		{
			Owner.AddRegion(*Region);
			Page.Installed = Region;
		}
		else
		{
			Page.bFailed = true;
			UE_LOG(LogTemp, Warning, TEXT("Could not realize tundra landblock %04X"), Word);
		}
	}
	if (!bKitWanted)
	{
		KitLoad.Reset();
	}
}
