#include "AcOriginalViewUiLayout.h"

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
