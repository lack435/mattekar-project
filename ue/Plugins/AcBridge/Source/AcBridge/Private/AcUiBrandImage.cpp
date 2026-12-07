#include "AcUiBrandImage.h"

#include "AcBridgeLog.h"

#include "Containers/Set.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Misc/Paths.h"
#include "Styling/SlateBrush.h"

namespace AcUiBrandImage
{
	static const TCHAR* const EmblemFile = TEXT("mattekar_emblem.png");
	static const TCHAR* const MonoEmblemFile = TEXT("mattekar_emblem_mono.png");

	FString BrandDirectory()
	{
		return FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Slate/Brand/Mattekar"));
	}

	static bool MakeFileBrush(const FString& Directory, const TCHAR* File, float Size, FSlateBrush& OutBrush)
	{
		const FString Path = FPaths::Combine(Directory, File);
		// Slate draws a file brush only when a style registered it (or it is dynamically loaded), so
		// the file becomes a transient texture the brush holds; the widget's brush keeps it alive.
		UTexture2D* Texture = IFileManager::Get().FileExists(*Path) ? FImageUtils::ImportFileAsTexture2D(Path) : nullptr;
		if (Texture == nullptr)
		{
			static TSet<FString> Reported;
			bool bAlreadyReported = false;
			Reported.Add(Path, &bAlreadyReported);
			if (!bAlreadyReported)
			{
				UE_LOG(LogAcUi, Warning, TEXT("Brand: %s not found or unreadable; the emblem is not shown"), *Path);
			}
			return false;
		}
		// The PNG's pixels are sRGB; read as linear, Slate would encode them again and wash them out.
		if (!Texture->SRGB)
		{
			Texture->SRGB = true;
			Texture->UpdateResource();
		}
		FSlateBrush Brush;
		Brush.SetResourceObject(Texture);
		Brush.ImageSize = FVector2D(Size, Size);
		Brush.DrawAs = ESlateBrushDrawType::Image;
		OutBrush = Brush;
		return true;
	}

	bool MakeEmblemBrush(const FString& Directory, float Size, FSlateBrush& OutBrush)
	{
		return MakeFileBrush(Directory, EmblemFile, Size, OutBrush);
	}

	bool MakeMonoEmblemBrush(const FString& Directory, float Size, FSlateBrush& OutBrush)
	{
		return MakeFileBrush(Directory, MonoEmblemFile, Size, OutBrush);
	}
}
