#include "AcBarrenMountainStream.h"
#include "AcRegionalScenery.h"
#include "AcRegionalSceneryData.h"
#include "AcRuntimeTexture.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformFileManager.h"
#include "Materials/MaterialInterface.h"
#include "Math/RotationMatrix.h"
#include "Misc/Compression.h"
#include "Misc/Crc.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"

namespace
{
	enum EMountainMesh : uint8
	{
		Bent, Spreading, Short, Bed0, Bed1, Bed2, Bed3, Chip0, Chip1, Chip2,
		Silver, Olive, PocketWillow, TrailingWillow, PocketThicket, FloweringCotton, ForkedLichen, PaleLichen, MeshCount
	};
}

bool FAcBarrenMountainStream::Open()
{
	const FString Path = FPaths::ProjectContentDir() / TEXT("Mattekar/Rendition/BiomeBarrenMountains/ridges.acbm");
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
	if (Magic != 0x324D4341)
	{
		UE_LOG(LogTemp, Warning, TEXT("Invalid mountain tier magic: %s"), *Path);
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
		UE_LOG(LogTemp, Warning, TEXT("Invalid mountain tier checksum: %s"), *Path);
		File.Reset();
		return false;
	}
	if (!File->Seek(40))
	{
		File.Reset();
		return false;
	}
	uint8 PageHeader[22] = {};
	while (File->Tell() < FileSize)
	{
		if (File->Tell() + int64(sizeof(PageHeader)) > FileSize || !File->Read(PageHeader, sizeof(PageHeader)))
		{
			File.Reset();
			Pages.Reset();
			return false;
		}
		FMemoryReaderView Reader(MakeArrayView(PageHeader, sizeof(PageHeader)));
		FPage Page;
		uint16 Word = 0;
		Reader << Word << Page.ContextBytes << Page.SurfaceBytes << Page.GrassBytes << Page.Count << Page.PlacementBytes;
		Page.Offset = File->Tell();
		const int64 End = Page.Offset + int64(Page.ContextBytes) + Page.SurfaceBytes + Page.GrassBytes + Page.PlacementBytes;
		if (Reader.IsError() || End > FileSize || Pages.Contains(Word) || !Page.ContextBytes || !Page.SurfaceBytes ||
			!Page.GrassBytes || Page.Count > 200000 || bool(Page.Count) != bool(Page.PlacementBytes))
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
	const FString Root = TEXT("/Game/Mattekar/Rendition/WorldArt/BarrenMountains");
	auto Add = [this](const FString& Folder, const FString& Name)
	{
		Assets.Emplace(Folder / Name + TEXT(".") + Name);
	};
	for (const TCHAR* Name : {TEXT("SM_ForestBentGrass"), TEXT("SM_ForestSpreadingGrass"), TEXT("SM_ForestShortGrass")})
	{
		Add(TEXT("/Game/Mattekar/Rendition/Biome/P2"), Name);
	}
	for (const TCHAR* Name : {TEXT("Bed0"),TEXT("Bed1"),TEXT("Bed2"),TEXT("Bed3"),TEXT("Chip0"),TEXT("Chip1"),TEXT("Chip2"),
		TEXT("HeathSilver"),TEXT("HeathOlive")})
	{
		Add(Root / TEXT("Kit"), FString(TEXT("SM_Mountain"))+Name);
	}
	for (const TCHAR* Name : {TEXT("PocketWillow"),TEXT("TrailingWillow"),TEXT("PocketThicket"),TEXT("FloweringCotton"),
		TEXT("ForkedLichen"),TEXT("PaleLichen")})
	{
		Add(TEXT("/Game/Mattekar/Rendition/WorldArt/Tundra/Kit"), FString(TEXT("SM_Tundra"))+Name);
	}
	for (const TCHAR* Name : {TEXT("PocketWillow"),TEXT("TrailingWillow"),TEXT("PocketThicket"),TEXT("FloweringCotton")})
	{
		Add(Root / TEXT("Shared"), FString(TEXT("MI_Mountain"))+Name);
	}
	for (const TCHAR* Quality : {TEXT("Off"), TEXT("Low"), TEXT("High"), TEXT("Ultra")})
	{
		const FString CommonSuffix = FString::Printf(TEXT("Common_%s"), Quality);
		const FString TundraSuffix = FString::Printf(TEXT("Tundra_%s"), Quality);
		const FString NoVolcanicSuffix = FString::Printf(TEXT("NoVolcanic_%s"), Quality);
		const FString VolcanicSuffix = FString::Printf(TEXT("Volcanic_%s"), Quality);
		Add(TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants"), TEXT("MI_AcSurfaceTerrain_") + CommonSuffix);
		Add(Root / TEXT("Shared"), TEXT("MI_BarrenMountains_") + CommonSuffix);
		Add(Root / TEXT("Shared"), TEXT("MI_BarrenMountains_") + TundraSuffix);
		Add(TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants"), TEXT("MI_AcSurfaceTerrain_") + NoVolcanicSuffix);
		Add(Root / TEXT("Shared"), TEXT("MI_BarrenMountains_") + NoVolcanicSuffix);
		Add(TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants"), TEXT("MI_AcSurfaceTerrain_") + FString(Quality));
		Add(Root / TEXT("Shared"), TEXT("MI_BarrenMountains_") + VolcanicSuffix);
	}
	return !Pages.IsEmpty();
}

UAcRegionalSceneryData* FAcBarrenMountainStream::Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, const FPage& Page) const
{
	if (!File)
	{
		return nullptr;
	}
	const int64 TotalBytes = int64(Page.ContextBytes) + Page.SurfaceBytes + Page.GrassBytes + Page.PlacementBytes;
	TArray<uint8> PageBytes;
	PageBytes.SetNumUninitialized(int32(TotalBytes));
	if (!File->Seek(Page.Offset) || !File->Read(PageBytes.GetData(), TotalBytes))
	{
		return nullptr;
	}
	UAcRegionalSceneryData* Region = NewObject<UAcRegionalSceneryData>(&Owner);
	const uint8* Data = PageBytes.GetData();
	const TArray64<uint8> ContextPixels = FAcRuntimeTexture::DecodeLinearField(Data, Page.ContextBytes, 66);
	Region->MountainContext = FAcRuntimeTexture::CreateLinearField(ContextPixels, 66);
	Data += Page.ContextBytes;
	Region->MountainSurface = FAcRuntimeTexture::CreateLinearField(Data, Page.SurfaceBytes, 66);
	Data += Page.SurfaceBytes;
	TArray<uint8> Trim;
	Trim.SetNumUninitialized(64*64);
	if (!Region->MountainContext || !Region->MountainSurface ||
		!FCompression::UncompressMemory(NAME_Zlib, Trim.GetData(), Trim.Num(), Data, Page.GrassBytes))
	{
		return nullptr;
	}
	TArray<uint8>& GroundMask = Region->MountainGroundMasks.Add(Word).Exclusion;
	GroundMask.SetNumUninitialized(64 * 64);
	for (int32 Y = 0; Y < 64; ++Y)
	{
		for (int32 X = 0; X < 64; ++X)
		{
			GroundMask[Y * 64 + X] = ContextPixels[((Y + 1) * 66 + (X + 1)) * 4 + 3];
		}
	}
	Data += Page.GrassBytes;
	TArray<uint8>& Mask = Region->GrassMasks.Add(Word).Exclusion;
	Mask.SetNumUninitialized(128*128);
	for (int32 Y=0; Y<128; ++Y)
	{
		for (int32 X=0; X<128; ++X)
		{
			Mask[Y*128+X] = Trim[(Y/2)*64+X/2];
		}
	}
	for (int32 Index = MeshCount + 4; Index + 6 < Assets.Num(); Index += 7)
	{
		UMaterialInterface* CommonParent = Cast<UMaterialInterface>(Assets[Index].ResolveObject());
		UMaterialInterface* CommonVariant = Cast<UMaterialInterface>(Assets[Index + 1].ResolveObject());
		UMaterialInterface* TundraVariant = Cast<UMaterialInterface>(Assets[Index + 2].ResolveObject());
		UMaterialInterface* NoVolcanicParent = Cast<UMaterialInterface>(Assets[Index + 3].ResolveObject());
		UMaterialInterface* NoVolcanicVariant = Cast<UMaterialInterface>(Assets[Index + 4].ResolveObject());
		UMaterialInterface* VolcanicParent = Cast<UMaterialInterface>(Assets[Index + 5].ResolveObject());
		UMaterialInterface* VolcanicVariant = Cast<UMaterialInterface>(Assets[Index + 6].ResolveObject());
		if (!CommonParent || !CommonVariant || !TundraVariant || !NoVolcanicParent || !NoVolcanicVariant || !VolcanicParent || !VolcanicVariant)
		{
			return nullptr;
		}
		Region->TerrainVariants.Add(CommonParent, CommonVariant);
		Region->TerrainVariants.Add(NoVolcanicParent, NoVolcanicVariant);
		Region->TerrainVariants.Add(VolcanicParent, VolcanicVariant);
		// Common blocks have no obsidian terrain type 6 (verified per block by ShowsObsidianGround):
		// route them to the Ob=0 Tundra overlap variant while NoVolcanic keeps Ob=1 (#9943).
		Region->TundraTerrainVariants.Add(CommonParent, TundraVariant);
		Region->TundraTerrainVariants.Add(NoVolcanicParent, NoVolcanicVariant);
	}
	FAcRegionalSceneryCell& Cell = Region->Cells.AddDefaulted_GetRef();
	Cell.Landblocks.Add(Word);
	Cell.OriginCm = FVector((Word>>8)*19200.,-double(Word&255)*19200.,0.);
	TArray<int32> Groups;
	Groups.Init(INDEX_NONE,MeshCount);
	TArray<UStaticMesh*> Meshes;
	for (int32 Slot=0; Slot<MeshCount; ++Slot)
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(Assets[Slot].ResolveObject());
		if (!Mesh || Mesh->GetBounds().BoxExtent.X <= 0)
		{
			return nullptr;
		}
		Meshes.Add(Mesh);
	}
	if (!Page.Count)
	{
		return Region;
	}
	TArray<uint8> Pieces;
	Pieces.SetNumUninitialized(Page.Count * 19);
	if (!FCompression::UncompressMemory(NAME_Zlib,Pieces.GetData(),Pieces.Num(),Data,Page.PlacementBytes))
	{
		return nullptr;
	}
	FMemoryReader Reader(Pieces);
	for (uint32 Index=0; Index<Page.Count; ++Index)
	{
		uint8 Kind = 0;
		uint16 EastQ = 0, NorthQ = 0, YawQ = 0, LengthQ = 0, WidthQ = 0;
		int16 GradXQ = 0, GradYQ = 0;
		float Height = 0.0f;
		Reader << Kind << EastQ << NorthQ << Height << GradXQ << GradYQ << YawQ << LengthQ << WidthQ;
		const float East = EastQ / 200.0f;
		const float North = NorthQ / 200.0f;
		const float GradientX = GradXQ / 4096.0f;
		const float GradientY = GradYQ / 4096.0f;
		const float Yaw = YawQ * (UE_TWO_PI / 65536.0f);
		const float Length = LengthQ / 4096.0f;
		const float Width = WidthQ / 16384.0f;
		if (Reader.IsError() || Kind>8 || !(East>=0 && East<192 && North>=0 && North<192 &&
			Length>0 && Length<10 && Width>0 && Width<=2) || !FMath::IsFinite(Height) ||
			!FMath::IsFinite(Yaw) || !FMath::IsFinite(GradientX) || !FMath::IsFinite(GradientY))
		{
			return nullptr;
		}
		double Bearing=Yaw;
		if (Kind==5)
		{
			Bearing=FMath::Atan2(GradientX,-GradientY)+.55*FMath::Sin(Yaw);
		}
		else if (Kind>=6)
		{
			Bearing=Kind==8 ? -.51+.34*FMath::Sin(Yaw) : .45+.68*FMath::Sin(Yaw);
		}
		const double X=FMath::Cos(Bearing), Y=FMath::Sin(Bearing);
		const FQuat Rotation=FRotationMatrix::MakeFromXZ(FVector(X,-Y,GradientX*X+GradientY*Y),
			FVector(-GradientX,GradientY,1)).ToQuat();
		const FVector Root(East*100.,-North*100.,Height*100.-(Kind==0 ? 0. : .7));
		auto Add = [&](int32 Slot,double Span,double Depth,const FVector& Offset,double Twist)
		{
			int32& GroupIndex=Groups[Slot];
			if (GroupIndex==INDEX_NONE)
			{
				GroupIndex=Cell.Groups.Num();
				FAcRegionalMeshGroup& Group=Cell.Groups.AddDefaulted_GetRef();
				Group.Mesh=Meshes[Slot];
				Group.CullDistanceCm=18000;
				Group.bRootedWind=Slot<=Short || (Slot>=Silver && Slot<=FloweringCotton);
				Group.bPinnedToGround=!Group.bRootedWind;
				Group.bGrassFiber=Slot<=Short;
				if (Slot>=PocketWillow && Slot<=FloweringCotton)
				{
					Group.Materials.Add(Cast<UMaterialInterface>(Assets[MeshCount+Slot-PocketWillow].ResolveObject()));
				}
			}
			const double Scale=Span/(2.*Meshes[Slot]->GetBounds().BoxExtent.X);
			const FVector Shape(Scale,Scale*Width*((Kind==6 || Kind==8) ? .84 : 1.),Depth);
			Cell.Groups[GroupIndex].Instances.Emplace(Rotation*FQuat(FVector::UpVector,FMath::DegreesToRadians(Twist)),
				Root+Rotation.RotateVector(Offset),Shape);
		};
		double Span=Length*100.;
		if (Kind==4)
		{
			const int32 Side=Index%2 ? -1 : 1;
			Add(Index%5<3 ? TrailingWillow : PocketThicket,Span,FMath::Min(.71,Span/290.),FVector::ZeroVector,0.);
			Add(Index%3 ? Silver : Olive,Span*(.72+.09*(Index%5)),.93,FVector(-.06,Side*.09,0)*Span,Side*12.);
			if (Index%3==0)
			{
				Add(Index%5==0 ? PaleLichen : ForkedLichen,Span*.32,.60,FVector(-.21,-Side*.13,0)*Span,-Side*28.);
			}
			Add(PocketWillow,FMath::Min(102.,Span*.49),.48,FVector(.14,Side*.11,0)*Span,Side*48.);
			if (Index%4==0)
			{
				Add(FloweringCotton,FMath::Min(58.,Span*.33),.40,FVector(-.23,-Side*.13,0)*Span,-Side*39.);
			}
			continue;
		}
		FVector Offset=FVector::ZeroVector;
		const double Grade=FMath::Sqrt(double(GradientX)*GradientX+double(GradientY)*GradientY);
		// Skip steep-cliff shrub/seam strips (Kind 6 & 8) above ~46 deg so walls
		// don't collect sideways bushes or parallel slab stripes; keep sparser Kind 7
		// bedrock outcrops with real 3D volume embedded into the face.
		if ((Kind == 6 || Kind == 8) && Grade > 1.05)
		{
			continue;
		}
		if (Kind==6 || Kind==8 || (Kind==5 && Index%9<7))
		{
			static constexpr int32 Transition[]={Olive,PocketWillow,ForkedLichen,Silver,TrailingWillow,Olive,Silver};
			static constexpr int32 Windward[]={Olive,Silver,TrailingWillow,Olive,PocketWillow};
			const int32 Slot=Kind==5 ? Transition[Index%9] : Windward[Index%5];
			const FBox Box=Meshes[Slot]->GetBoundingBox();
			const double LeafSpan=Span*(Kind==5 ? (Slot==ForkedLichen ? .92 : 1.26) : 1.);
			const double Depth=Kind==5 ? 7.5 : 8.+1.5*Length;
			Add(Slot,LeafSpan,FMath::Min(LeafSpan/(Box.Max.X-Box.Min.X),Depth/FMath::Max(1.,Box.Max.Z)),Offset,0.);
			if (Kind!=5 || (Index%9!=2 && Index%9!=5))
			{
				continue;
			}
			Offset.X=LeafSpan*.22;
			Span*=.62;
		}
		const int32 Slot=Kind==0 ? int32(Index%3) : (Kind==1 || Kind==2 ? Chip0+Index%3 : Bed0+Index%4);
		const FBox Box=Meshes[Slot]->GetBoundingBox();
		const double RockSpan = (Kind == 7 && Grade > 1.05) ? Span * 0.50 : Span;
		const double Scale=RockSpan/FMath::Max(1., Box.Max.X-Box.Min.X);
		double Depth = Scale;
		if (Kind == 0)
		{
			Depth = Scale * (1. - .62 * FMath::Clamp((Grade - .42) / .72, 0., 1.));
		}
		else
		{
			// SM_MountainBed/Chip meshes are authored ~12:1 flat slabs (~10 cm Z for 120 cm X).
			// Amplify Z to give real 3D rock volume and seat the base deeply along -Normal
			// so edges stay buried inside curved terrain faces.
			const bool bIsBed = (Slot >= Bed0 && Slot <= Bed3);
			Depth = Scale * (bIsBed ? 2.4 : 1.8);
			Offset.Z -= FMath::Max(0., Box.Max.Z) * Depth * (Grade > 0.8 ? 0.45 : 0.28);
		}
		Add(Slot,RockSpan,Depth,Offset,0.);
	}
	return Region;
}

FSoftObjectPath FAcBarrenMountainStream::ResolveGroundVariant(const FSoftObjectPath& Native, bool bUnderTundra)
{
	auto MakePath = [](const FString& Folder, const FString& Name)
	{
		return FSoftObjectPath(Folder / Name + TEXT(".") + Name);
	};
	const FString NativeRoot = TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants");
	const FString MountainRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/BarrenMountains/Shared");
	for (const TCHAR* Quality : {TEXT("Off"), TEXT("Low"), TEXT("High"), TEXT("Ultra")})
	{
		if (MakePath(NativeRoot, FString::Printf(TEXT("MI_AcSurfaceTerrain_Common_%s"), Quality)) == Native)
		{
			return MakePath(MountainRoot, FString::Printf(TEXT("MI_BarrenMountains_%s_%s"),
				bUnderTundra ? TEXT("Tundra") : TEXT("Common"), Quality));
		}
		if (MakePath(NativeRoot, FString::Printf(TEXT("MI_AcSurfaceTerrain_NoVolcanic_%s"), Quality)) == Native)
		{
			return MakePath(MountainRoot, FString::Printf(TEXT("MI_BarrenMountains_NoVolcanic_%s"), Quality));
		}
		if (MakePath(NativeRoot, FString::Printf(TEXT("MI_AcSurfaceTerrain_%s"), Quality)) == Native)
		{
			return bUnderTundra ? FSoftObjectPath() : MakePath(MountainRoot, FString::Printf(TEXT("MI_BarrenMountains_Volcanic_%s"), Quality));
		}
	}
	return FSoftObjectPath();
}

FSoftObjectPath FAcBarrenMountainStream::FindGround(uint32 Word, const FSoftObjectPath& Native, bool bUnderTundra) const
{
	return Covers(Word) ? ResolveGroundVariant(Native, bUnderTundra) : FSoftObjectPath();
}

bool FAcBarrenMountainStream::IsPending(uint32 Word) const
{
	const FPage* Page = Pages.Find(Word);
	return Page && Page->GrassBytes && !Page->Installed.IsValid() && !Page->bFailed;
}

void FAcBarrenMountainStream::Update(UAcRegionalScenerySubsystem& Owner, const TSet<uint32>& Resident)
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
			KitLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(Assets);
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
			UE_LOG(LogTemp, Warning, TEXT("Could not realize barren mountain landblock %04X"), Word);
		}
	}
	if (!bWanted)
	{
		KitLoad.Reset();
	}
}
