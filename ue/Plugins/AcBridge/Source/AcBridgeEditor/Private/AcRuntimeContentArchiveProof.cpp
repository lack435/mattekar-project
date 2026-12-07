#include "AcBridgeEditorLog.h"
#include "AcRuntimeContentArchiveProofCommandlet.h"
#include "AcRuntimeContentArchiveProof.h"

int32 UAcRuntimeContentArchiveProofCommandlet::Main(const FString& Params)
{
	FString Result;
	FString ArchivePath;
	FString SourceText;
	const bool bTextureProof =
		FParse::Value(*Params, TEXT("Archive="), ArchivePath) &&
		FParse::Value(*Params, TEXT("SourceId="), SourceText);
	FString Kind;
	FParse::Value(*Params, TEXT("Kind="), Kind);
	FString MotionText;
	FParse::Value(*Params, TEXT("MotionKey="), MotionText);
	MotionText.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
	const uint32 MotionKey = static_cast<uint32>(FCString::Strtoui64(*MotionText, nullptr, 16));
	FString CookedAsset;
	const bool bHasCookedAsset =
		FParse::Value(*Params, TEXT("CookedAsset="), CookedAsset);
	uint32 SourceId = 0;
	if (bTextureProof)
	{
		SourceText.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
		SourceId = static_cast<uint32>(FCString::Strtoui64(*SourceText, nullptr, 16));
	}
	const bool bPassed = bTextureProof
		? (Kind.Equals(TEXT("rigid"), ESearchCase::IgnoreCase)
			? RunAcRuntimeRigidAnimationProof(ArchivePath, SourceId, MotionKey, Result)
			: Kind.Equals(TEXT("sound"), ESearchCase::IgnoreCase)
			? RunAcRuntimeSoundProof(ArchivePath, SourceId, Result)
			: Kind.Equals(TEXT("bound-static"), ESearchCase::IgnoreCase)
			? RunAcRuntimeBoundStaticMeshProof(ArchivePath, SourceId, Result)
			: Kind.Equals(TEXT("static"), ESearchCase::IgnoreCase)
			? RunAcRuntimeStaticMeshProof(ArchivePath, SourceId, Result,
				bHasCookedAsset ? &CookedAsset : nullptr)
			: RunAcRuntimeTextureProof(ArchivePath, SourceId, Result))
		: RunAcRuntimeContentArchiveProof(Result);
	if (bPassed)
	{
		UE_LOG(LogAcBridgeEditor, Display, TEXT("AC_RUNTIME_CONTENT_ARCHIVE_TEST %s"), *Result);
		return 0;
	}
	UE_LOG(LogAcBridgeEditor, Error, TEXT("AC_RUNTIME_CONTENT_ARCHIVE_TEST %s"), *Result);
	return 1;
}
