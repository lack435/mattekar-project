// #10210: a session that selects another content slot in one process reads that slot's models and dungeons.

#include "AcBoundMeshCorpus.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonDressing.h"
#include "AcDungeonTestLandblock.h"
#include "AcItemReplacement.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeRigidAnimation.h"
#include "AcRuntimeStaticMesh.h"
#include "AcSetupPartTable.h"
#include "AcTestScratch.h"
#include "AcWorldStreamer.h"
#include "Engine/StaticMesh.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

static constexpr uint32 SlotTestMesh = 0x01000002;
static constexpr uint32 SlotTestSurface = 0x08000001;
static constexpr uint32 SlotTestSetup = 0x02000001;

// A slot's corpus: the synthetic fixture, its rig as a Setup's part table, with these values in the same three records.
static FString WriteSlotCorpus(const TCHAR* Name, float VertexX, float PartX, float Luminosity)
{
	TArray<uint8> Bytes;
	const FString Fixture = FPaths::Combine(FPaths::ProjectDir(), TEXT("../tests/runtime_content/fixtures/synthetic-skeletal.accontent"));
	if (!FFileHelper::LoadFileToArray(Bytes, *Fixture))
	{
		return FString();
	}
	constexpr int32 IndexOffset = 256;
	constexpr int32 EntryBytes = 96;
	uint64 Records = 0;
	FMemory::Memcpy(&Records, Bytes.GetData() + 64, sizeof(Records));
	const auto Digest = [&Bytes](uint64 Offset, uint64 Count, int32 Target)
	{
		uint8 Hash[32]{};
		SHA256(Bytes.GetData() + Offset, static_cast<size_t>(Count), Hash);
		FMemory::Memcpy(Bytes.GetData() + Target, Hash, sizeof(Hash));
	};
	for (int32 Record = 0; Record < static_cast<int32>(Records); ++Record)
	{
		const int32 Entry = IndexOffset + Record * EntryBytes;
		uint16 Kind = 0;
		uint64 Offset = 0;
		uint64 Size = 0;
		FMemory::Memcpy(&Kind, Bytes.GetData() + Entry, sizeof(Kind));
		FMemory::Memcpy(&Offset, Bytes.GetData() + Entry + 16, sizeof(Offset));
		FMemory::Memcpy(&Size, Bytes.GetData() + Entry + 24, sizeof(Size));
		const auto Write = [&Bytes, Offset](int32 At, float Value) { FMemory::Memcpy(Bytes.GetData() + Offset + At, &Value, sizeof(Value)); };
		switch (static_cast<EAcRuntimeContentKind>(Kind))
		{
		case EAcRuntimeContentKind::StaticMesh:
			Write(112, VertexX); // the second vertex
			break;
		case EAcRuntimeContentKind::MaterialBinding:
			Write(36, Luminosity);
			break;
		case EAcRuntimeContentKind::Skeleton:
			Bytes[Entry] = static_cast<uint8>(EAcRuntimeContentKind::SetupParts);
			Write(148, PartX); // the second part
			break;
		default:
			break;
		}
		Digest(Offset, Size, Entry + 48);
	}
	Digest(IndexOffset, Records * EntryBytes, 136);
	Digest(0, 200, 200);
	const FString Path = FPaths::CreateTempFilename(*AcTestScratch::Dir(), Name, TEXT(".accontent"));
	return FFileHelper::SaveArrayToFile(Bytes, *Path) ? Path : FString();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSlotSwitchMeshTest, "Mattekar.Distribution.SlotSwitch.Meshes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSlotSwitchMeshTest::RunTest(const FString&)
{
	const FString First = WriteSlotCorpus(TEXT("slot-a"), 100.0f, 0.0f, 0.0f);
	const FString Second = WriteSlotCorpus(TEXT("slot-b"), 150.0f, 25.0f, 0.75f);
	const FString Payload = AcTestScratch::Dir() / TEXT("slot-item");
	const auto WritePayload = [&Payload](int32 Width)
	{
		return FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"format\":\"mattekar-authored-item-1\",\"vertices\":[")
			TEXT("[0,0,0,0,0,1,0,0],[%d,0,0,0,0,1,1,0],[0,1,0,0,0,1,0,1]],\"indices\":[0,1,2]}"), Width), *(Payload / TEXT("mesh.json")));
	};
	if (!TestTrue(TEXT("both slots are written"), !First.IsEmpty() && !Second.IsEmpty() && WritePayload(1)))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		AcItemReplacement::ForgetPayload(Payload);
		AcBoundMeshCorpus::SetPathForTesting(FString());
		AcBoundMeshCorpus::Reload();
	};
	const auto Check = [this](const TCHAR* Slot, float VertexX, float PartX, AcItemReplacement::EFinish Finish)
	{
		const FAcRuntimeStaticMeshData* Mesh = AcItemReplacement::FindClassicMesh(SlotTestMesh);
		TestTrue(FString::Printf(TEXT("%s: its mesh"), Slot), Mesh && Mesh->Vertices.Num() == 3 && Mesh->Vertices[1].Position.X == VertexX);
		const FAcRuntimeRigidRigData* Parts = AcSetupPartTable::Find(SlotTestSetup);
		TestTrue(FString::Printf(TEXT("%s: where its part stands"), Slot), Parts && Parts->Parts.Num() == 2 &&
			Parts->Parts[1].BindTransform.GetTranslation().X == PartX);
		TestTrue(FString::Printf(TEXT("%s: its surface's finish"), Slot), AcItemReplacement::FindClassicFinish(SlotTestSurface).Kind == Finish);
	};
	const auto PayloadWidth = [&Payload]()
	{
		const FAcRuntimeStaticMeshData* Mesh = AcItemReplacement::FindPayloadMesh(Payload, 0);
		return Mesh ? Mesh->Vertices[1].Position.X : -1.0f;
	};

	AcBoundMeshCorpus::SetPathForTesting(First);
	AcBoundMeshCorpus::Reload();
	Check(TEXT("the first slot"), 100.0f, 0.0f, AcItemReplacement::EFinish::Plain);
	const float FirstWidth = PayloadWidth();
	TestTrue(TEXT("an item's payload is read"), FirstWidth > 0.0f && WritePayload(2));

	AcBoundMeshCorpus::SetPathForTesting(Second);
	AcBoundMeshCorpus::Reload();
	Check(TEXT("the second slot, by the same ids"), 150.0f, 25.0f, AcItemReplacement::EFinish::Glow);
	TestEqual(TEXT("payloads take their finishes from the new slot, so they are read again"), PayloadWidth(), FirstWidth * 2.0f);

	// A worker still reading the slot that was left lands in nothing.
	AcBoundMeshCorpus::SetPathForTesting(First);
	AcBoundMeshCorpus::Reload();
	AcItemReplacement::PrepareClassicMesh(SlotTestMesh);
	AcBoundMeshCorpus::SetPathForTesting(Second);
	AcBoundMeshCorpus::Reload();
	const double Deadline = FPlatformTime::Seconds() + 10.0;
	while (!AcItemReplacement::PrepareClassicMesh(SlotTestMesh) && FPlatformTime::Seconds() < Deadline)
	{
		FPlatformProcess::Sleep(0.001f);
	}
	Check(TEXT("the second slot, after a read left running"), 150.0f, 25.0f, AcItemReplacement::EFinish::Glow);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSlotSwitchDungeonTest, "Mattekar.Distribution.SlotSwitch.Dungeons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSlotSwitchDungeonTest::RunTest(const FString&)
{
	constexpr uint32 Word = FAcDungeonTestLandblock::Word;
	constexpr uint32 Shared = (Word << 16) | 0x100;
	constexpr uint32 OnlyFirst = (Word << 16) | 0x101;
	constexpr uint32 OnlySecond = (Word << 16) | 0x102;
	TStrongObjectPtr<UAcWorldStreamer> Streamer(NewObject<UAcWorldStreamer>());
	UAcDungeonDressing* const Dressing = NewObject<UAcDungeonDressing>(Streamer.Get());
	FAcDungeonTestLandblock Landblock(*Streamer, *Dressing);
	const UAcDungeonGenerationService* const Service = Landblock.Service;
	ON_SCOPE_EXIT { Dressing->Reset(); };

	TestTrue(TEXT("the first slot's landblock is dressed"), Landblock.SelectExport({{0x100, 0x00010000}, {0x101, 0x00020000}}) && Landblock.Generate());
	TestEqual(TEXT("by its rooms"), Landblock.Shape(Shared), 0x00010000u);
	TestTrue(TEXT("each of them"), Service->HasFit(OnlyFirst));
	// The meshes made per room shape are the first slot's too, built or on their way.
	UStaticMesh* const Mesh = NewObject<UStaticMesh>(Dressing);
	Dressing->MossMeshes.Add(1, Mesh);
	Dressing->SanctuaryMeshes.Add(1, Mesh);
	Dressing->DrudgeHallMeshes.Add(FIntVector4(1, 0, 0, 0), Mesh);
	Dressing->PendingMoss.Add(2);

	Streamer->ReloadLocalWorldData();
	TestTrue(TEXT("no shape's mesh outlives its slot"), Dressing->MossMeshes.IsEmpty() && Dressing->SanctuaryMeshes.IsEmpty() &&
		Dressing->DrudgeHallMeshes.IsEmpty() && Dressing->PendingMoss.IsEmpty());
	TestTrue(TEXT("the second slot's landblock, of the same number, is dressed"),
		Landblock.SelectExport({{0x100, 0x00030000}, {0x102, 0x00020000}}) && Landblock.Generate());
	TestEqual(TEXT("by its own rooms"), Landblock.Shape(Shared), 0x00030000u);
	TestTrue(TEXT("the added one too"), Service->HasFit(OnlySecond));
	TestFalse(TEXT("and none it does not have"), Service->HasFit(OnlyFirst));

	// A worker still generating for the slot that was left lands in nothing.
	Streamer->ReloadLocalWorldData();
	Landblock.SelectExport({{0x100, 0x00010000}, {0x101, 0x00020000}});
	Dressing->Prefetch(Word);
	Streamer->ReloadLocalWorldData();
	TestTrue(TEXT("dressed again"), Landblock.SelectExport({{0x100, 0x00030000}, {0x102, 0x00020000}}) && Landblock.Generate());
	TestEqual(TEXT("still by the selected slot's rooms"), Landblock.Shape(Shared), 0x00030000u);
	TestFalse(TEXT("with nothing of the one left"), Service->HasFit(OnlyFirst));
	return true;
}

#endif
