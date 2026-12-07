#include "AcRuntimeAnimCodec.h"
#include "AcRuntimeAnimSequence.h"
#include "AcRuntimeSkeletalMesh.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Animation/Skeleton.h"
#include "Curves/CurveFloat.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/ResourceSize.h"
#include "Serialization/ArchiveCountMem.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeRigPersistenceTest,
	"AcBridge.RuntimeRig.Persistence", EAutomationTestFlags::EditorContext
	| EAutomationTestFlags::EngineFilter)

bool FAcRuntimeRigPersistenceTest::RunTest(const FString&)
{
	// Entirely synthetic inputs: the regression must not itself ship retail poses.
	FAcRuntimeSkeletalMeshData Data;
	Data.Bones.Add({TEXT("SyntheticRoot"), INDEX_NONE, FTransform(FVector(3, 7, 11))});
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FAcRuntimeSkinnedVertex Vertex;
		Vertex.Position = FVector3f(Index == 1 ? 10 : 0, Index == 2 ? 10 : 0, 0);
		Data.Vertices.Add(Vertex);
	}
	Data.Indices = {0, 1, 2};
	USkeleton* Skeleton = nullptr;
	FString Error;
	TStrongObjectPtr<USkeletalMesh> Mesh(FAcRuntimeSkeletalMesh::Build(Data, Skeleton, Error));
	if (!TestNotNull(*Error, Mesh.Get()))
	{
		return false;
	}
	TStrongObjectPtr<UAcRuntimeAnimSequence> Sequence(UAcRuntimeAnimSequence::CreateRuntime());
	TStrongObjectPtr<UAcRuntimeAnimCodec> Codec(NewObject<UAcRuntimeAnimCodec>());
	const FTransform3f Poses[] = {
		FTransform3f::Identity, FTransform3f(FVector3f(13, 17, 19))};
	TArray<uint8> Stream;
	Stream.Append(reinterpret_cast<const uint8*>(Poses), sizeof(Poses));
	if (!TestTrue(*Error, Sequence->BuildRuntime(Skeleton, Codec.Get(), MoveTemp(Stream),
		1, 2, FFrameRate(30, 1), 1.0 / 30.0, Error)))
	{
		return false;
	}
	FArchiveCountMem MemoryCount(Sequence.Get());
	TestFalse(TEXT("runtime sequence memory accounting succeeds"), MemoryCount.IsError());
	FResourceSizeEx ResourceSize(EResourceSizeMode::EstimatedTotal);
	Sequence->GetResourceSizeEx(ResourceSize);
	TestTrue(TEXT("estimated total accounts for the sequence"),
		ResourceSize.GetTotalMemoryBytes() > 0);

	// The codec must satisfy Unreal's byte-count contract for nonempty buffers,
	// including calls made by memory accounting. It is not a persistence gate.
	TUniquePtr<ICompressedAnimData> AnimationData = Codec->AllocateAnimData();
	TArray<uint8> Input;
	Input.Append(reinterpret_cast<const uint8*>(Poses), sizeof(Poses));
	TArray<uint8> Exported;
	FMemoryWriter Writer(Exported, true);
	Codec->ByteSwapOut(*AnimationData, Input, Writer);
	TestFalse(TEXT("codec byte copying succeeds"), Writer.IsError());
	TestTrue(TEXT("codec preserves the supplied bytes"), Exported == Input);
	TArray<uint8> TransactionBytes;
	FObjectWriter TransactionWriter(TransactionBytes);
	TransactionWriter.SetIsTransacting(true);
	Sequence->Serialize(TransactionWriter);
	TestFalse(TEXT("nonpersistent transaction serialization succeeds"), TransactionWriter.IsError());
	AddExpectedMessage(TEXT("Refusing persistent runtime animation serialization:"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
	TArray<uint8> SerializedSequence;
	FMemoryWriter SequenceWriter(SerializedSequence, true);
	Sequence->Serialize(SequenceWriter);
	TestTrue(TEXT("direct persistent sequence serialization fails"), SequenceWriter.IsError());
	TestTrue(TEXT("sequence serialization writes no data"), SerializedSequence.IsEmpty());

	// Reparent into a real saveable package and request every standalone object.
	// The normal authored object must save; none of the runtime objects may export.
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	TStrongObjectPtr<UPackage> Package(CreatePackage(
		*(TEXT("/Game/RuntimeRigPersistenceTest_") + Id)));
	UCurveFloat* Authored = NewObject<UCurveFloat>(Package.Get(), TEXT("AuthoredControl"),
		RF_Public | RF_Standalone);
	const FString Filename = FPaths::ProjectSavedDir() / (TEXT("RuntimeRigPersistenceTest_")
		+ Id + TEXT(".uasset"));
	ON_SCOPE_EXIT
	{
		// Include the authored control and engine-created metadata as well as the
		// runtime objects; no standalone test asset may survive in the editor.
		ForEachObjectWithOuter(Package.Get(), [](UObject* Object)
		{
			Object->ClearFlags(RF_Public | RF_Standalone);
			Object->MarkAsGarbage();
		}, true);
		Package->SetDirtyFlag(false);
		Package->ClearFlags(RF_Standalone);
		Package->MarkAsGarbage();
		IFileManager::Get().Delete(*Filename);
	};
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	Args.bSlowTask = false;
	if (!TestTrue(TEXT("authored control package saves"),
		UPackage::SavePackage(Package.Get(), Authored, *Filename, Args)))
	{
		return false;
	}
	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Filename));
	if (!TestNotNull(TEXT("saved package can be inspected"), Reader.Get()))
	{
		return false;
	}
	FPackageFileSummary Summary;
	*Reader << Summary;
	TestFalse(TEXT("saved package header is readable"), Reader->IsError());
	TestTrue(TEXT("authored control produces package exports"), Summary.ExportCount > 0);
	Reader->Close();
	const int32 AuthoredExportCount = Summary.ExportCount;
	UObject* RuntimeObjects[] = {Mesh.Get(), Skeleton, Sequence.Get(), Codec.Get()};
	for (UObject* Object : RuntimeObjects)
	{
		TestTrue(TEXT("runtime object is explicitly transient"), Object->HasAnyFlags(RF_Transient));
		if (!TestTrue(TEXT("fixture reparent succeeds"), Object->Rename(nullptr, Package.Get(),
			REN_DontCreateRedirectors | REN_NonTransactional)))
		{
			return false;
		}
		Object->SetFlags(RF_Public | RF_Standalone);
	}
	if (!TestTrue(TEXT("package still saves with runtime objects present"),
		UPackage::SavePackage(Package.Get(), Authored, *Filename, Args)))
	{
		return false;
	}
	Reader.Reset(IFileManager::Get().CreateFileReader(*Filename));
	if (!TestNotNull(TEXT("contaminated package can be inspected"), Reader.Get()))
	{
		return false;
	}
	*Reader << Summary;
	TestFalse(TEXT("contaminated package header is readable"), Reader->IsError());
	// UE may add its own metadata export. Compare to the authored save rather
	// than assuming an engine-version-specific number of auxiliary objects.
	TestEqual(TEXT("runtime objects add no package exports"), Summary.ExportCount, AuthoredExportCount);
	Reader->Close();
	// The engine continues into the duplicate reader after a writer error. Both
	// sides must refuse; the returned default-state object must contain no rig/clip.
	UAcRuntimeAnimSequence* Duplicate = DuplicateObject<UAcRuntimeAnimSequence>(
		Sequence.Get(), Package.Get());
	if (TestNotNull(TEXT("duplication completes without an archive overread"), Duplicate))
	{
		TestNull(TEXT("duplicate carries no source skeleton"), Duplicate->GetSkeleton());
		TestEqual(TEXT("duplicate carries no source animation duration"),
			Duplicate->GetPlayLength(), GetDefault<UAcRuntimeAnimSequence>()->GetPlayLength());
	}
	// The sequence has a serialization gate in addition to its transient flag.
	Sequence->ClearFlags(RF_Transient);
	TestFalse(TEXT("sequence save fails even after clearing RF_Transient"),
		UPackage::SavePackage(Package.Get(), Authored, *Filename, Args));
	Sequence->SetFlags(RF_Transient);
	return true;
}
#endif
