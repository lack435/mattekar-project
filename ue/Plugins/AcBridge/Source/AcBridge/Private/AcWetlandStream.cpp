#include "AcWetlandStream.h"
#include "AcRegionalPageFile.h"
#include "AcRegionalScenery.h"
#include "AcRegionalSceneryData.h"
#include "AcRuntimeTexture.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"
#include "Math/RotationMatrix.h"
#include "Misc/Compression.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"

static constexpr int32 WetlandMeshCount = 25;
static constexpr int32 FieldSide = 272;

static FSoftObjectPath WetlandAsset(const FString& Directory, const FString& Name)
{
	return FSoftObjectPath(Directory / Name + TEXT(".") + Name);
}

bool FAcWetlandStream::Open()
{
	const FString Path = FPaths::ProjectContentDir() / TEXT("Mattekar/Rendition/BiomeWetland/banks.acwl");
	uint32 Magic = 0;
	File = FAcRegionalPageFile::Open(Path, Magic);
	if (!File || Magic != 0x32574341)
	{
		UE_LOG(LogTemp, Warning, TEXT("Missing or invalid wetland tier: %s"), *Path);
		return false;
	}
	FArchive& Reader = File->GetArchive();
	while (Reader.Tell() < Reader.TotalSize())
	{
		FPage Page;
		uint16 Word = 0;
		Reader << Word << Page.Site << Page.OffsetMetres.X << Page.OffsetMetres.Y << Page.BankBytes
			<< Page.FloorBytes << Page.FloodBytes << Page.GrassBytes << Page.Count;
		Page.Offset = Reader.Tell();
		const int64 End = int64(Page.Offset) + Page.BankBytes + Page.FloorBytes + Page.FloodBytes +
			Page.GrassBytes + int64(Page.Count)*17;
		if (Reader.IsError() || Page.Site > 1 || Page.OffsetMetres.ContainsNaN() || !Page.BankBytes ||
			((Page.Site == 0) != (Page.FloorBytes > 0)) || ((Page.Site == 0) != (Page.FloodBytes > 0)) ||
			End > Reader.TotalSize() || Pages.Contains(Word))
		{
			return false;
		}
		Pages.Add(Word, Page);
		Reader.Seek(End);
	}
	const FString Root = TEXT("/Game/Mattekar/Rendition/WorldArt/Wetland");
	const TCHAR* Species[] = {TEXT("Sedge"), TEXT("Runner"), TEXT("Reed"), TEXT("Leaf"), TEXT("Branch"), TEXT("Swath")};
	const int32 Styles[] = {4, 8, 4, 4, 1, 4};
	for (int32 Kind = 0; Kind < UE_ARRAY_COUNT(Styles); ++Kind)
	{
		for (int32 Style = 0; Style < Styles[Kind]; ++Style)
		{
			KitPaths.Add(WetlandAsset(Root / TEXT("Kit"), FString::Printf(TEXT("SM_Wetland%s%d"), Species[Kind], Style)));
		}
	}
	for (const TCHAR* Quality : {TEXT("Off"), TEXT("Low"), TEXT("High"), TEXT("Ultra")})
	{
		for (const TCHAR* Family : {TEXT("Common"), TEXT("NoVolcanic"), TEXT("Volcanic")})
		{
			const bool bVolcanic = FCString::Strcmp(Family, TEXT("Volcanic")) == 0;
			const FString NativeSuffix = bVolcanic ? FString::Printf(TEXT("_%s"), Quality) : FString::Printf(TEXT("_%s_%s"), Family, Quality);
			const FString Suffix = FString::Printf(TEXT("_%s_%s"), Family, Quality);
			KitPaths.Add(WetlandAsset(TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants"), TEXT("MI_AcSurfaceTerrain") + NativeSuffix));
			KitPaths.Add(WetlandAsset(Root / TEXT("Shared"), TEXT("MI_WetlandMarsh") + Suffix));
			KitPaths.Add(WetlandAsset(Root / TEXT("Shared"), TEXT("MI_WetlandGrass") + Suffix));
		}
	}
	return true;
}

UAcRegionalSceneryData* FAcWetlandStream::Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, const FPage& Page, const FDecodedPage& Decoded) const
{
	const TArray<uint8>& Bytes = Decoded.Bytes;
	UAcRegionalSceneryData* Region = NewObject<UAcRegionalSceneryData>(&Owner);
	const uint8* Data = Bytes.GetData();
	Region->WetlandBank = FAcRuntimeTexture::CreateLinearField(Decoded.Bank, FieldSide);
	Data += Page.BankBytes;
	if (Page.FloorBytes)
	{
		Region->WetlandFloor = FAcRuntimeTexture::CreateLinearField(Decoded.Floor, FieldSide);
		Data += Page.FloorBytes;
		Region->WetlandFlood = FAcRuntimeTexture::CreateLinearField(Decoded.Flood, FieldSide);
		Data += Page.FloodBytes;
	}
	if (!Region->WetlandBank || (Page.FloorBytes && (!Region->WetlandFloor || !Region->WetlandFlood)))
	{
		return nullptr;
	}
	Region->WetlandPage = FLinearColor(Page.OffsetMetres.X, Page.OffsetMetres.Y, 1.f/204.f, 1.f);
	// Feed the shader the same stable coordinate frame used to encode the tile.
	Region->WetlandChartOrigin = FLinearColor(((Word >> 8)*192.f - 6.f - Page.OffsetMetres.X)*100.f,
		(-(float(Word & 255)+1.f)*192.f - 6.f - Page.OffsetMetres.Y)*100.f, 0.f);
	if (Page.GrassBytes)
	{
		TArray<uint8>& Exclusion = Region->GrassMasks.Add(Word).Exclusion;
		Exclusion.SetNumUninitialized(128*128);
		if (!FCompression::UncompressMemory(NAME_Zlib, Exclusion.GetData(), Exclusion.Num(), Data, Page.GrassBytes))
		{
			return nullptr;
		}
	}
	for (int32 Index = WetlandMeshCount; Index < KitPaths.Num(); Index += 3)
	{
		UMaterialInterface* Native = Cast<UMaterialInterface>(KitPaths[Index].ResolveObject());
		UMaterialInterface* Variant = Cast<UMaterialInterface>(KitPaths[Index+1+Page.Site].ResolveObject());
		if (!Native || !Variant)
		{
			return nullptr;
		}
		Region->TerrainVariants.Add(Native, Variant);
	}
	FAcRegionalSceneryCell& Cell = Region->Cells.AddDefaulted_GetRef();
	Cell.Landblocks.Add(Word);
	Cell.OriginCm = FVector((Word >> 8)*19200., -double(Word & 255)*19200., 0.);
	FMemoryReader Reader(Bytes);
	Reader.Seek(Page.GetFieldBytes());
	TMap<uint8, int32> Groups;
	for (uint32 Index = 0; Index < Page.Count; ++Index)
	{
		uint8 Slot = 0;
		uint16 East = 0, North = 0, Yaw = 0, Size = 0;
		int16 SlopeX = 0, SlopeY = 0;
		float Height = 0.f;
		Reader << Slot << East << North << Height << SlopeX << SlopeY << Yaw << Size;
		if (Slot >= WetlandMeshCount || East > 38400 || North > 38400 || !FMath::IsFinite(Height) || !Size)
		{
			return nullptr;
		}
		int32* GroupIndex = Groups.Find(Slot);
		const bool bSedge = Slot < 4, bRunner = Slot >= 4 && Slot < 12, bSwath = Slot >= 21;
		if (!GroupIndex)
		{
			UStaticMesh* Mesh = Cast<UStaticMesh>(KitPaths[Slot].ResolveObject());
			if (!Mesh)
			{
				return nullptr;
			}
			GroupIndex = &Groups.Add(Slot, Cell.Groups.Num());
			FAcRegionalMeshGroup& Group = Cell.Groups.AddDefaulted_GetRef();
			Group.Mesh = Mesh;
			Group.CullDistanceCm = bSedge ? 14000 : 8500;
			Group.bCastShadow = bSedge || Slot == 20;
			Group.bCastContactShadow = false;
			Group.bRootedWind = bSedge || bRunner || bSwath;
			Group.bGrassFiber = bSwath;
			// Runners and loose reeds/leaves lie on the soil. Slot 20 is raised driftwood.
			Group.bLowGroundCover = bRunner || (Slot >= 12 && Slot < 20);
		}
		const double Angle = Yaw*(UE_DOUBLE_TWO_PI/65536.);
		const double X = FMath::Cos(Angle), Y = FMath::Sin(Angle);
		const double Dx = SlopeX/4096., Dy = SlopeY/4096.;
		const FQuat Rotation = FRotationMatrix::MakeFromXZ(FVector(X,Y,Dx*X+Dy*Y), FVector(-Dx,-Dy,1.)).ToQuat();
		const FVector Shape = bSedge ? FVector(1.77,1.68,1.44) : bRunner ? FVector(1.35,1.2,.89) :
			Slot < 16 ? FVector(1.36,1.30,.94) : Slot < 20 ? FVector(1.05,.93,.69) :
			Slot == 20 ? FVector(.33,.29,.25) : FVector::OneVector;
		const double Lift = bSedge ? -.55 : bRunner ? .04 : bSwath ? -.25 : Slot == 20 ? -.48 : .18;
		Cell.Groups[*GroupIndex].Instances.Emplace(Rotation, FVector(East*.5,North*-.5,Height+Lift), Shape*(Size/4096.));
	}
	return Region;
}

FSoftObjectPath FAcWetlandStream::FindGround(uint32 Word, const FSoftObjectPath& Native) const
{
	const FPage* Page = Pages.Find(Word);
	for (int32 Index = WetlandMeshCount; Page && Index + 2 < KitPaths.Num(); Index += 3)
	{
		if (KitPaths[Index] == Native)
		{
			return KitPaths[Index + 1 + Page->Site];
		}
	}
	return FSoftObjectPath();
}

bool FAcWetlandStream::IsPending(uint32 Word) const
{
	const FPage* Page = Pages.Find(Word);
	return Page && Page->GrassBytes && !Page->Installed.IsValid() && !Page->bFailed;
}

void FAcWetlandStream::Update(UAcRegionalScenerySubsystem& Owner, const TSet<uint32>& Resident)
{
	bool bWanted = false;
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
		bWanted = true;
		if (Page.Installed.IsValid() || Page.bFailed)
		{
			continue;
		}
		if (!KitLoad)
		{
			KitLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(KitPaths);
		}
		const bool bRead = File->PollPage(Page.Read, Page.Offset, Page.GetBytes(), Reads,
			[BankBytes = Page.BankBytes, FloorBytes = Page.FloorBytes, FloodBytes = Page.FloodBytes](TArray<uint8>&& Bytes)
		{
			FDecodedPage Decoded;
			if (!Bytes.IsEmpty())
			{
				const uint8* Data = Bytes.GetData();
				Decoded.Bank = FAcRuntimeTexture::DecodeLinearField(Data, BankBytes, FieldSide);
				Decoded.Floor = FAcRuntimeTexture::DecodeLinearField(Data + BankBytes, FloorBytes, FieldSide);
				Decoded.Flood = FAcRuntimeTexture::DecodeLinearField(Data + BankBytes + FloorBytes, FloodBytes, FieldSide);
			}
			Decoded.Bytes = MoveTemp(Bytes);
			return Decoded;
		});
		if (!bRead || Budget == 0 || (KitLoad && !KitLoad->HasLoadCompleted()))
		{
			continue;
		}
		--Budget;
		const FDecodedPage Decoded = MoveTemp(Page.Read.GetResult());
		Page.Read = {};
		if (UAcRegionalSceneryData* Region = Decoded.Bytes.IsEmpty() ? nullptr : Realize(Owner, Word, Page, Decoded))
		{
			Owner.AddRegion(*Region);
			Page.Installed = Region;
		}
		else
		{
			Page.bFailed = true;
			UE_LOG(LogTemp, Warning, TEXT("Could not realize wetland landblock %04X"), Word);
		}
	}
	if (!bWanted)
	{
		KitLoad.Reset();
	}
}
