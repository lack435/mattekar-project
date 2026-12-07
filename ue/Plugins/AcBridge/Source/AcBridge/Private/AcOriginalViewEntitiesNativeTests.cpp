#include "AcOriginalViewEntitiesNative.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewNativeEntitiesTest, "Mattekar.OriginalView.NativeEntities",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewNativeEntitiesTest::RunTest(const FString&)
{
	constexpr uint32 Outside = 0xda550010;
	constexpr uint32 Entrance = 0xda5501eb;
	constexpr uint32 Room = 0xda5501ea;
	constexpr uint32 Actor = 10;
	constexpr uint32 Door = 11;
	constexpr uint32 Mesh = 0x01000001;
	const TUniquePtr<AcBridgeFrame> World = MakeUnique<AcBridgeFrame>();
	World->header.object_count = 3;
	World->objects[0].object_id = Actor;
	World->objects[0].cell_id = Outside;
	World->objects[0].setup_id = Mesh;
	World->objects[0].flags = AC_OBJ_VISIBLE | AC_OBJ_IS_CREATURE;
	World->objects[0].scale = 1.25f;
	World->objects[0].origin = {5.0f, 6.0f, 7.0f};
	World->objects[0].rotation = {0.0f, 0.0f, 0.0f, 1.0f};
	World->objects[1] = World->objects[0];
	World->objects[1].object_id = Door;
	World->objects[1].cell_id = Room;
	World->objects[1].flags = AC_OBJ_VISIBLE | AC_OBJ_IS_DOOR;
	World->objects[2] = World->objects[0];
	World->objects[2].object_id = 12;
	World->objects[2].flags |= AC_OBJ_NODRAW;

	FAcNativeOriginalViewFrame Source;
	Source.FrameIndex = 7;
	Source.Fog = {150.0f, 1500.0f, 0xffc3c8dcu, AC_ORIGINAL_VIEW_ENTITY_FOG_VALID | AC_ORIGINAL_VIEW_ENTITY_FOG_ENABLED};
	Source.Appearance.FindOrAdd(Actor).Translucency = 0.25f;
	Source.ShadowRooms.FindOrAdd(Actor).Append({0u, Entrance});
	Source.ShadowRooms.FindOrAdd(Door).Append({Room, Entrance});
	const TUniquePtr<AcOriginalViewEntityFrame> Entities = MakeUnique<AcOriginalViewEntityFrame>();
	AcOriginalViewActorRoomFrame ActorRooms{};
	AcOriginalView::FNativeEntityParts Builder;
	Builder.Build(*World, Source, *Entities, ActorRooms);

	TestEqual(TEXT("parts belong to the source world frame"), Entities->frame_index, Source.FrameIndex);
	TestEqual(TEXT("actor fog range belongs to that frame"), Entities->fog.near_meters, 150.0f);
	TestEqual(TEXT("actor fog end belongs to that frame"), Entities->fog.far_meters, 1500.0f);
	TestEqual(TEXT("actor fog color belongs to that frame"), Entities->fog.color_argb, 0xffc3c8dcu);
	TestEqual(TEXT("actor fog remains enabled and valid"), Entities->fog.flags, Source.Fog.flags);
	if (!TestEqual(TEXT("hidden object is excluded"), Entities->part_count, 2u))
	{
		return false;
	}
	const AcOriginalViewEntityPart& Body = Entities->parts[0];
	TestEqual(TEXT("direct GfxObj becomes a render part"), Body.applied_gfx_id, Mesh);
	TestEqual(TEXT("part stays relative to its root cell"), Body.pose.cell_id, Outside);
	TestEqual(TEXT("root origin is retained"), Body.pose.origin.x, 5.0f);
	TestEqual(TEXT("root rotation is retained"), Body.pose.rotation.z, 1.0f);
	TestEqual(TEXT("scale is carried into part space"), Body.scale.z, 1.25f);
	TestEqual(TEXT("opacity comes from the native object"), Body.translucency, 0.25f);
	TestEqual(TEXT("actor is admitted outdoors and through the entrance"), ActorRooms.count, 2u);
	TestEqual(TEXT("actor outdoor pass is admitted"), ActorRooms.rooms[0].cell_id, 0u);
	TestEqual(TEXT("door registers in both rooms"), Entities->door_room_count, 2u);
	TestEqual(TEXT("second door room is the entrance"), Entities->door_rooms[1].cell_id, Entrance);

	Source.ShadowRooms.Reset();
	Source.Fog = {};
	Builder.Build(*World, Source, *Entities, ActorRooms);
	TestEqual(TEXT("next frame clears unavailable actor fog"), Entities->fog.flags, 0u);
	TestEqual(TEXT("next frame drops previous actor registrations"), ActorRooms.count, 0u);
	TestEqual(TEXT("next frame drops previous door registrations"), Entities->door_room_count, 0u);

	Builder.Build(*World, Source, *Entities, ActorRooms, Actor);
	if (TestEqual(TEXT("An examine draws only the requested figure"), Entities->part_count, 1u))
	{
		TestEqual(TEXT("The examined actor keeps its own appearance"), Entities->parts[0].object_id, Actor);
	}
	World->objects[0].flags |= AC_OBJ_NODRAW;
	Builder.Build(*World, Source, *Entities, ActorRooms, Actor);
	TestEqual(TEXT("An examine draws a figure the world does not draw"), Entities->part_count, 1u);
	World->objects[0].flags &= ~AC_OBJ_NODRAW;

	constexpr uint32 Dying = 13;
	AcObject DeathPose = World->objects[0];
	DeathPose.object_id = Dying;
	World->objects[0].weenie_class_id = 21;
	Source.DyingCreatures.Add(Dying, DeathPose);
	Source.HiddenCorpses.Add(Actor, Dying);
	Builder.Build(*World, Source, *Entities, ActorRooms);
	TestEqual(TEXT("the dying body takes the matching corpse's draw slot"), Entities->part_count, 2u);
	TestEqual(TEXT("the old body draws from the separate death pose"), Entities->parts[1].object_id, Dying);
	Builder.Build(*World, Source, *Entities, ActorRooms, Actor);
	TestEqual(TEXT("the authoritative corpse remains available for examine"), Entities->part_count, 1u);

	Source.DyingCreatures.Reset();
	Source.HiddenCorpses.Reset();
	Builder.Build(*World, Source, *Entities, ActorRooms);
	TestEqual(TEXT("the corpse takes over after the last death pose"), Entities->parts[0].object_id, Actor);

	// The setup's placement has a different part origin than the active world animation.
	constexpr uint32 SetupId = 0x02000001;
	constexpr uint32 ClipId = 0x03000001;
	Builder.bTriedOpen = Builder.bOpened = true;
	AcCore::FDatSetup& Setup = Builder.Setups[SetupId];
	Setup.Id = SetupId;
	Setup.Parts.push_back(Mesh);
	Setup.Placements[0].push_back({{2.0f, 0.0f, 0.0f}, 1.0f, 0.0f, 0.0f, 0.0f});
	Builder.Animations[ClipId].Frames.emplace_back().Parts.push_back(
		{{4.0f, 0.0f, 0.0f}, 1.0f, 0.0f, 0.0f, 0.0f});
	World->objects[0].setup_id = SetupId;
	World->objects[0].rotation = {1.0f, 0.0f, 0.0f, 0.0f};
	World->objects[0].playback_anim_id = ClipId;
	World->objects[0].playback_frame = 0.0f;
	World->objects[0].playback_flags = AC_PLAYBACK_VALID;
	Builder.Build(*World, Source, *Entities, ActorRooms);
	TestEqual(TEXT("the world figure plays the live frame"), Entities->parts[0].pose.origin.x, 10.0f);
	Builder.Build(*World, Source, *Entities, ActorRooms, Actor);
	if (TestEqual(TEXT("examine draws the cloned figure alone"), Entities->part_count, 1u))
	{
		TestEqual(TEXT("examine draws default placement instead of animation"), Entities->parts[0].pose.origin.x, 7.5f);
		TestEqual(TEXT("examine keeps the object's appearance"), Entities->parts[0].translucency, 0.25f);
	}

	Setup.Parts.push_back(Mesh);
	FAcNativeOriginalViewAppearance& Fading = Source.Appearance.FindChecked(Actor);
	Fading.PartTranslucency = {{0, 0.6f}};
	Builder.Build(*World, Source, *Entities, ActorRooms);
	TestEqual(TEXT("a scripted fade is applied to the addressed part"), Entities->parts[0].translucency, 0.6f);
	TestEqual(TEXT("the sibling part keeps its base translucency"), Entities->parts[1].translucency, 0.25f);

	Fading.PartTranslucency = {{0, 1.0f}};
	Builder.Build(*World, Source, *Entities, ActorRooms);
	TestEqual(TEXT("an undrawn part leaves the sibling visible"), Entities->parts[0].part_index, 1u);

	Fading.PartTranslucency = {{0, 0.0f}};
	Builder.Build(*World, Source, *Entities, ActorRooms);
	TestEqual(TEXT("a part can return fully opaque over its object's base"), Entities->parts[0].translucency, 0.0f);
	return true;
}
#endif
