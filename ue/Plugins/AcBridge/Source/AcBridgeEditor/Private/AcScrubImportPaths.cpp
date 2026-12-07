#include "AcBridgeEditorLog.h"
#include "AcImportPathScrub.h"
#include "AcScrubImportPathsCommandlet.h"

#include "Misc/FileHelper.h"
#include "Misc/Parse.h"

int32 UAcScrubImportPathsCommandlet::Main(const FString& Params)
{
	FString ListFile;
	if (!FParse::Value(*Params, TEXT("List="), ListFile))
	{
		UE_LOG(LogAcBridgeEditor, Error, TEXT("AcScrubImportPaths: usage -List=<file> [-DryRun]"));
		return 1;
	}
	TArray<FString> Packages;
	if (!FFileHelper::LoadFileToStringArray(Packages, *ListFile))
	{
		UE_LOG(LogAcBridgeEditor, Error, TEXT("AcScrubImportPaths: cannot read %s"), *ListFile);
		return 1;
	}
	TArray<FString> Report;
	const int32 Failed = UAcImportPathScrub::ScrubImportPaths(Packages, FParse::Param(*Params, TEXT("DryRun")), Report);
	for (const FString& Line : Report)
	{
		UE_LOG(LogAcBridgeEditor, Display, TEXT("AcScrubImportPaths: %s"), *Line);
	}
	UE_LOG(LogAcBridgeEditor, Display, TEXT("AcScrubImportPaths: done failed=%d"), Failed);
	return Failed == 0 ? 0 : 1;
}
