#include "AcBridgeReader.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAnimationPartReaderTest,
	"Mattekar.Bridge.Reader.AnimationPartPair",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAnimationPartReaderTest::RunTest(const FString&)
{
	auto Source = MakeUnique<AcBridgeFrame>();
	auto Out = MakeUnique<AcBridgeFrame>();
	auto Parts = MakeUnique<AcAnimationPartFrame>();
	auto OutParts = MakeUnique<AcAnimationPartFrame>();
	Source->header.seq = 2;
	Source->header.frame_index = Parts->frame_index = 73;
	Source->header.object_count = Parts->object_count = 1;
	Parts->pose_count = 8;
	Parts->ranges[0] = {42, 0x0200004E, 0x03000761, 9, 34, 26, 0, AC_ANIMATION_PART_COMPLETE};
	Parts->poses[7].origin.x = 12.5f;
	Parts->poses[8].origin.x = 999.0f;
	TestTrue(TEXT("World and suffix copy together"), FAcBridgeReader::CopyPublishedFrame(
		*Source, *Out, Parts.Get(), OutParts.Get()));
	TestEqual(TEXT("Paired frame index"), OutParts->frame_index, Out->header.frame_index);
	TestEqual(TEXT("Suffix boundary"), OutParts->ranges[0].first_part, 26u);
	TestEqual(TEXT("Last published pose copied"), OutParts->poses[7].origin.x, 12.5f);
	TestEqual(TEXT("Unpublished pose untouched"), OutParts->poses[8].origin.x, 0.0f);
	Parts->frame_index = 72;
	TestFalse(TEXT("Mismatched frame pair rejected"), FAcBridgeReader::CopyPublishedFrame(
		*Source, *Out, Parts.Get(), OutParts.Get()));
	Parts->frame_index = 73;
	Parts->object_count = 2;
	TestFalse(TEXT("Mismatched object count rejected"), FAcBridgeReader::CopyPublishedFrame(
		*Source, *Out, Parts.Get(), OutParts.Get()));
	Parts->object_count = 1;
	Parts->pose_count = AC_ANIMATION_MAX_POSES + 1;
	TestFalse(TEXT("Unbounded pose count rejected"), FAcBridgeReader::CopyPublishedFrame(
		*Source, *Out, Parts.Get(), OutParts.Get()));
	Parts->pose_count = 0;
	Source->header.seq = 3;
	TestFalse(TEXT("World write in progress fences both buffers"), FAcBridgeReader::CopyPublishedFrame(
		*Source, *Out, Parts.Get(), OutParts.Get()));
	Source->header.seq = 4;
	TestTrue(TEXT("Empty suffix frame remains a valid pair"), FAcBridgeReader::CopyPublishedFrame(
		*Source, *Out, Parts.Get(), OutParts.Get()));
	TestEqual(TEXT("Empty pose count is delivered"), OutParts->pose_count, 0u);
	TestFalse(TEXT("A half-specified pair is refused"), FAcBridgeReader::CopyPublishedFrame(
		*Source, *Out, Parts.Get(), nullptr));
	return true;
}
#endif
