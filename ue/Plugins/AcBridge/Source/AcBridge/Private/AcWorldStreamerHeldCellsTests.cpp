#if WITH_DEV_AUTOMATION_TESTS
#include "AcWorldStreamer.h"

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldStreamerHeldCellsParseTest,
	"Mattekar.Streaming.WorldStreamer.HeldCellsParse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerHeldCellsParseTest::RunTest(const FString&)
{
	TSet<uint32> Landblocks;
	FString Error;
	TestTrue(TEXT("a landblock and a cell id parse"),
		UAcWorldStreamer::ParseHeldEnvCellBlocks({TEXT("0x019E"), TEXT("01F30158")}, Landblocks, Error));
	TestEqual(TEXT("two landblocks"), Landblocks.Num(), 2);
	TestTrue(TEXT("a landblock is taken as given"), Landblocks.Contains(0x019Eu));
	TestTrue(TEXT("a cell id names its landblock"), Landblocks.Contains(0x01F3u));
	TestTrue(TEXT("a short landblock keeps its value"),
		UAcWorldStreamer::ParseHeldEnvCellBlocks({TEXT("0x11A")}, Landblocks, Error) && Landblocks.Contains(0x011Au));
	TestTrue(TEXT("off releases everything"),
		UAcWorldStreamer::ParseHeldEnvCellBlocks({TEXT("OFF")}, Landblocks, Error) && Landblocks.IsEmpty());
	TestFalse(TEXT("no arguments is a usage error"), UAcWorldStreamer::ParseHeldEnvCellBlocks({}, Landblocks, Error));
	TestFalse(TEXT("a non-hex word is refused"), UAcWorldStreamer::ParseHeldEnvCellBlocks({TEXT("hideout")}, Landblocks, Error));
	TestFalse(TEXT("more than a cell id is refused"),
		UAcWorldStreamer::ParseHeldEnvCellBlocks({TEXT("0x019E01240")}, Landblocks, Error));
	return true;
}
#endif
