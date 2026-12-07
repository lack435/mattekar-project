#if WITH_DEV_AUTOMATION_TESTS

#include "AcOlthoiWideRoomReference.h"
#include "AcWorldStreamerTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Compression.h"
#include "ProceduralMeshComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiWideRoomReferenceTest, "AcBridge.Dungeons.OlthoiWideRoom.Reference",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiWideRoomReferenceTest::RunTest(const FString&)
{
	TArray<uint8> Raw;
	const auto Append = [&Raw](const void* Data, int32 Size)
	{
		Raw.Append(static_cast<const uint8*>(Data), Size);
	};
	for (int32 Level = 0; Level < 4; ++Level)
	{
		const uint32 Counts[] = {3, 3};
		Append(Counts, sizeof(Counts));
		const float Vertices[] = {0,0,0, 0,0, .2f,.3f,.4f,1, 100,0,0, 1,0, .2f,.3f,.4f,1,
			0,100,0, 0,1, .2f,.3f,.4f,1};
		Append(Vertices, sizeof(Vertices));
		const uint32 Indices[] = {0,2,1};
		Append(Indices, sizeof(Indices));
	}
	int32 Size = FCompression::CompressMemoryBound(NAME_Zlib, Raw.Num());
	TArray<uint8> Compressed;
	Compressed.SetNumUninitialized(Size);
	TestTrue(TEXT("fixture compressed"), FCompression::CompressMemory(NAME_Zlib, Compressed.GetData(), Size, Raw.GetData(), Raw.Num()));
	Compressed.SetNum(Size);
	const FString Index = FString::Printf(TEXT("{\"cells\":{\"65792\":{\"record\":0,\"shape\":7,\"surfaces\":[134218950],")
		TEXT("\"position\":[0,0,0],\"rotation\":[1,0,0,0],\"neighbors\":[257]}},\"records\":[{\"pieces\":[{")
		TEXT("\"name\":\"floor\",\"offset\":0,\"size\":%d,\"raw_size\":%d,\"material\":")
		TEXT("\"/Game/Mattekar/Rendition/WorldArt/Dungeons/Test/M_floor\",\"swaps_cm\":[2500,6000,15000]}]}]}"), Size, Raw.Num());
	const FTCHARToUTF8 Utf8(*Index);
	TArray<uint8> Bytes;
	Bytes.Append(reinterpret_cast<const uint8*>("ACOF"), 4);
	const uint32 Version = 1;
	Bytes.Append(reinterpret_cast<const uint8*>(&Version), 4);
	const uint64 Length = Utf8.Length();
	Bytes.Append(reinterpret_cast<const uint8*>(&Length), 8);
	Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	Bytes.Append(Compressed);
	FAcOlthoiWideRoomReference Cache;
	TestTrue(TEXT("valid reference parsed"), Cache.Parse(TArray<uint8>(Bytes)));
	FAcEnvCell Cell;
	Cell.ShapeKey = 7;
	Cell.Surfaces.Add(0x080004C6);
	Cell.Portals.AddDefaulted_GetRef().OtherCell = 257;
	TestEqual(TEXT("actual extracted binding admitted"), Cache.Find(65792, Cell), 0);
	Cell.Surfaces[0] = 0x08000112;
	TestEqual(TEXT("another finish rejected"), Cache.Find(65792, Cell), INDEX_NONE);
	Cell.Surfaces[0] = 0x080004C6;
	Cell.Portals[0].OtherCell = 258;
	TestEqual(TEXT("changed adjacency rejected"), Cache.Find(65792, Cell), INDEX_NONE);
	TArray<FProcMeshSection> Levels;
	TestTrue(TEXT("four levels decode"), Cache.ReadLevels(*Cache.FindRecord(0)->GetArrayField(TEXT("pieces"))[0]->AsObject(), Levels));
	TestEqual(TEXT("four automatic levels"), Levels.Num(), 4);
	if (Levels.Num() == 4)
	{
		TestEqual(TEXT("clockwise face preserved"), Levels[0].ProcIndexBuffer[1], 2u);
		TestTrue(TEXT("basis points into playable space"), Levels[0].ProcVertexBuffer[0].Normal.Z > .99);
		TestEqual(TEXT("metric UV preserved"), Levels[0].ProcVertexBuffer[1].UV0, FVector2D(1,0));
	}
	Bytes.SetNum(12);
	TestFalse(TEXT("truncated reference rejected"), Cache.Parse(MoveTemp(Bytes)));
	TestNull(TEXT("failed reload clears previous records"), Cache.FindRecord(0));
	return true;
}

#endif
