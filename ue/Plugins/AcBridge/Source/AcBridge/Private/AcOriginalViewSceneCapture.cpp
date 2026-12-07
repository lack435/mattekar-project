#include "AcOriginalViewScene.h"

#include "Containers/StringConv.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "TextureResource.h"
#include "UnrealClient.h"

FIntPoint AcOriginalView::FScene::GetSize() const
{
	return Target.IsValid() ? FIntPoint(Target->SizeX, Target->SizeY) : FIntPoint::ZeroValue;
}

bool AcOriginalView::FScene::Capture(const FString& FileStem, FString& OutPath) const
{
	OutPath.Reset();
	if (!Widget || !Target.IsValid())
	{
		return false;
	}
	const FString Stem = FPaths::GetBaseFilename(FPaths::GetCleanFilename(FileStem));
	if (Stem.IsEmpty())
	{
		return false;
	}
	FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
	TArray<FColor> Pixels;
	FReadSurfaceDataFlags Flags(RCM_UNorm);
	Flags.SetLinearToGamma(false);
	if (!Resource || !Resource->ReadPixels(Pixels, Flags))
	{
		return false;
	}
	const FIntPoint Size = GetSize();
	const FTCHARToUTF8 Header(*FString::Printf(TEXT("P6\n%d %d\n255\n"), Size.X, Size.Y));
	TArray<uint8> Bytes;
	Bytes.Reserve(Header.Length() + Pixels.Num() * 3);
	Bytes.Append(reinterpret_cast<const uint8*>(Header.Get()), Header.Length());
	for (const FColor& Pixel : Pixels)
	{
		Bytes.Add(Pixel.R);
		Bytes.Add(Pixel.G);
		Bytes.Add(Pixel.B);
	}
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("OriginalViewProof");
	IFileManager::Get().MakeDirectory(*Directory, true);
	OutPath = FPaths::ConvertRelativePathToFull(Directory / (Stem + TEXT(".ppm")));
	return FFileHelper::SaveArrayToFile(Bytes, *OutPath);
}
