#include "AcDesertCoastStream.h"
#include "AcRegionalPageFile.h"
#include "AcRegionalScenery.h"
#include "AcRegionalSceneryData.h"
#include "AcRuntimeTexture.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"
#include "Misc/Compression.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"

static constexpr int32 CoastMeshCount = 24;

static int32 GetCoastFieldSide(int32 Index)
{
	return Index == 0 ? 516 : 260;
}

static FSoftObjectPath CoastKitPath(const FString& Directory, const FString& Name)
{
	return FSoftObjectPath(Directory / Name + TEXT(".") + Name);
}

bool FAcDesertCoastStream::Open()
{
	const FString Path = FPaths::ProjectContentDir() / TEXT("Mattekar/Rendition/BiomeDesertCoast/shore.acds");
	uint32 Magic = 0;
	File = FAcRegionalPageFile::Open(Path, Magic);
	const bool bDuneFields = Magic == 0x32444341;
	if (!File || (!bDuneFields && Magic != 0x31444341))
	{
		UE_LOG(LogTemp, Warning, TEXT("Missing or invalid desert coast tier: %s"), *Path);
		return false;
	}
	FArchive& Reader = File->GetArchive();
	while (Reader.Tell() < Reader.TotalSize())
	{
		FPage Page;
		FLayout& Layout = Page.Layout;
		uint16 Word = 0;
		Reader << Word << Layout.Fields[0] << Layout.Fields[1] << Layout.Fields[2];
		if (bDuneFields)
		{
			Reader << Layout.Fields[3] << Layout.GrassBytes;
		}
		Reader << Layout.StrandCount << Layout.CatchCount << Layout.PlacementBytes;
		Layout.Offset = Reader.Tell();
		const int64 End = Layout.Offset + Layout.GetBytes();
		if (Reader.IsError() || !Layout.GetFieldBytes() || End > Reader.TotalSize() || Pages.Contains(Word) ||
			Layout.StrandCount > 100000 || Layout.CatchCount > 100000 ||
			(bool(Layout.StrandCount || Layout.CatchCount) != bool(Layout.PlacementBytes)))
		{
			return false;
		}
		Pages.Add(Word, MoveTemp(Page));
		Reader.Seek(End);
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

FAcDesertCoastStream::FDecodedPage FAcDesertCoastStream::Decode(const FLayout& Layout, const TArray<uint8>& Bytes)
{
	FDecodedPage Page;
	if (Bytes.Num() != Layout.GetBytes())
	{
		return Page;
	}
	const uint8* Data = Bytes.GetData();
	for (int32 Index = 0; Index < FieldCount; ++Index)
	{
		if (const uint32 Size = Layout.Fields[Index])
		{
			Page.Fields[Index] = FAcRuntimeTexture::DecodeLinearField(Data, Size, GetCoastFieldSide(Index));
			if (Page.Fields[Index].IsEmpty())
			{
				return Page;
			}
			Data += Size;
		}
	}
	if (Layout.GrassBytes)
	{
		Page.Exclusion.SetNumUninitialized(128 * 128);
		if (!FCompression::UncompressMemory(NAME_Zlib, Page.Exclusion.GetData(), Page.Exclusion.Num(), Data, Layout.GrassBytes))
		{
			return Page;
		}
		Data += Layout.GrassBytes;
	}
	Page.bValid = !Layout.PlacementBytes || DecodePieces(Layout, Data, Page.Groups);
	return Page;
}

bool FAcDesertCoastStream::DecodePieces(const FLayout& Layout, const uint8* Data, TArray<FDecodedPage::FGroup>& OutGroups)
{
	TArray<uint8> Pieces;
	Pieces.SetNumUninitialized(Layout.StrandCount * 17 + Layout.CatchCount * 21);
	if (!FCompression::UncompressMemory(NAME_Zlib, Pieces.GetData(), Pieces.Num(), Data, Layout.PlacementBytes))
	{
		return false;
	}
	FMemoryReader Reader(Pieces);
	TMap<uint8, int32> Groups;
	for (uint32 Index = 0; Index < Layout.StrandCount + Layout.CatchCount; ++Index)
	{
		uint8 Slot = 0;
		uint16 East = 0, North = 0, Yaw = 0, SizeX = 0, SizeY = 0, SizeZ = 0;
		int16 SlopeX = 0, SlopeY = 0;
		float Height = 0.f;
		Reader << Slot << East << North << Height;
		const bool bStrand = Index < Layout.StrandCount;
		if (bStrand)
		{
			if (Slot >= 9)
			{
				return false;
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
			return false;
		}
		int32* GroupIndex = Groups.Find(Slot);
		if (!GroupIndex)
		{
			GroupIndex = &Groups.Add(Slot, OutGroups.Num());
			OutGroups.AddDefaulted_GetRef().Slot = Slot;
		}
		const double Angle = Yaw * (UE_DOUBLE_TWO_PI / 65536.);
		const double X = FMath::Cos(Angle), Y = FMath::Sin(Angle);
		const double Dx = SlopeX / 4096., Dy = SlopeY / 4096.;
		const FQuat Rotation = FRotationMatrix::MakeFromXZ(FVector(X, Y, Dx * X + Dy * Y), FVector(-Dx, -Dy, 1.)).ToQuat();
		const double Lift = bStrand ? .09 * SizeX / 256. : 0.;
		OutGroups[*GroupIndex].Instances.Emplace(Rotation, FVector(East * .5, North * -.5, Height + Lift),
			FVector(SizeX, SizeY, SizeZ) / 256.);
	}
	return true;
}

UAcRegionalSceneryData* FAcDesertCoastStream::Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, FDecodedPage&& Page) const
{
	if (!Page.bValid)
	{
		return nullptr;
	}
	UAcRegionalSceneryData* Region = NewObject<UAcRegionalSceneryData>(&Owner);
	for (int32 Index = 0; Index < FieldCount; ++Index)
	{
		const TArray64<uint8>& Pixels = Page.Fields[Index];
		UTexture2D* Field = Pixels.IsEmpty() ? nullptr : FAcRuntimeTexture::CreateLinearField(Pixels, GetCoastFieldSide(Index));
		if (!Pixels.IsEmpty() && !Field)
		{
			return nullptr;
		}
		Region->CoastFields.Add(Field);
	}
	if (!Page.Exclusion.IsEmpty())
	{
		Region->GrassMasks.Add(Word).Exclusion = MoveTemp(Page.Exclusion);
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
	for (FDecodedPage::FGroup& Pieces : Page.Groups)
	{
		const uint8 Slot = Pieces.Slot;
		UStaticMesh* Mesh = Cast<UStaticMesh>(Kit[Slot].ResolveObject());
		if (!Mesh)
		{
			return nullptr;
		}
		FAcRegionalMeshGroup& Group = Cell.Groups.AddDefaulted_GetRef();
		Group.Mesh = Mesh;
		Group.CullDistanceCm = Slot < 7 || Slot >= 16 ? 16000 : 9000;
		Group.bRootedWind = Slot == 5 || Slot == 6 || Slot == 16;
		Group.bPinnedToGround = Slot == 17 || Slot == 18;
		Group.bCastShadow = Group.bPinnedToGround;
		Group.bCastContactShadow = false;
		Group.Instances = MoveTemp(Pieces.Instances);
	}
	return Region;
}

FSoftObjectPath FAcDesertCoastStream::FindGround(uint32 Word, const FSoftObjectPath& Native, bool bOnMountain) const
{
	for (int32 Index = CoastMeshCount; Covers(Word) && Index + 2 < Kit.Num(); Index += 3)
	{
		if (Kit[Index] == Native)
		{
			return Kit[Index + (bOnMountain ? 2 : 1)];
		}
	}
	return FSoftObjectPath();
}

bool FAcDesertCoastStream::IsPending(uint32 Word) const
{
	const FPage* Page = Pages.Find(Word);
	return Page && Page->Layout.GrassBytes && !Page->Installed.IsValid() && !Page->bFailed;
}

void FAcDesertCoastStream::Update(UAcRegionalScenerySubsystem& Owner, const TSet<uint32>& Resident)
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
			KitLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(Kit);
		}
		const bool bRead = File->PollPage(Page.Read, Page.Layout.Offset, Page.Layout.GetBytes(), Reads,
			[Layout = Page.Layout](const TArray<uint8>& Bytes) { return Decode(Layout, Bytes); });
		if (!bRead)
		{
			// Pages appear in the file's order, so the later ones wait for this one.
			Budget = 0;
		}
		if (Budget == 0 || (KitLoad && !KitLoad->HasLoadCompleted()))
		{
			continue;
		}
		--Budget;
		UAcRegionalSceneryData* Region = Realize(Owner, Word, MoveTemp(Page.Read.GetResult()));
		Page.Read = {};
		if (Region)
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
