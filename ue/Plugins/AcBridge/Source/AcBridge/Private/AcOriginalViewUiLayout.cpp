#include "AcOriginalViewUiLayout.h"

#include "AcBridgeLog.h"
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

FString FindOriginalViewDatDirectory(const FString& ProjectDirectory)
{
#if WITH_EDITOR
	return FPaths::ConvertRelativePathToFull(ProjectDirectory / TEXT("../dat"));
#else
	FString Directory = ProjectDirectory;
	FPaths::NormalizeDirectoryName(Directory);
	while (!Directory.IsEmpty())
	{
		const FString Parent = FPaths::GetPath(Directory);
		if (FPaths::GetCleanFilename(Directory) == TEXT("versions"))
		{
			FString Json;
			TSharedPtr<FJsonObject> Settings;
			FString DatDirectory;
			if (FFileHelper::LoadFileToString(Json, *(Parent / TEXT("update.json")))
				&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Settings)
				&& Settings && Settings->TryGetStringField(TEXT("dat"), DatDirectory))
			{
				return DatDirectory;
			}
			break;
		}
		if (Parent == Directory)
		{
			break;
		}
		Directory = Parent;
	}
	return {};
#endif
}

FAcOriginalViewUiLayout::FAcOriginalViewUiLayout(uint32 LayoutId)
	: Pending(Async(EAsyncExecution::ThreadPool,
		[LayoutId, ProjectDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())]()
			-> TOptional<AcCore::FUiLayoutDat>
		{
			const FString Directory = FindOriginalViewDatDirectory(ProjectDirectory);
			AcCore::FUiLayoutDat Result;
			if (!Directory.IsEmpty() && AcCore::ReadUiLayoutDat(std::filesystem::path(*Directory), LayoutId, Result))
			{
				return MoveTemp(Result);
			}
			UE_LOG(LogAcBridge, Warning, TEXT("Original View UI layout 0x%08X unavailable; using native layout."), LayoutId);
			return {};
		}))
{
}

const AcCore::FUiLayoutDat* FAcOriginalViewUiLayout::GetLayout()
{
	if (Pending.IsValid() && Pending.IsReady())
	{
		Layout = Pending.Consume();
	}
	return Layout.IsSet() ? &Layout.GetValue() : nullptr;
}
