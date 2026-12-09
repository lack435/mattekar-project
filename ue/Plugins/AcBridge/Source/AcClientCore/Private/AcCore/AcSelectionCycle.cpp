#include "AcCore/AcSelectionCycle.h"

#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcShadowState.h"

#include <cmath>

// Retail's keyboard selection (re/wire/native-selection-keys.md): CPlayerSystem::OnAction dispatches the keys to
// SelectNext, the fellowship's SelectNextFellow/SelectPreviousFellow and the last attacker.

namespace AcCore
{
	static constexpr uint32_t CreatureItemType = 0x10;
	static constexpr uint32_t PlayerFlag = 0x8;
	static constexpr uint32_t AttackableFlag = 0x10;
	static constexpr uint32_t PlayerKillerFlag = 0x20;
	static constexpr uint32_t HiddenFlag = 0x80;
	static constexpr uint32_t VendorFlag = 0x200;
	static constexpr uint32_t FreePlayerKillerFlag = 0x200000;
	static constexpr uint32_t PlayerKillerLiteFlag = 0x2000000;
	// Lifestone, portal and bindstone: always on the compass.
	static constexpr uint32_t CompassFlags = 0x8044000;
	static constexpr uint32_t CloakedState = 0x100000;
	static constexpr uint32_t EnvironmentCollisionState = 0x200000;
	static constexpr uint32_t CurrentAttackerQuality = 0xB;
	static constexpr float LandblockMeters = 192.0f;
	static constexpr double SelectionRangeInterval = 1.0;
	// SelectNext's sentinel score: farther than anything the radar shows.
	static constexpr float FarScore = 73728.0f;

	enum class ECandidateKind : uint8_t { Item, Compass, Monster, Player };

	struct FSelectionKey
	{
		float Score = 0.0f;
		uint32_t Id = 0;
	};

	// Retail's Farther.
	static bool IsFarther(const FSelectionKey& A, const FSelectionKey& B)
	{
		return A.Score > B.Score || (A.Score == B.Score && A.Id > B.Id);
	}

	static bool IsOutdoors(uint32_t CellId)
	{
		return (CellId & 0xFFFFu) < 0x100u;
	}

	static float RadarRadius(const FObjectPosition& Player)
	{
		return IsOutdoors(Player.CellId) ? 75.0f : 25.0f;
	}

	static void Offset(const FObjectPosition& Player, const FObjectPosition& Object, float& OutX, float& OutY,
		float& OutZ)
	{
		const int32_t BlocksEast = static_cast<int32_t>(Object.CellId >> 24) - static_cast<int32_t>(Player.CellId >> 24);
		const int32_t BlocksNorth = static_cast<int32_t>((Object.CellId >> 16) & 0xFFu) -
			static_cast<int32_t>((Player.CellId >> 16) & 0xFFu);
		OutX = Object.Origin.X - Player.Origin.X + BlocksEast * LandblockMeters;
		OutY = Object.Origin.Y - Player.Origin.Y + BlocksNorth * LandblockMeters;
		OutZ = Object.Origin.Z - Player.Origin.Z;
	}

	static float Distance2D(const FObjectPosition& Player, const FObjectPosition& Object)
	{
		float X = 0.0f;
		float Y = 0.0f;
		float Z = 0.0f;
		Offset(Player, Object, X, Y, Z);
		return std::sqrt(X * X + Y * Y);
	}

	void FSelectionRangeCheck::Register(const FObjectPosition& Player, double Now)
	{
		Radius = Player.CellId ? RadarRadius(Player) : 0.0f;
		NextCheck = Now + SelectionRangeInterval;
	}

	bool FSelectionRangeCheck::ShouldClear(const FObjectPosition& Player, const FObjectPosition& Target, double Now, bool bInView)
	{
		if (Radius == 0.0f || Now < NextCheck || !Player.CellId || !Target.CellId)
		{
			return false;
		}
		NextCheck = Now + SelectionRangeInterval;
		if (Distance2D(Player, Target) <= Radius)
		{
			return false;
		}
		if (bInView)
		{
			Register(Player, Now);
			return false;
		}
		*this = {};
		return true;
	}

	// Get2DDistance plus GetWeightedZDistance.
	static float Score(const FObjectPosition& Player, const FObjectPosition& Object)
	{
		float X = 0.0f;
		float Y = 0.0f;
		float Z = 0.0f;
		Offset(Player, Object, X, Y, Z);
		return std::sqrt(X * X + Y * Y) + std::abs(Z) * 1.2f;
	}

	static const FShadowObject* FindVisibleObject(const FShadowState& World, uint32_t Id)
	{
		const auto Found = World.GetObjects().find(Id);
		return Found == World.GetObjects().end() || Found->second.VisibilityExpiry ? nullptr : &Found->second;
	}

	static const FShadowObject* FindPlaced(const FShadowState& World, uint32_t Id)
	{
		const FShadowObject* Object = FindVisibleObject(World, Id);
		if (!Object || !Object->Description.Physics.Position.CellId)
		{
			return nullptr;
		}
		const auto Item = World.GetItems().find(Id);
		return Item != World.GetItems().end() && Item->second.ParentId ? nullptr : Object;
	}

	// ACCWeenieObject::InqShowableOnRadar: ShowMovement, ShowAttacking or ShowAlways.
	static bool IsShowableOnRadar(const FPublicWeenieDesc& Description)
	{
		return Description.RadarBehavior >= 2 && Description.RadarBehavior <= 4;
	}

	// ClientCombatSystem::ObjectIsAttackable.
	static bool IsAttackable(const FPublicWeenieDesc& Player, const FPublicWeenieDesc& Target)
	{
		if (!(Target.ItemType & CreatureItemType))
		{
			return false;
		}
		if ((Target.DescriptionFlags | Player.DescriptionFlags) & FreePlayerKillerFlag)
		{
			return true;
		}
		if (!(Target.DescriptionFlags & PlayerFlag))
		{
			return !Target.PetOwnerId && (Target.DescriptionFlags & AttackableFlag);
		}
		return (Target.DescriptionFlags & Player.DescriptionFlags & (PlayerKillerFlag | PlayerKillerLiteFlag)) != 0;
	}

	static bool IsFellow(const FShadowState& World, uint32_t Id)
	{
		return World.GetFellowship().HasMember(Id);
	}

	// SelectNext's per-kind test.
	static bool IsOfKind(const FShadowState& World, const FPublicWeenieDesc& Player, uint32_t Id,
		const FShadowObject& Object, ECandidateKind Kind)
	{
		const FPublicWeenieDesc& Description = Object.Description.Weenie;
		switch (Kind)
		{
		case ECandidateKind::Item:
			return !Description.WielderId && (!Description.RadarBehavior || (Description.DescriptionFlags & CompassFlags));
		case ECandidateKind::Compass:
		{
			if (!(Description.DescriptionFlags & CompassFlags) && !IsShowableOnRadar(Description))
			{
				return false;
			}
			const ECombatMode Mode = GetPlayerCombatMode(World);
			return (Mode != ECombatMode::Melee && Mode != ECombatMode::Missile) ||
				(IsAttackable(Player, Description) && !IsFellow(World, Id) && !(Description.DescriptionFlags & VendorFlag) &&
					!(Object.Description.Physics.State & EnvironmentCollisionState));
		}
		case ECandidateKind::Monster:
			return IsAttackable(Player, Description) && !(Description.DescriptionFlags & VendorFlag) &&
				IsShowableOnRadar(Description) && !IsFellow(World, Id);
		case ECandidateKind::Player:
			return (Description.DescriptionFlags & PlayerFlag) && IsShowableOnRadar(Description);
		}
		return false;
	}

	// CPlayerSystem::SelectNext. bBackward steps nearer, else farther; bFromEnds starts from the nearest
	// or farthest end rather than from the selection; bSkipOwn leaves out what the player wields.
	static uint32_t SelectNext(const FShadowState& World, const FSelectionKeyContext& Context, bool bBackward,
		bool bFromEnds, ECandidateKind Kind, bool bSkipOwn)
	{
		const uint32_t PlayerId = World.GetPlayerId();
		const auto PlayerObject = World.GetObjects().find(PlayerId);
		if (PlayerObject == World.GetObjects().end() || !Context.Player.CellId)
		{
			return 0;
		}
		const FPublicWeenieDesc& Player = PlayerObject->second.Description.Weenie;
		const uint32_t Reference = Context.Selection ? Context.Selection : Context.PreviousSelection;
		FSelectionKey ReferenceKey{0.0f, Reference};
		const FShadowObject* ReferenceObject = Reference ? FindPlaced(World, Reference) : nullptr;
		if (!bFromEnds && ReferenceObject)
		{
			ReferenceKey.Score = Score(Context.Player, ReferenceObject->Description.Physics.Position);
		}
		else
		{
			bBackward = !bBackward;
			ReferenceKey = {bBackward ? FarScore : 0.0f, 0};
		}
		FSelectionKey Best{bBackward ? 0.0f : FarScore, 0};
		const float Radius = RadarRadius(Context.Player);
		for (const auto& [Id, Object] : World.GetObjects())
		{
			const FPublicWeenieDesc& Description = Object.Description.Weenie;
			if (Id == PlayerId || (Id == Reference && !bFromEnds) || (Description.DescriptionFlags & HiddenFlag) ||
				(bSkipOwn && Description.WielderId == PlayerId) || !FindPlaced(World, Id) ||
				(Object.Description.Physics.State & CloakedState) ||
				Distance2D(Context.Player, Object.Description.Physics.Position) > Radius ||
				!IsOfKind(World, Player, Id, Object, Kind))
			{
				continue;
			}
			const FSelectionKey Candidate{Score(Context.Player, Object.Description.Physics.Position), Id};
			if (bBackward ? IsFarther(ReferenceKey, Candidate) && IsFarther(Candidate, Best)
				: IsFarther(Candidate, ReferenceKey) && IsFarther(Best, Candidate))
			{
				Best = Candidate;
			}
		}
		return Best.Id;
	}

	// OnAction's cycling keys: Closest from the near end; Next and Previous from the selection, wrapping to the end
	// they run toward when nothing lies past the selection.
	static std::optional<uint32_t> Cycle(const FShadowState& World, const FSelectionKeyContext& Context,
		ECandidateKind Kind, int32_t Step, bool bSkipOwn = false)
	{
		uint32_t Found = 0;
		if (Step == 0)
		{
			Found = SelectNext(World, Context, true, true, Kind, bSkipOwn);
		}
		else if (Step > 0)
		{
			Found = SelectNext(World, Context, false, false, Kind, false);
			Found = Found ? Found : SelectNext(World, Context, true, true, Kind, false);
		}
		else
		{
			Found = SelectNext(World, Context, true, false, Kind, false);
			Found = Found ? Found : SelectNext(World, Context, false, true, Kind, false);
		}
		return Found ? std::optional<uint32_t>{Found} : std::nullopt;
	}

	// ClientFellowshipSystem::SelectNextFellow / SelectPreviousFellow: the roster in order, from the selected fellow,
	// wrapping; any other selection starts from the first (or last). No range test, the player included.
	static std::optional<uint32_t> CycleFellow(const FShadowState& World, uint32_t Selection, bool bNext)
	{
		const FShadowFellowship& Fellowship = World.GetFellowship();
		if (!Fellowship.Profile)
		{
			return std::nullopt;
		}
		std::vector<uint32_t> Roster;
		for (const FFellowshipMember& Member : Fellowship.Profile->Members)
		{
			Roster.push_back(Member.CharacterId);
		}
		if (Roster.empty())
		{
			return 0u;
		}
		for (size_t Index = 0; Index < Roster.size(); ++Index)
		{
			if (Roster[Index] == Selection)
			{
				return bNext ? Roster[(Index + 1) % Roster.size()] : Roster[(Index + Roster.size() - 1) % Roster.size()];
			}
		}
		return bNext ? Roster.front() : Roster.back();
	}

	static uint32_t GetCurrentAttacker(const FShadowState& World)
	{
		const std::optional<FPlayerDescriptionQualities>& Qualities = World.GetQualities();
		if (!Qualities)
		{
			return 0;
		}
		const auto& InstanceIds = Qualities->Properties.InstanceIds.Entries;
		const auto Attacker = InstanceIds.find(CurrentAttackerQuality);
		return Attacker == InstanceIds.end() ? 0u : Attacker->second;
	}

	// The last-attacker key requires a placed attacker inside the radar radius.
	static std::optional<uint32_t> FindLastAttacker(const FShadowState& World, const FObjectPosition& Player)
	{
		if (!Player.CellId)
		{
			return std::nullopt;
		}
		const uint32_t Attacker = GetCurrentAttacker(World);
		const FShadowObject* Object = Attacker ? FindPlaced(World, Attacker) : nullptr;
		if (!Object || Distance2D(Player, Object->Description.Physics.Position) >= RadarRadius(Player))
		{
			return std::nullopt;
		}
		return Attacker;
	}

	std::optional<uint32_t> FindCombatAutoTarget(const FShadowState& World, const FSelectionKeyContext& Context,
		bool bRecentAttack)
	{
		if (bRecentAttack)
		{
			const uint32_t Attacker = GetCurrentAttacker(World);
			if (Attacker && FindVisibleObject(World, Attacker))
			{
				return Attacker;
			}
		}
		return Cycle(World, Context, ECandidateKind::Monster, 0);
	}

	bool IsSelectionKey(uint32_t RetailAction)
	{
		return RetailAction >= static_cast<uint32_t>(ESelectionKey::PreviousSelection) &&
			RetailAction <= static_cast<uint32_t>(ESelectionKey::NextFellow);
	}

	std::optional<uint32_t> FindSelectionKeyTarget(const FShadowState& World, ESelectionKey Key,
		const FSelectionKeyContext& Context)
	{
		switch (Key)
		{
		case ESelectionKey::PreviousSelection:
			// Retail selects whatever it held last; an object the world no longer holds cannot be selected here.
			return Context.PreviousSelection && FindVisibleObject(World, Context.PreviousSelection)
				? std::optional<uint32_t>{Context.PreviousSelection} : std::nullopt;
		case ESelectionKey::ClosestCompassItem:
			return Cycle(World, Context, ECandidateKind::Compass, 0);
		case ESelectionKey::PreviousCompassItem:
			return Cycle(World, Context, ECandidateKind::Compass, -1);
		case ESelectionKey::NextCompassItem:
			return Cycle(World, Context, ECandidateKind::Compass, 1);
		case ESelectionKey::ClosestItem:
			return Cycle(World, Context, ECandidateKind::Item, 0, true);
		case ESelectionKey::PreviousItem:
			return Cycle(World, Context, ECandidateKind::Item, -1);
		case ESelectionKey::NextItem:
			return Cycle(World, Context, ECandidateKind::Item, 1);
		case ESelectionKey::ClosestMonster:
			return Cycle(World, Context, ECandidateKind::Monster, 0);
		case ESelectionKey::PreviousMonster:
			return Cycle(World, Context, ECandidateKind::Monster, -1);
		case ESelectionKey::NextMonster:
			return Cycle(World, Context, ECandidateKind::Monster, 1);
		case ESelectionKey::LastAttacker:
			return FindLastAttacker(World, Context.Player);
		case ESelectionKey::ClosestPlayer:
			return Cycle(World, Context, ECandidateKind::Player, 0);
		case ESelectionKey::PreviousPlayer:
			return Cycle(World, Context, ECandidateKind::Player, -1);
		case ESelectionKey::NextPlayer:
			return Cycle(World, Context, ECandidateKind::Player, 1);
		case ESelectionKey::PreviousFellow:
			return CycleFellow(World, Context.Selection, false);
		case ESelectionKey::NextFellow:
			return CycleFellow(World, Context.Selection, true);
		}
		return std::nullopt;
	}
}
