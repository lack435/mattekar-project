#include "AcNativeWorldFrame.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcRemoteMovement.h"
#include "AcCore/AcShadowState.h"
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static bool ConsumeAttachmentObject(AcCore::FShadowState& World, uint32 Id, uint32 Parent, uint32 PlacementId = 0)
{
	using namespace AcCore;
	std::vector<uint32> Words{CreateObjectMessageType, Id, 0x11,
		PhysicsDescFlags::HasSetup | PhysicsDescFlags::HasScale | PhysicsDescFlags::HasAnimationFrame |
		(Parent ? PhysicsDescFlags::HasParent : PhysicsDescFlags::HasPosition), 0};
	Words.push_back(PlacementId);
	if (!Parent)
	{
		Words.insert(Words.end(), {0x12340001, 0x41200000, 0x41A00000, 0, 0x3F800000, 0, 0, 0});
	}
	Words.push_back(0x02000001);
	if (Parent)
	{
		Words.insert(Words.end(), {Parent, 10});
	}
	Words.insert(Words.end(), {Parent ? 0x3F000000u : 0x3F800000u, 0, 0, 0, 0, 1, 0, 0, 0, Parent ? 1u : 0x10u, 0});
	FInboundMessage Message;
	return World.Consume(reinterpret_cast<const uint8*>(Words.data()), Words.size() * sizeof(uint32), Message) == EInboundDecode::Decoded;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAttachmentPublicationTest,
	"Mattekar.NativeCore.WorldPublication.Attachments",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAttachmentPublicationTest::RunTest(const FString& Parameters)
{
	using namespace AcCore;
	FShadowState World;
	const uint32 PlayerWords[]{CreatePlayerMessageType, 100};
	FInboundMessage Message;
	TestTrue(TEXT("player identity"), World.Consume(reinterpret_cast<const uint8*>(PlayerWords), sizeof(PlayerWords), Message) == EInboundDecode::Decoded);
	TestTrue(TEXT("local holder"), ConsumeAttachmentObject(World, 100, 0));
	TestTrue(TEXT("local held item without world position"), ConsumeAttachmentObject(World, 200, 100, 6));
	TestTrue(TEXT("remote holder"), ConsumeAttachmentObject(World, 300, 0));
	TestTrue(TEXT("remote held item"), ConsumeAttachmentObject(World, 301, 300, 7));
	std::vector<FRemoteObjectAttachment> Attachments{
		{200, 1, 100, 8, 10, {{0.25f, 0.5f, 0}, 1}, {0x12340001, {12, 20, 3}, {1}}, 1},
		{301, 1, 300, 9, 10, {{0, 1, 0}, 1}, {0x12340001, {10, 21, 4}, {1}}, 1, 7},
	};
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	TUniquePtr<AcAttachmentFrame> Companion = MakeUnique<AcAttachmentFrame>();
	TUniquePtr<AcTranslucencyFrame> Translucency = MakeUnique<AcTranslucencyFrame>();
	std::vector<FRemoteMovementSnapshot> Remote(1);
	Remote[0].ObjectId = 301;
	Remote[0].Instance = 1;
	Remote[0].Translucency = {1, 1, 0.5f, 0.5f};
	uint16 Teleport = 0;
	TestTrue(TEXT("paired world builds"), AcBuildNativeWorldFrame(World, 100, *Frame, Teleport,
		nullptr, &Remote, {}, nullptr, Translucency.Get(), &Attachments, Companion.Get()));
	TestEqual(TEXT("holders and children appear once"), Frame->header.object_count, 4u);
	TestEqual(TEXT("both children have paired records"), Companion->count, 2u);
	TestEqual(TEXT("local held identity"), Frame->objects[2].object_id, 200u);
	TestEqual(TEXT("held item world fallback"), Frame->objects[2].origin.x, 12.0f);
	TestEqual(TEXT("held item's own scale"), Frame->objects[2].scale, 0.5f);
	TestEqual(TEXT("missing placement publishes its resolved Default"), Frame->objects[2].placement_id, 0u);
	TestEqual(TEXT("existing remote placement is preserved"), Frame->objects[3].placement_id, 7u);
	TestEqual(TEXT("parent part"), Companion->records[0].parent_part, 8u);
	TestEqual(TEXT("holding location"), Companion->records[0].location_id, 10u);
	TestEqual(TEXT("unscaled relative origin"), Companion->records[0].origin.x, 0.25f);
	TestEqual(TEXT("held fade coexists with attachment"), Translucency->count, 1u);
	TestEqual(TEXT("held fade identity"), Translucency->objects[0].object_id, 301u);
	TestEqual(TEXT("held fade value"), Translucency->objects[0].max_translucency, 0.5f);
	// A reused part frame must not keep an older row's range when no current mount was sampled.
	TUniquePtr<AcAnimationPartFrame> Parts = MakeUnique<AcAnimationPartFrame>();
	for (AcAnimationPartRange& Stale : Parts->ranges)
	{
		Stale = {0xDEADu, 0, 0, 0, 1, 0, 0, AC_ANIMATION_PART_COMPLETE};
	}
	Attachments[1].ParticleMountParts.PartCount = 1;
	Attachments[1].ParticleMountParts.bHeld = true;
	Attachments[1].ParticleMountParts.Poses.push_back({0x12340001, {{10.2f, 21, 4}, 1}});
	TestTrue(TEXT("paired world builds with parts"), AcBuildNativeWorldFrame(World, 100, *Frame, Teleport,
		nullptr, &Remote, {}, nullptr, nullptr, &Attachments, nullptr, Parts.Get()));
	TestEqual(TEXT("a range per row"), Parts->object_count, Frame->header.object_count);
	TestEqual(TEXT("the held row's range names it"), Parts->ranges[2].object_id, 200u);
	TestEqual(TEXT("and is not captured"), Parts->ranges[2].flags, 0u);
	TestTrue(TEXT("a scripted remote item publishes its resolved part mount"),
		(Parts->ranges[3].flags & AC_ANIMATION_PART_COMPLETE) != 0);
	TestEqual(TEXT("the copied mount keeps the held part offset"), Parts->poses[Parts->ranges[3].pose_offset].origin.x, 10.2f);
	Attachments[0].Instance = 2;
	TestTrue(TEXT("stale snapshot world builds"), AcBuildNativeWorldFrame(World, 100, *Frame, Teleport,
		nullptr, nullptr, {}, nullptr, nullptr, &Attachments, Companion.Get()));
	TestEqual(TEXT("stale child is omitted"), Frame->header.object_count, 3u);
	TestEqual(TEXT("stale companion is omitted"), Companion->count, 1u);
	Attachments[0].Instance = 1;
	Attachments[0].ParentInstance = 2;
	TestTrue(TEXT("replaced parent world builds"), AcBuildNativeWorldFrame(World, 100, *Frame, Teleport,
		nullptr, nullptr, {}, nullptr, nullptr, &Attachments, Companion.Get()));
	TestEqual(TEXT("replaced parent cannot inherit an old attachment"), Companion->count, 1u);
	Attachments[0].ParentInstance = 1;
	const uint32 ReposeWords[]{ParentEventMessageType, 100, 200, 10, 7, 1u | (2u << 16)};
	TestTrue(TEXT("new placement at the same parent and location"),
		World.Consume(reinterpret_cast<const uint8*>(ReposeWords), sizeof(ReposeWords), Message) == EInboundDecode::Decoded);
	TestTrue(TEXT("world builds before the next attachment collection"), AcBuildNativeWorldFrame(World, 100, *Frame, Teleport,
		nullptr, nullptr, {}, nullptr, nullptr, &Attachments, Companion.Get()));
	TestEqual(TEXT("stale placement snapshot is omitted"), Companion->count, 1u);
	TestEqual(TEXT("stale placement cannot overwrite the new description"), Frame->header.object_count, 3u);
	Attachments[0].PositionTimestamp = 2;
	Attachments[0].PlacementId = 7;
	TestTrue(TEXT("refreshed snapshot world builds"), AcBuildNativeWorldFrame(World, 100, *Frame, Teleport,
		nullptr, nullptr, {}, nullptr, nullptr, &Attachments, Companion.Get()));
	TestEqual(TEXT("refreshed placement is published"), Frame->objects[2].placement_id, 7u);
	TestEqual(TEXT("refreshed companion is complete"), Companion->count, 2u);
	Attachments.clear();
	TestTrue(TEXT("empty attachment world builds"), AcBuildNativeWorldFrame(World, 100, *Frame, Teleport,
		nullptr, nullptr, {}, nullptr, nullptr, &Attachments, Companion.Get()));
	TestEqual(TEXT("empty companion clears prior records"), Companion->count, 0u);
	TestEqual(TEXT("unresolved children are not world duplicates"), Frame->header.object_count, 2u);
	return true;
}

#endif
