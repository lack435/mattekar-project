#include "AcObsidianStream.h"
#include "AcRuntimeTexture.h"
#include "AcRegionalScenery.h"
#include "AcRegionalSceneryData.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"
#include "TextureResource.h"

static constexpr int32 ObsidianSurfaceOffset = 44;
static TArray<TArray<uint8>> AcDecodeObsidianSurface(const TArray<uint8>& Png);
static constexpr int32 ObsidianKitMeshes = 7;

bool FAcObsidianStream::Open()
{
	const FString Path = FPaths::ProjectContentDir() / TEXT("Mattekar/Rendition/BiomeObsidian/plains.acob");
	if (!FFileHelper::LoadFileToArray(Bytes, *Path) || Bytes.Num() < ObsidianSurfaceOffset)
	{
		return false;
	}
	FMemoryReader Reader(Bytes);
	uint32 Magic = 0, Checksum = 0;
	Reader << Magic;
	Reader.Seek(36); // Source fingerprint is checked before staging.
	Reader << Checksum << SurfaceSize;
	if (Magic != 0x314F4341 || FCrc::MemCrc32(Bytes.GetData()+40, Bytes.Num()-40) != Checksum ||
		SurfaceSize < 24 || int64(ObsidianSurfaceOffset)+SurfaceSize+2 > Bytes.Num())
	{
		return false;
	}
	// Bound the decoded dimensions before handing the PNG to the image loader.
	const uint8* Image = Bytes.GetData() + ObsidianSurfaceOffset;
	const uint8 Dimensions[] = {0, 0, 4, 0, 0, 0, 4, 0};
	if (FMemory::Memcmp(Image, "\x89PNG\r\n\x1a\n", 8) || FMemory::Memcmp(Image+16, Dimensions, sizeof(Dimensions)))
	{
		return false;
	}
	Reader.Seek(ObsidianSurfaceOffset+SurfaceSize);
	uint16 GradeCount = 0;
	Reader << GradeCount;
	if (Reader.Tell()+2*GradeCount > Bytes.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < GradeCount; ++Index)
	{
		uint16 Word = 0;
		Reader << Word;
		AtmosphereWords.Add(Word);
	}
	while (Reader.Tell() < Bytes.Num())
	{
		uint16 Word = 0;
		FPage Page;
		Reader << Word << Page.Count;
		Page.Offset = Reader.Tell();
		const int64 End = int64(Page.Offset) + 17*int32(Page.Count);
		if (Reader.IsError() || !Page.Count || End > Bytes.Num() || Pages.Contains(Word))
		{
			return false;
		}
		Pages.Add(Word, Page);
		Reader.Seek(End);
	}
	for (int32 Index = 0; Index <= ObsidianKitMeshes; ++Index)
	{
		const FString Name = Index == ObsidianKitMeshes ? TEXT("M_ObsidianVioletAsh") :
			FString::Printf(TEXT("SM_ObsidianFlake_%d"), Index);
		KitPaths.Emplace(FString::Printf(TEXT("/Game/Mattekar/Rendition/WorldArt/ObsidianPlains/%s.%s"), *Name, *Name));
	}
	// Every terrain material binds the surface, so the first world block wants it: decode it now, off the game
	// thread, rather than in that block's frame (#8607).
	TArray<uint8> Png(Bytes.GetData() + ObsidianSurfaceOffset, SurfaceSize);
	SurfaceDecode = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Png = MoveTemp(Png)]()
	{
		return AcDecodeObsidianSurface(Png);
	});
	return true;
}

// The 1024 surface and its box-filtered mips, finest first; empty when the PNG does not decode to 1024 BGRA.
static TArray<TArray<uint8>> AcDecodeObsidianSurface(const TArray<uint8>& Png)
{
	TArray<TArray<uint8>> Mips;
	FImage Image;
	if (!FImageUtils::DecompressImage(Png.GetData(), Png.Num(), Image) ||
		Image.SizeX != 1024 || Image.SizeY != 1024 || Image.Format != ERawImageFormat::BGRA8)
	{
		return Mips;
	}
	Mips.Emplace(Image.RawData);
	// Alpha is roughness. Filter the four data channels independently, without premultiplication.
	for (int32 Side = 512; Side > 0; Side /= 2)
	{
		const TArray<uint8>& Finer = Mips.Last();
		TArray<uint8> Out;
		Out.SetNumUninitialized(Side*Side*4);
		for (int32 Y = 0; Y < Side; ++Y)
		{
			for (int32 X = 0; X < Side; ++X)
			{
				const uint8* Pixel = Finer.GetData() + (Y*Side*4 + X*2)*4;
				for (int32 Channel = 0; Channel < 4; ++Channel)
				{
					Out[(Y*Side+X)*4+Channel] = (Pixel[Channel]+Pixel[4+Channel]+
						Pixel[Side*8+Channel]+Pixel[Side*8+4+Channel]+2)/4;
				}
			}
		}
		Mips.Add(MoveTemp(Out));
	}
	return Mips;
}

UTexture2D* FAcObsidianStream::MakeSurface()
{
	if (!SurfaceDecode.IsValid())
	{
		return nullptr;
	}
	const TArray<TArray<uint8>>& Mips = SurfaceDecode.GetResult();
	if (Mips.IsEmpty())
	{
		return nullptr;
	}
	UTexture2D* Texture = UTexture2D::CreateTransient(1024, 1024, PF_B8G8R8A8);
	if (!Texture)
	{
		return nullptr;
	}
	Texture->SRGB = false;
	Texture->NeverStream = true;
	Texture->Filter = TF_Trilinear;
	FTexture2DMipMap& First = Texture->GetPlatformData()->Mips[0];
	FMemory::Memcpy(First.BulkData.Lock(LOCK_READ_WRITE), Mips[0].GetData(), Mips[0].Num());
	First.BulkData.Unlock();
	for (int32 Level = 1, Side = 512; Level < Mips.Num(); ++Level, Side /= 2)
	{
		FTexture2DMipMap* Mip = new FTexture2DMipMap(Side, Side, 1);
		Texture->GetPlatformData()->Mips.Add(Mip);
		Mip->BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Mip->BulkData.Realloc(Side*Side*4), Mips[Level].GetData(), Side*Side*4);
		Mip->BulkData.Unlock();
	}
	FAcRuntimeTexture::FreeMipsOnUpload(*Texture->GetPlatformData());
	Texture->UpdateResource();
	return Texture;
}

UAcRegionalSceneryData* FAcObsidianStream::Realize(UAcRegionalScenerySubsystem& Owner, uint32 Word, const FPage& Page)
{
	UAcRegionalSceneryData* Region = NewObject<UAcRegionalSceneryData>(&Owner);
	FAcRegionalSceneryCell& Cell = Region->Cells.AddDefaulted_GetRef();
	Cell.Landblocks.Add(Word);
	Cell.OriginCm = FVector((Word >> 8)*19200.0, -double(Word & 255)*19200.0, 0.0);
	FMemoryReader Reader(Bytes);
	Reader.Seek(Page.Offset);
	TMap<uint8, int32> Groups;
	for (int32 Index = 0; Index < Page.Count; ++Index)
	{
		uint8 Slot = 0;
		uint16 East = 0, North = 0, Yaw = 0, ScaleX = 0, ScaleY = 0;
		int8 Roll = 0, Pitch = 0;
		float Height = 0;
		Reader << Slot << East << North << Height << Yaw << Roll << Pitch << ScaleX << ScaleY;
		if (Slot >= ObsidianKitMeshes || East > 38400 || North > 38400 || !ScaleX || !ScaleY || !FMath::IsFinite(Height))
		{
			return nullptr;
		}
		int32* GroupIndex = Groups.Find(Slot);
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
			Group.CullDistanceCm = 19600;
		}
		Cell.Groups[*GroupIndex].Instances.Emplace(FRotator(Pitch/16.0, Yaw*(360.0/65536), Roll/16.0),
			FVector(East*.5, North*-.5, Height), FVector(ScaleX/4096.0, ScaleY/4096.0, ScaleX/4096.0));
	}
	return Region;
}

void FAcObsidianStream::Clear(UAcRegionalScenerySubsystem& Owner)
{
	Update(Owner, {});
}

void FAcObsidianStream::Update(UAcRegionalScenerySubsystem& Owner, const TSet<uint32>& Resident)
{
	const bool bGradeWanted = AtmosphereWords.ContainsByPredicate([&](int32 Word) { return Resident.Contains(Word); });
	bool bKitWanted = bGradeWanted;
	for (auto& [Word, Page] : Pages)
	{
		if (Resident.Contains(Word))
		{
			bKitWanted = true;
		}
		else if (UAcRegionalSceneryData* Installed = Page.Installed.Get())
		{
			Owner.RemoveRegion(*Installed);
			Page.Installed.Reset();
		}
	}
	if (!bGradeWanted && Atmosphere.IsValid())
	{
		Owner.RemoveRegion(*Atmosphere.Get());
		Atmosphere.Reset();
	}
	if (!bKitWanted)
	{
		KitLoad.Reset();
		return;
	}
	if (!KitLoad)
	{
		KitLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(KitPaths);
	}
	if (!KitLoad || !KitLoad->HasLoadCompleted())
	{
		return;
	}
	if (bGradeWanted && !Atmosphere.IsValid())
	{
		if (UMaterialInterface* Grade = Cast<UMaterialInterface>(KitPaths.Last().ResolveObject()))
		{
			UAcRegionalSceneryData* Region = NewObject<UAcRegionalSceneryData>(&Owner);
			FAcRegionalSceneryCell& Cell = Region->Cells.AddDefaulted_GetRef();
			Cell.Landblocks = AtmosphereWords;
			Cell.LandscapeGrade = Grade;
			Owner.AddRegion(*Region);
			Atmosphere = Region;
		}
	}
	for (auto& [Word, Page] : Pages)
	{
		if (Resident.Contains(Word) && !Page.Installed.IsValid() && Page.Count)
		{
			if (UAcRegionalSceneryData* Region = Realize(Owner, Word, Page))
			{
				Owner.AddRegion(*Region);
				Page.Installed = Region;
			}
			else
			{
				Page.Count = 0;
				UE_LOG(LogTemp, Warning, TEXT("Invalid Obsidian Plains dressing in %04X"), Word);
			}
			break;
		}
	}
}
