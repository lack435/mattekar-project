#include "AcNativeNearby.h"

#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcShadowState.h"
#include "AcNativeSessionTypes.h"
#include "AcNativeWireText.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

#include <algorithm>
#include <vector>

static constexpr uint32 GNearbyHiddenFlag = 0x80;
static constexpr float GNearbyLandblockMeters = 192.0f;

void AcBuildNativeNearby(const AcCore::FShadowState& State, const AcBridgeFrame& Frame,
	TArray<FAcNativeNearbyObject>& Out)
{
	Out.Reset();
	if (!(Frame.header.flags & AC_FRAME_IN_WORLD) || !Frame.header.object_count)
	{
		return;
	}
	const std::map<uint32_t, AcCore::FShadowObject>& Objects = State.GetObjects();
	const AcObject& Player = Frame.objects[0];
	if (Objects.find(Player.object_id) == Objects.end())
	{
		return;
	}
	const bool bPlayerOutdoors = (Player.cell_id & 0xFFFFu) < 0x100u;
	struct FCandidate
	{
		const AcObject* Object = nullptr;
		const AcCore::FPublicWeenieDesc* Description = nullptr;
		uint16 Instance = 0;
		FVector3f Offset{FVector3f::ZeroVector};
		float Distance = 0.0f;
	};
	std::vector<FCandidate> Candidates;
	for (uint32 Index = 1; Index < Frame.header.object_count; ++Index)
	{
		const AcObject& Object = Frame.objects[Index];
		if (Object.object_id == Player.object_id || (Object.flags & (AC_OBJ_NODRAW | AC_OBJ_IS_MISSILE)))
		{
			continue;
		}
		const auto Found = Objects.find(Object.object_id);
		if (Found == Objects.end())
		{
			continue;
		}
		const AcCore::FPublicWeenieDesc& Description = Found->second.Description.Weenie;
		if (Description.Name.Text.empty() || (Description.DescriptionFlags & GNearbyHiddenFlag) ||
			Description.ContainerId || Description.WielderId)
		{
			continue;
		}
		// Another landblock is the same space only out of doors: a dungeon's cells are a world of their own.
		const bool bSameLandblock = (Object.cell_id >> 16) == (Player.cell_id >> 16);
		if (!bSameLandblock && !(bPlayerOutdoors && (Object.cell_id & 0xFFFFu) < 0x100u))
		{
			continue;
		}
		const int32 BlocksEast = static_cast<int32>(Object.cell_id >> 24) - static_cast<int32>(Player.cell_id >> 24);
		const int32 BlocksNorth = static_cast<int32>((Object.cell_id >> 16) & 0xFFu) -
			static_cast<int32>((Player.cell_id >> 16) & 0xFFu);
		const FVector3f Offset(Object.origin.x - Player.origin.x + BlocksEast * GNearbyLandblockMeters,
			Object.origin.y - Player.origin.y + BlocksNorth * GNearbyLandblockMeters, Object.origin.z - Player.origin.z);
		const float Distance = Offset.Size();
		if (FMath::IsFinite(Distance) && Distance <= GAcNativeNearbyRangeMeters)
		{
			Candidates.push_back({&Object, &Description, Found->second.Description.Physics.Timestamps[8], Offset, Distance});
		}
	}
	std::sort(Candidates.begin(), Candidates.end(), [](const FCandidate& A, const FCandidate& B)
	{
		return A.Distance != B.Distance ? A.Distance < B.Distance : A.Object->object_id < B.Object->object_id;
	});
	if (Candidates.size() > static_cast<size_t>(GAcNativeNearbyMaxObjects))
	{
		Candidates.resize(GAcNativeNearbyMaxObjects);
	}
	const AcCore::FShadowFellowship& Fellowship = State.GetFellowship();
	const auto& Items = State.GetItems();
	Out.Reserve(static_cast<int32>(Candidates.size()));
	for (const FCandidate& Candidate : Candidates)
	{
		FAcNativeNearbyObject& Entry = Out.AddDefaulted_GetRef();
		Entry.ObjectId = Candidate.Object->object_id;
		const std::string& Name = Candidate.Description->Name.Text;
		Entry.Name = AcDecodeNativeWireText(Name);
		Entry.East = Candidate.Offset.X;
		Entry.North = Candidate.Offset.Y;
		Entry.Up = Candidate.Offset.Z;
		Entry.Distance = Candidate.Distance;
		Entry.ItemType = Candidate.Description->ItemType;
		Entry.DescriptionFlags = Candidate.Description->DescriptionFlags;
		Entry.IconId = Candidate.Description->IconId;
		Entry.UnderlayIconId = Candidate.Description->IconUnderlayId;
		Entry.OverlayIconId = Candidate.Description->IconOverlayId;
		Entry.PetOwnerId = Candidate.Description->PetOwnerId;
		Entry.Wcid = Candidate.Description->WeenieClassId;
		const auto FoundItem = Items.find(Entry.ObjectId);
		Entry.StackSize = FoundItem != Items.end()
			? FoundItem->second.StackSize.value_or(Candidate.Description->StackSize)
			: Candidate.Description->StackSize;
		Entry.Instance = Candidate.Instance;
		Entry.bFellow = Fellowship.HasMember(Entry.ObjectId);
		Entry.bAttackable = AcCore::ResolveCombatTarget(State, Entry.ObjectId) == Entry.ObjectId;
		Entry.bHook = Candidate.Description->HookType != 0 && Candidate.Description->HookItemTypes != 0;
	}
}
