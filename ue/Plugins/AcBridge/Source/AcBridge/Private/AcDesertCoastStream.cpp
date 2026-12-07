#include "AcDesertCoastStream.h"
#include "AcRegionalScenery.h"
#include "AcRegionalSceneryData.h"
#include "AcRuntimeTexture.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformFileManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"
#include "Misc/Compression.h"
#include "Misc/Crc.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"

static constexpr int32 CoastMeshCount = 24;

static FSoftObjectPath CoastKitPath(const FString& Directory, const FString& Name)
{
	return FSoftObjectPath(Directory / Name + TEXT(".") + Name);
}

bool FAcDesertCoastStream::Open()
{
	const FString Path = FPaths::ProjectContentDir() / TEXT("Mattekar/Rendition/BiomeDesertCoast/shore.acds");
	File.Reset(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Path));
	if (!File)
	{
		return false;
	}
	const int64 FileSize = File->Size();
	if (FileSize <= 40)
	{
		File.Reset();
		return false;
	}
	uint8 HeaderBytes[40] = {};
	if (!File->Read(HeaderBytes, sizeof(HeaderBytes)))
	{
		File.Reset();
		return false;
	}
	FMemoryReaderView HeaderReader(MakeArrayView(HeaderBytes, sizeof(HeaderBytes)));
	uint32 Magic = 0, Checksum = 0;
	HeaderReader << Magic;
	HeaderReader.Seek(36);
	HeaderReader << Checksum;
	const bool bDuneFields = Magic == 0x32444341;
	if (!bDuneFields && Magic != 0x31444341)
	{
		UE_LOG(LogTemp, Warning, TEXT("Invalid desert coast tier magic: %s"), *Path);
		File.Reset();
		return false;
	}
	TArray<uint8> Chunk;
	Chunk.SetNumUninitialized(1024 * 1024);
	uint32 RunningCrc = 0;
	int64 Remaining = FileSize - 40;
	while (Remaining > 0)
	{
		const int64 ToRead = FMath::Min<int64>(Remaining, Chunk.Num());
		if (!File->Read(Chunk.GetData(), ToRead))
		{
			File.Reset();
			return false;
		}
		RunningCrc = FCrc::MemCrc32(Chunk.GetData(), int32(ToRead), RunningCrc);
		Remaining -= ToRead;
	}
	if (RunningCrc != Checksum)
	{
		UE_LOG(LogTemp, Warning, TEXT("Invalid desert coast tier checksum: %s"), *Path);
		File.Reset();
		return false;
	}
	if (!File->Seek(40))
	{
		File.Reset();
		return false;
	}
	const int64 PageHeaderSize = bDuneFields ? 34 : 26;
	uint8 PageHeader[34] = {};
	while (File->Tell() < FileSize)
	{
		if (File->Tell() + PageHeaderSize > FileSize || !File->Read(PageHeader, PageHeaderSize))
		{
			File.Reset();
			Pages.Reset();
			return false;
		}
		FMemoryReaderView Reader(MakeArrayView(PageHeader, int32(PageHeaderSize)));
		FPage Page;
		uint16 Word = 0;
		Reader << Word << Page.Fields[0] << Page.Fields[1] << Page.Fields[2];
		if (bDuneFields)
		{
			Reader << Page.Fields[3] << Page.GrassBytes;
		}
		Reader << Page.StrandCount << Page.CatchCount << Page.PlacementBytes;
		const int64 FieldBytes = int64(Page.Fields[0]) + Page.Fields[1] + Page.Fields[2] + Page.Fields[3];
		Page.Offset = File->Tell();
		const int64 End = Page.Offset + FieldBytes + Page.GrassBytes + Page.PlacementBytes;
		if (Reader.IsError() || !FieldBytes || End > FileSize || Pages.Contains(Word) ||
			Page.StrandCount > 100000 || Page.CatchCount > 100000 ||
			(bool(Page.StrandCount || Page.CatchCount) != bool(Page.PlacementBytes)))
		{
			File.Reset();
			Pages.Reset();
			return false;
		}
		Pages.Add(Word, Page);
		if (!File->Seek(End))
		{
			File.Reset();
			Pages.Reset();
			return false;
		}
	}
	const FString Root = TEXT("/Game/Mattekar/Rendition/WorldArt/DesertCoast");
	// Slots use the same order as the pilot's shoreline meshes and upper beach catches.
	for (const TCHAR* Name : {TEXT("Wood0"), TEXT("Wood2"), TEXT("Wood3"), TEXT("Wood1"),
		TEXT("Frond"), TEXT("Bush"), TEXT("Grass"), TEXT("Stone0"), TEXT("Stone1"), TEXT("Stone2"),
		TEXT("Stone3"), TEXT("Stone4"), TEXT("Stone5"), TEXT("Stone6"), TEXT("Stone7"), TEXT("Stone8"),
		TEXT("Fan"), TEXT("Straw0"), TEXT("Straw1"), TEXT("Shelf")})
	{
		Kit.Add(CoastKitPath(Root / TEXT("Kit"), FString(TEXT("SM_Coast")) + Name));
	}
	for (const TCHAR* Variant : {TEXT("020005ca"), TEXT("020005cc"), TEXT("020005ce"), TEXT("020005cf")})
	{
		const FString Name = FString(TEXT("sandstone-")) + Variant;
		Kit.Add(CoastKitPath(TEXT("/Game/Mattekar/Rendition/WorldArt/DesertSandstone") / Name / TEXT("StaticMeshes"), Name));
	}
	for (const TCHAR* Quality : {TEXT("Off"), TEXT("Low"), TEXT("High"), TEXT("Ultra")})
	{
		for (const TCHAR* Family : {TEXT("Common"), TEXT("NoVolcanic"), TEXT("Volcanic")})
		{
			const bool bVolcanic = FCString::Strcmp(Family, TEXT("Volcanic")) == 0;
			const FString NativeSuffix = bVolcanic ? FString(Quality) : FString::Printf(TEXT("%s_%s"), Family, Quality);
			const FString Suffix = FString::Printf(TEXT("%s_%s"), Family, Quality);
			Kit.Add(CoastKitPath(TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants"), TEXT("MI_AcSurfaceTerrain_") + NativeSuffix));
			Kit.Add(CoastKitPath(Root / TEXT("Shared"), TEXT("MI_DesertCoast_") + Suffix));
			Kit.Add(CoastKitPath(Root / TEXT("Shared"), TEXT("MI_DesertCoastBarren_") + Suffix));
		}
	}
	return true;
}

void FAcDesertCoastStream::ApplyFields(UMaterialInstanceDynamic& Material, const UAcRegionalSceneryData& Region, uint32 Word)
{
	if (Region.CoastFields.IsEmpty())
	{
		return;
	}
	static const FName Names[] = {TEXT("CoastField"), TEXT("BluffSite"), TEXT("UpperBeach"), TEXT("DuneContact")};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Names); ++Index)
	{
		if (Region.CoastFields[Index])
		{
			Material.SetTextureParameterValue(Names[Index], Region.CoastFields[Index]);
		}
	}
	const double East = (Word >> 8) * 192.;
	const double South = -(double(Word & 255) + 1.) * 192.;
	Material.SetVectorParameterValue(TEXT("CoastPage"), FLinearColor(East * 100., South * 100., Region.CoastFields[3] ? 1.f : 0.f, 0.f));
	Material.SetVectorParameterValue(TEXT("CoastPhase"), FLinearColor(
		FMath::Fmod(East * .41 + South * .28, UE_DOUBLE_TWO_PI),
		FMath::Fmod(East * -.22 + South * .67, UE_DOUBLE_TWO_PI),
		FMath::Fmod(East * .90 + South * 2.2, UE_DOUBLE_TWO_PI), 0.f));
	Material.SetVectorParameterValue(TEXT("CoastLayers"), FLinearColor(Region.CoastFields[0] ? 1.f : 0.f,
		Region.CoastFields[1] ? 1.f : 0.f, Region.CoastFields[2] ? 1.f : 0.f, 0.f));
}

UAcRegionalSceneryData* FAcDesertCoastStream::Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, const FPage& Page) const
{
	if (!File)
	{
		return nullptr;
	}
	const int64 TotalBytes = int64(Page.Fields[0]) + Page.Fields[1] + Page.Fields[2] + Page.Fields[3] +
		Page.GrassBytes + Page.PlacementBytes;
	TArray<uint8> PageBytes;
	PageBytes.SetNumUninitialized(int32(TotalBytes));
	if (!File->Seek(Page.Offset) || !File->Read(PageBytes.GetData(), TotalBytes))
	{
		return nullptr;
	}
	UAcRegionalSceneryData* Region = NewObject<UAcRegionalSceneryData>(&Owner);
	const uint8* Data = PageBytes.GetData();
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Page.Fields); ++Index)
	{
		const uint32 Size = Page.Fields[Index];
		UTexture2D* Field = Size ? FAcRuntimeTexture::CreateLinearField(Data, Size, Index == 0 ? 516 : 260) : nullptr;
		if (Size && !Field)
		{
			return nullptr;
		}
		Region->CoastFields.Add(Field);
		Data += Size;
	}
	if (Page.GrassBytes)
	{
		TArray<uint8>& Exclusion = Region->GrassMasks.Add(Word).Exclusion;
		Exclusion.SetNumUninitialized(128 * 128);
		if (!FCompression::UncompressMemory(NAME_Zlib, Exclusion.GetData(), Exclusion.Num(), Data, Page.GrassBytes))
		{
			return nullptr;
		}
		Data += Page.GrassBytes;
	}
	for (int32 Index = CoastMeshCount; Index + 2 < Kit.Num(); Index += 3)
	{
		UMaterialInterface* Native = Cast<UMaterialInterface>(Kit[Index].ResolveObject());
		UMaterialInterface* Variant = Cast<UMaterialInterface>(Kit[Index + 1].ResolveObject());
		UMaterialInterface* MountainVariant = Cast<UMaterialInterface>(Kit[Index + 2].ResolveObject());
		if (!Native || !Variant || !MountainVariant)
		{
			return nullptr;
		}
		Region->TerrainVariants.Add(Native, Variant);
		Region->MountainTerrainVariants.Add(Native, MountainVariant);
	}
	FAcRegionalSceneryCell& Cell = Region->Cells.AddDefaulted_GetRef();
	Cell.Landblocks.Add(Word);
	Cell.OriginCm = FVector((Word >> 8) * 19200., -double(Word & 255) * 19200., 0.);
	if (!Page.PlacementBytes)
	{
		return Region;
	}
	TArray<uint8> Pieces;
	Pieces.SetNumUninitialized(Page.StrandCount * 17 + Page.CatchCount * 21);
	if (!FCompression::UncompressMemory(NAME_Zlib, Pieces.GetData(), Pieces.Num(), Data, Page.PlacementBytes))
	{
		return nullptr;
	}
	FMemoryReader Reader(Pieces);
	TMap<uint8, int32> Groups;
	for (uint32 Index = 0; Index < Page.StrandCount + Page.CatchCount; ++Index)
	{
		uint8 Slot = 0;
		uint16 East = 0, North = 0, Yaw = 0, SizeX = 0, SizeY = 0, SizeZ = 0;
		int16 SlopeX = 0, SlopeY = 0;
		float Height = 0.f;
		Reader << Slot << East << North << Height;
		const bool bStrand = Index < Page.StrandCount;
		if (bStrand)
		{
			if (Slot >= 9)
			{
				return nullptr;
			}
			Slot += 7;
		}
		else
		{
			Reader << SlopeX << SlopeY;
		}
		Reader << Yaw << SizeX << SizeY << SizeZ;
		if (Reader.IsError() || Slot >= CoastMeshCount || East >= 38400 || North >= 38400 ||
			!FMath::IsFinite(Height) || !SizeX || !SizeY || !SizeZ)
		{
			return nullptr;
		}
		int32* GroupIndex = Groups.Find(Slot);
		if (!GroupIndex)
		{
			UStaticMesh* Mesh = Cast<UStaticMesh>(Kit[Slot].ResolveObject());
			if (!Mesh)
			{
				return nullptr;
			}
			GroupIndex = &Groups.Add(Slot, Cell.Groups.Num());
			FAcRegionalMeshGroup& Group = Cell.Groups.AddDefaulted_GetRef();
			Group.Mesh = Mesh;
			Group.CullDistanceCm = Slot < 7 || Slot >= 16 ? 16000 : 9000;
			Group.bRootedWind = Slot == 5 || Slot == 6 || Slot == 16;
			Group.bPinnedToGround = Slot == 17 || Slot == 18;
			Group.bCastShadow = Group.bPinnedToGround;
			Group.bCastContactShadow = false;
		}
		const double Angle = Yaw * (UE_DOUBLE_TWO_PI / 65536.);
		const double X = FMath::Cos(Angle), Y = FMath::Sin(Angle);
		const double Dx = SlopeX / 4096., Dy = SlopeY / 4096.;
		const FQuat Rotation = FRotationMatrix::MakeFromXZ(FVector(X, Y, Dx * X + Dy * Y), FVector(-Dx, -Dy, 1.)).ToQuat();
		const double Lift = bStrand ? .09 * SizeX / 256. : 0.;
		Cell.Groups[*GroupIndex].Instances.Emplace(Rotation, FVector(East * .5, North * -.5, Height + Lift),
			FVector(SizeX, SizeY, SizeZ) / 256.);
	}
	return Region;
}

bool FAcDesertCoastStream::IsPending(uint32 Word) const
{
	const FPage* Page = Pages.Find(Word);
	return Page && Page->GrassBytes && !Page->Installed.IsValid() && !Page->bFailed;
}

void FAcDesertCoastStream::Update(UAcRegionalScenerySubsystem& Owner, const TSet<uint32>& Resident)
{
	bool bWanted = false;
	int32 Budget = 2;
	for (auto& [Word, Page] : Pages)
	{
		if (!Resident.Contains(Word))
		{
			if (UAcRegionalSceneryData* Region = Page.Installed.Get())
			{
				Owner.RemoveRegion(*Region);
				Page.Installed.Reset();
			}
			continue;
		}
		bWanted = true;
		if (Page.Installed.IsValid() || Page.bFailed || Budget == 0)
		{
			continue;
		}
		if (!KitLoad)
		{
			KitLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(Kit);
		}
		if (KitLoad && !KitLoad->HasLoadCompleted())
		{
			continue;
		}
		--Budget;
		if (UAcRegionalSceneryData* Region = Realize(Owner, Word, Page))
		{
			Owner.AddRegion(*Region);
			Page.Installed = Region;
		}
		else
		{
			Page.bFailed = true;
			UE_LOG(LogTemp, Warning, TEXT("Could not realize desert coast landblock %04X"), Word);
		}
	}
	if (!bWanted)
	{
		KitLoad.Reset();
	}
}
