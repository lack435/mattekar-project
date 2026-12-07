#include "AcPayloadMeshBakeCommandlet.h"

#include "AcCreaturePayloadMeshBake.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcPayloadMeshBake, Log, All);

int32 UAcPayloadMeshBakeCommandlet::Main(const FString& Params)
{
	// One directory, or a list file of them (one per line) so a batch of payloads pays for one editor start.
	TArray<FString> Directories;
	FString Directory;
	FString ListFile;
	if (FParse::Value(*Params, TEXT("Directory="), Directory))
	{
		Directories.Add(Directory);
	}
	else if (FParse::Value(*Params, TEXT("DirectoryList="), ListFile))
	{
		FFileHelper::LoadFileToStringArray(Directories, *ListFile);
	}
	Directories.RemoveAll([](const FString& Line) { return Line.TrimStartAndEnd().IsEmpty(); });
	if (Directories.IsEmpty())
	{
		UE_LOG(LogAcPayloadMeshBake, Error,
			TEXT("Usage: -run=AcBridgeEditor.AcPayloadMeshBake -Directory=<payload directory> | -DirectoryList=<file>"));
		return 1;
	}
	for (const FString& Line : Directories)
	{
		const FString Target = Line.TrimStartAndEnd();
		if (!IFileManager::Get().DirectoryExists(*Target))
		{
			UE_LOG(LogAcPayloadMeshBake, Error, TEXT("AC_PAYLOAD_MESH failed %s: no such directory"), *Target);
			return 1;
		}
		int64 Bytes = 0;
		FString Error;
		if (!AcBakeCreaturePayloadMesh(Target, Bytes, Error))
		{
			UE_LOG(LogAcPayloadMeshBake, Error, TEXT("AC_PAYLOAD_MESH failed %s: %s"), *Target, *Error);
			return 1;
		}
		UE_LOG(LogAcPayloadMeshBake, Display, TEXT("AC_PAYLOAD_MESH baked %s (%lld bytes)"), *Target, Bytes);
	}
	return 0;
}
