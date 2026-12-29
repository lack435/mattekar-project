#include "AcCore/AcSelectionCycle.h"

#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcShadowState.h"

#include <algorithm>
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
	static constexpr uint32_t DoorFlag = 0x1000;
	static constexpr uint32_t CorpseFlag = 0x2000;
	static constexpr uint32_t FreePlayerKillerFlag = 0x200000;
	static constexpr uint32_t PlayerKillerLiteFlag = 0x2000000;
	/** How far a gamepad's target buttons, and its use button for a corpse chosen with them, reach. */
	static constexpr float CorpseReach = 25.0f;
	/** How far off an item is taken to its target. */
	static constexpr float AimReach = 25.0f;
	// Lifestone, portal and bindstone: always on the compass.
	static constexpr uint32_t CompassFlags = 0x8044000;
	static constexpr uint32_t CloakedState = 0x100000;
	static constexpr uint32_t EnvironmentCollisionState = 0x200000;
	static constexpr uint32_t CurrentAttackerQuality = 0xB;
	static constexpr float LandblockMeters = 192.0f;
	static constexpr double SelectionRangeInterval = 1.0;
	// SelectNext's sentinel score: farther than anything the radar shows.
	static constexpr float FarScore = 73728.0f;

	enum class ECandidateKind : uint8_t { Item, Compass, Monster, Player, UnopenedCorpse, Interactable, Anyone, Anything,
		Corpse, InteractableOrUnopenedCorpse, AnyoneOrCorpse, InteractableOrUnopenedCorpseOrMonster, AnyoneOrCorpseOrMonster };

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

	// An object in the world: retail's leave_world takes out what another player picks up (PickupEvent clears its
	// position) or wields (ParentEvent), though the last cell it stood in stays recorded (#8813).
	static const FShadowObject* FindPlaced(const FShadowState& World, uint32_t Id)
	{
		const FShadowObject* Object = FindVisibleObject(World, Id);
		if (!Object)
		{
			return nullptr;
		}
		const FPhysicsDesc& Physics = Object->Description.Physics;
		if ((Physics.Flags & (PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasParent)) !=
				PhysicsDescFlags::HasPosition || Physics.Parent.ObjectId || !Physics.Position.CellId)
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

	bool IsAttackable(const FShadowState& World, uint32_t Id)
	{
		const auto Player = World.GetObjects().find(World.GetPlayerId());
		const auto Target = World.GetObjects().find(Id);
		return Player != World.GetObjects().end() && Target != World.GetObjects().end() &&
			IsAttackable(Player->second.Description.Weenie, Target->second.Description.Weenie);
	}

	static bool IsFellow(const FShadowState& World, uint32_t Id)
	{
		return World.GetFellowship().HasMember(Id);
	}

	/** A monster to a player at peace, whom hostile players are not: a crowd of them never stands in front of a vendor. */
	static bool IsPeacefulMonster(const FPublicWeenieDesc& Player, const FPublicWeenieDesc& Target)
	{
		return IsAttackable(Player, Target) && !(Target.DescriptionFlags & (VendorFlag | PlayerFlag)) && IsShowableOnRadar(Target);
	}

	// SelectNext's per-kind test.
	static bool IsOfKind(const FShadowState& World, const FPublicWeenieDesc& Player, uint32_t Id,
		const FShadowObject& Object, ECandidateKind Kind, const std::function<bool(uint32_t)>& IsCorpseOpened)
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
		case ECandidateKind::UnopenedCorpse:
			return (Description.DescriptionFlags & CorpseFlag) != 0 &&
				(!IsCorpseOpened || !IsCorpseOpened(Id));
		case ECandidateKind::Anything:
			return true;
		case ECandidateKind::Corpse:
			return (Description.DescriptionFlags & CorpseFlag) != 0;
		case ECandidateKind::InteractableOrUnopenedCorpse:
			return IsOfKind(World, Player, Id, Object, ECandidateKind::Interactable, IsCorpseOpened) ||
				IsOfKind(World, Player, Id, Object, ECandidateKind::UnopenedCorpse, IsCorpseOpened);
		case ECandidateKind::AnyoneOrCorpse:
			return IsOfKind(World, Player, Id, Object, ECandidateKind::Anyone, IsCorpseOpened) ||
				IsOfKind(World, Player, Id, Object, ECandidateKind::Corpse, IsCorpseOpened);
		case ECandidateKind::InteractableOrUnopenedCorpseOrMonster:
			return IsOfKind(World, Player, Id, Object, ECandidateKind::InteractableOrUnopenedCorpse, IsCorpseOpened) ||
				IsPeacefulMonster(Player, Description);
		case ECandidateKind::AnyoneOrCorpseOrMonster:
			return IsOfKind(World, Player, Id, Object, ECandidateKind::AnyoneOrCorpse, IsCorpseOpened) ||
				IsPeacefulMonster(Player, Description);
		case ECandidateKind::Anyone:
			return IsOfKind(World, Player, Id, Object, ECandidateKind::Player, IsCorpseOpened) ||
				IsOfKind(World, Player, Id, Object, ECandidateKind::Interactable, IsCorpseOpened);
		case ECandidateKind::Interactable:
			return !(Description.DescriptionFlags & PlayerFlag) && !Description.PetOwnerId &&
				((Description.DescriptionFlags & (CompassFlags | VendorFlag)) ||
					((Description.ItemType & CreatureItemType) && IsShowableOnRadar(Description) &&
						!IsAttackable(Player, Description)));
		}
		return false;
	}

	static bool IsOpenedCorpse(const FSelectionKeyContext& Context, uint32_t Id, const FShadowObject& Object)
	{
		return (Object.Description.Weenie.DescriptionFlags & CorpseFlag) != 0 && Context.IsCorpseOpened &&
			Context.IsCorpseOpened(Id);
	}

	/** Score, with a gamepad's targets out of sight after those in sight, and its opened corpses after everything else. */
	static float ScoreAs(const FPublicWeenieDesc& Player, const FSelectionKeyContext& Context, ECandidateKind Kind,
		uint32_t Id, const FShadowObject& Object)
	{
		constexpr float OutOfSightScore = 1000.0f;
		constexpr float OpenedCorpseScore = 2000.0f;
		constexpr float PeacefulMonsterScore = 4.0f;
		const bool bWithMonsters = Kind == ECandidateKind::InteractableOrUnopenedCorpseOrMonster ||
			Kind == ECandidateKind::AnyoneOrCorpseOrMonster;
		const bool bLast = (Kind == ECandidateKind::Corpse || Kind == ECandidateKind::AnyoneOrCorpse ||
			Kind == ECandidateKind::AnyoneOrCorpseOrMonster) && IsOpenedCorpse(Context, Id, Object);
		return Score(Context.Player, Object.Description.Physics.Position) + (bLast ? OpenedCorpseScore : 0.0f) +
			(Context.IsInSight && !Context.IsInSight(Id) ? OutOfSightScore : 0.0f) +
			(bWithMonsters && IsPeacefulMonster(Player, Object.Description.Weenie) ? PeacefulMonsterScore : 0.0f);
	}

	/** Whether SelectNext may take the object: of the kind, placed, shown, and within the radar's or the context's reach. */
	static bool IsCandidate(const FShadowState& World, const FPublicWeenieDesc& Player, const FSelectionKeyContext& Context,
		ECandidateKind Kind, uint32_t Id, const FShadowObject& Object)
	{
		const float Radius = std::min(RadarRadius(Context.Player), Context.Reach.value_or(FarScore));
		return Id != World.GetPlayerId() && !(Object.Description.Weenie.DescriptionFlags & HiddenFlag) && FindPlaced(World, Id) &&
			!(Object.Description.Physics.State & CloakedState) &&
			Distance2D(Context.Player, Object.Description.Physics.Position) <= Radius &&
			IsOfKind(World, Player, Id, Object, Kind, Context.IsCorpseOpened);
	}

	// CPlayerSystem::SelectNext. bBackward steps nearer, else farther; bFromEnds starts from the nearest
	// or farthest end rather than from the selection; bSkipOwn leaves out what the player wields.
	static uint32_t SelectNext(const FShadowState& World, const FSelectionKeyContext& Context, bool bBackward,
		bool bFromEnds, ECandidateKind Kind, bool bSkipOwn, const std::function<bool(uint32_t)>& IsExcluded = {})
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
			ReferenceKey.Score = ScoreAs(Player, Context, Kind, Reference, *ReferenceObject);
		}
		else
		{
			bBackward = !bBackward;
			ReferenceKey = {bBackward ? FarScore : 0.0f, 0};
		}
		FSelectionKey Best{bBackward ? 0.0f : FarScore, 0};
		for (const auto& [Id, Object] : World.GetObjects())
		{
			if ((Id == Reference && !bFromEnds) || (bSkipOwn && Object.Description.Weenie.WielderId == PlayerId) ||
				!IsCandidate(World, Player, Context, Kind, Id, Object) || (IsExcluded && IsExcluded(Id)))
			{
				continue;
			}
			const FSelectionKey Candidate{ScoreAs(Player, Context, Kind, Id, Object), Id};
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
		ECandidateKind Kind, int32_t Step, bool bSkipOwn = false,
		const std::function<bool(uint32_t)>& IsExcluded = {})
	{
		uint32_t Found = 0;
		if (Step == 0)
		{
			Found = SelectNext(World, Context, true, true, Kind, bSkipOwn, IsExcluded);
		}
		else if (Step > 0)
		{
			Found = SelectNext(World, Context, false, false, Kind, false, IsExcluded);
			Found = Found ? Found : SelectNext(World, Context, true, true, Kind, false, IsExcluded);
		}
		else
		{
			Found = SelectNext(World, Context, true, false, Kind, false, IsExcluded);
			Found = Found ? Found : SelectNext(World, Context, false, true, Kind, false, IsExcluded);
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

	uint32_t GetCurrentAttacker(const FShadowState& World)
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

	static bool IsInCombatStance(const FShadowState& World)
	{
		const ECombatMode Mode = GetPlayerCombatMode(World);
		return Mode == ECombatMode::Melee || Mode == ECombatMode::Missile || Mode == ECombatMode::Magic;
	}

	/** The candidates of a kind, near to far. */
	static std::vector<uint32_t> FindNearToFar(const FShadowState& World, const FSelectionKeyContext& Context,
		ECandidateKind Kind, const std::function<bool(uint32_t)>& IsWanted)
	{
		std::vector<FSelectionKey> Found;
		const auto PlayerObject = World.GetObjects().find(World.GetPlayerId());
		if (PlayerObject != World.GetObjects().end() && Context.Player.CellId)
		{
			const FPublicWeenieDesc& Player = PlayerObject->second.Description.Weenie;
			for (const auto& [Id, Object] : World.GetObjects())
			{
				if (IsCandidate(World, Player, Context, Kind, Id, Object) && IsWanted(Id))
				{
					Found.push_back({ScoreAs(Player, Context, Kind, Id, Object), Id});
				}
			}
		}
		std::sort(Found.begin(), Found.end(), [](const FSelectionKey& A, const FSelectionKey& B) { return IsFarther(B, A); });
		std::vector<uint32_t> Ids;
		for (const FSelectionKey& Each : Found)
		{
			Ids.push_back(Each.Id);
		}
		return Ids;
	}

	/** Steps through the targets, the fellows among them first and in the roster's order. From anything else a step starts
	 *  at the first; Nearest takes the nearest fellow, else the nearest target. */
	static std::optional<uint32_t> StepFellowsFirst(const FShadowState& World, ETargetStep Step, uint32_t Selection,
		std::vector<uint32_t> Targets)
	{
		const auto FirstOther = std::stable_partition(Targets.begin(), Targets.end(),
			[&World](uint32_t Id) { return IsFellow(World, Id); });
		if (Targets.empty() || Step == ETargetStep::Nearest)
		{
			return Targets.empty() ? std::nullopt : std::optional<uint32_t>{Targets.front()};
		}
		if (const FShadowFellowship& Fellowship = World.GetFellowship(); Fellowship.Profile)
		{
			const auto& Members = Fellowship.Profile->Members;
			const auto FindPlace = [&Members](uint32_t Id)
			{
				return std::find_if(Members.begin(), Members.end(),
					[Id](const FFellowshipMember& Member) { return Member.CharacterId == Id; });
			};
			std::sort(Targets.begin(), FirstOther,
				[&FindPlace](uint32_t A, uint32_t B) { return FindPlace(A) < FindPlace(B); });
		}
		const auto Selected = std::find(Targets.begin(), Targets.end(), Selection);
		if (Selected == Targets.end())
		{
			return Targets.front();
		}
		const size_t Index = static_cast<size_t>(Selected - Targets.begin());
		return Targets[(Index + (Step == ETargetStep::Next ? 1 : Targets.size() - 1)) % Targets.size()];
	}

	// The player for a spell that takes one, the fellows, the other players and then the monsters, gone through as one.
	static std::optional<uint32_t> FindHelpTarget(const FShadowState& World, ETargetStep Step,
		const FSelectionKeyContext& Context, bool bTakesCaster)
	{
		std::vector<uint32_t> Targets = FindNearToFar(World, Context, ECandidateKind::Player, [](uint32_t) { return true; });
		// A player who can be attacked is among the players only.
		const std::vector<uint32_t> Monsters = FindNearToFar(World, Context, ECandidateKind::Monster, [&Targets](uint32_t Id)
		{
			return std::find(Targets.begin(), Targets.end(), Id) == Targets.end();
		});
		Targets.insert(Targets.end(), Monsters.begin(), Monsters.end());
		if (!bTakesCaster)
		{
			return StepFellowsFirst(World, Step, Context.Selection, std::move(Targets));
		}
		const uint32_t PlayerId = World.GetPlayerId();
		const bool bListed = std::find(Targets.begin(), Targets.end(), Context.Selection) != Targets.end();
		if (Targets.empty() || Step == ETargetStep::Nearest || (!bListed && Context.Selection != PlayerId))
		{
			return PlayerId;
		}
		// The player is before the first and after the last.
		const std::optional<uint32_t> First = StepFellowsFirst(World, ETargetStep::Next, 0, Targets);
		const std::optional<uint32_t> Last = StepFellowsFirst(World, ETargetStep::Previous, *First, Targets);
		if (!bListed)
		{
			return Step == ETargetStep::Next ? First : Last;
		}
		return Context.Selection == (Step == ETargetStep::Next ? *Last : *First) ? std::optional<uint32_t>{PlayerId}
			: StepFellowsFirst(World, Step, Context.Selection, std::move(Targets));
	}

	std::optional<uint32_t> FindStanceTarget(const FShadowState& World, ETargetStep Step,
		const FSelectionKeyContext& Context, bool bHelpsOthers, bool bTakesCaster)
	{
		if (Context.IsInSight && (Context.Reach || (bHelpsOthers && GetPlayerCombatMode(World) == ECombatMode::Magic)))
		{
			FSelectionKeyContext Blind = Context;
			Blind.IsInSight = {};
			return FindStanceTarget(World, Step, Blind, bHelpsOthers, bTakesCaster);
		}
		const auto PlayerObject = World.GetObjects().find(World.GetPlayerId());
		if (PlayerObject == World.GetObjects().end())
		{
			return std::nullopt;
		}
		if (bHelpsOthers && GetPlayerCombatMode(World) == ECombatMode::Magic)
		{
			const std::optional<uint32_t> Found = FindHelpTarget(World, Step, Context, bTakesCaster);
			if (Found || Context.Reach)
			{
				return Found;
			}
		}
		const auto IsFarCorpse = [&World, &Context](uint32_t Id)
		{
			const FShadowObject* Object = FindPlaced(World, Id);
			return Object && (Object->Description.Weenie.DescriptionFlags & CorpseFlag) &&
				Distance2D(Context.Player, Object->Description.Physics.Position) > CorpseReach;
		};
		const bool bFighting = IsInCombatStance(World);
		if (Step == ETargetStep::Previous && Context.JustClosedCorpse && !Context.Reach &&
			FindPlaced(World, Context.JustClosedCorpse) && !IsFarCorpse(Context.JustClosedCorpse) &&
			!(bFighting && Cycle(World, Context, ECandidateKind::Monster, 0)))
		{
			return Context.JustClosedCorpse;
		}
		const FShadowObject* Selected = Context.Selection ? FindPlaced(World, Context.Selection) : nullptr;
		const FPublicWeenieDesc& Player = PlayerObject->second.Description.Weenie;
		const auto IsUnseen = [&Context](uint32_t Id) { return Context.IsInSight && !Context.IsInSight(Id); };
		const auto IsFarOrUnseen = [&](uint32_t Id) { return IsFarCorpse(Id) || IsUnseen(Id); };
		// In peace a monster out of sight is no target.
		const auto IsLeftOut = [&](uint32_t Id)
		{
			const FShadowObject* Object = !bFighting && IsUnseen(Id) ? FindPlaced(World, Id) : nullptr;
			return IsFarCorpse(Id) || (Object && IsPeacefulMonster(Player, Object->Description.Weenie));
		};
		const auto StepAmong = [&](ECandidateKind Kind)
		{
			const bool bFromSelection = Step != ETargetStep::Nearest && Selected &&
				IsOfKind(World, Player, Context.Selection, *Selected, Kind, Context.IsCorpseOpened) &&
				(!IsUnseen(Context.Selection) || Context.bStepsOn || !Cycle(World, Context, Kind, 0, false, IsFarOrUnseen));
			return Cycle(World, Context, Kind, !bFromSelection ? 0 : Step == ETargetStep::Next ? 1 : -1, false, IsLeftOut);
		};
		if (bFighting)
		{
			// The corpses wait for the last monster, and a lock on one never goes to them.
			const std::optional<uint32_t> Monster = StepAmong(ECandidateKind::Monster);
			if (Monster || Context.Reach)
			{
				return Monster;
			}
		}
		if (Selected && Step != ETargetStep::Nearest && IsOpenedCorpse(Context, Context.Selection, *Selected))
		{
			// Done with this one: on to what is new, not to the next one done with.
			const std::optional<uint32_t> Fresh = Cycle(World, Context, ECandidateKind::UnopenedCorpse, 0, false, IsFarCorpse);
			if (Fresh && (bFighting || !IsUnseen(*Fresh) ||
				!Cycle(World, Context, ECandidateKind::AnyoneOrCorpseOrMonster, 0, false, IsFarOrUnseen)))
			{
				return Fresh;
			}
		}
		if (bFighting)
		{
			return StepAmong(ECandidateKind::Corpse);
		}
		if (Step == ETargetStep::Nearest)
		{
			const FShadowObject* Attacker = Context.Attacker ? FindPlaced(World, Context.Attacker) : nullptr;
			if (Attacker && IsPeacefulMonster(Player, Attacker->Description.Weenie) &&
				IsCandidate(World, Player, Context, ECandidateKind::Anything, Context.Attacker, *Attacker))
			{
				return Context.Attacker;
			}
			if (Context.IsInSight)
			{
				std::optional<uint32_t> Seen = Cycle(
					World, Context, ECandidateKind::InteractableOrUnopenedCorpseOrMonster, 0, false, IsFarOrUnseen);
				Seen = Seen ? Seen : Cycle(World, Context, ECandidateKind::Player, 0, false, IsUnseen);
				if (Seen)
				{
					return Seen;
				}
			}
			// A crowd of players never stands in front of the vendor.
			if (const std::optional<uint32_t> Found = StepAmong(ECandidateKind::InteractableOrUnopenedCorpse))
			{
				return Found;
			}
		}
		return StepAmong(Context.IsInSight ? ECandidateKind::AnyoneOrCorpseOrMonster : ECandidateKind::AnyoneOrCorpse);
	}

	bool IsPlaced(const FShadowState& World, uint32_t Id)
	{
		return FindPlaced(World, Id) != nullptr;
	}

	std::optional<uint32_t> FindAimTarget(const FShadowState& World, ETargetStep Step,
		const FSelectionKeyContext& Context, const std::function<bool(uint32_t)>& Accepts, bool bFellowsFirst)
	{
		FSelectionKeyContext Near = Context;
		Near.Reach = std::min(Context.Reach.value_or(AimReach), AimReach);
		if (bFellowsFirst)
		{
			return StepFellowsFirst(World, Step, Context.Selection,
				FindNearToFar(World, Near, ECandidateKind::Anything, Accepts));
		}
		if (!Context.Selection || !FindPlaced(World, Context.Selection) || !Accepts(Context.Selection))
		{
			Step = ETargetStep::Nearest;
		}
		return Cycle(World, Near, ECandidateKind::Anything,
			Step == ETargetStep::Nearest ? 0 : Step == ETargetStep::Next ? 1 : -1, false,
			[&Accepts](uint32_t Id) { return !Accepts(Id); });
	}

	ETargetSide GetTargetSide(const FShadowState& World, uint32_t Id)
	{
		const FShadowObject* Object = Id && Id != World.GetPlayerId() ? FindPlaced(World, Id) : nullptr;
		if (!Object)
		{
			return ETargetSide::Neither;
		}
		if (IsFellow(World, Id))
		{
			return ETargetSide::Friend;
		}
		const uint32_t Flags = Object->Description.Weenie.DescriptionFlags;
		return IsAttackable(World, Id) ? (Flags & VendorFlag) ? ETargetSide::Neither : ETargetSide::Enemy
			: (Flags & PlayerFlag) ? ETargetSide::Friend : ETargetSide::Neither;
	}

	bool CanReturnTo(const FShadowState& World, const FSelectionKeyContext& Context, uint32_t Id, bool bForItem)
	{
		const auto PlayerObject = World.GetObjects().find(World.GetPlayerId());
		const FShadowObject* Object = Id ? FindPlaced(World, Id) : nullptr;
		if (!Object || PlayerObject == World.GetObjects().end() || !Context.Player.CellId)
		{
			return false;
		}
		FSelectionKeyContext Near = Context;
		if (bForItem)
		{
			Near.Reach = std::min(Context.Reach.value_or(AimReach), AimReach);
		}
		return IsCandidate(World, PlayerObject->second.Description.Weenie, Near, ECandidateKind::Anything, Id, *Object);
	}

	/** How far the use button goes for a corpse not opened yet, rather than open one again. */
	static constexpr float InsteadOfOpenedReach = 15.0f;

	std::vector<uint32_t> FindUseCorpses(const FShadowState& World, const FObjectPosition& Player)
	{
		std::vector<FSelectionKey> Near;
		for (const auto& [Id, Object] : World.GetObjects())
		{
			if (!(Object.Description.Weenie.DescriptionFlags & CorpseFlag) || !FindPlaced(World, Id))
			{
				continue;
			}
			if (const float Distance = Distance2D(Player, Object.Description.Physics.Position); Distance <= InsteadOfOpenedReach)
			{
				Near.push_back({Distance, Id});
			}
		}
		std::sort(Near.begin(), Near.end(), [](const FSelectionKey& A, const FSelectionKey& B) { return IsFarther(B, A); });
		std::vector<uint32_t> Ids;
		for (const FSelectionKey& Each : Near)
		{
			Ids.push_back(Each.Id);
		}
		return Ids;
	}

	EUseKind GetUseKind(const FShadowState& World, uint32_t Id, bool bPicksUp)
	{
		constexpr uint32_t PortalFlag = 0x40000;
		constexpr uint32_t ContainerItemType = 0x200;
		const auto Found = World.GetObjects().find(Id);
		if (bPicksUp || Found == World.GetObjects().end())
		{
			return bPicksUp ? EUseKind::PickUp : EUseKind::Use;
		}
		const FPublicWeenieDesc& Description = Found->second.Description.Weenie;
		if (Description.DescriptionFlags & PortalFlag)
		{
			return EUseKind::Enter;
		}
		if ((Description.DescriptionFlags & CorpseFlag) || (Description.ItemType & ContainerItemType))
		{
			return EUseKind::Open;
		}
		return Description.ItemType & CreatureItemType ? EUseKind::Talk : EUseKind::Use;
	}

	std::optional<uint32_t> FindUseTarget(const FShadowState& World, const FSelectionKeyContext& Context,
		const std::function<bool(uint32_t)>& CanUse)
	{
		constexpr float SelectionReach = 10.0f;
		constexpr float FrontReach = 4.0f;
		constexpr float FrontCosine = 0.5f; // 60 degrees to either side
		constexpr float TouchReach = 1.5f;
		constexpr float StoodInReach = 0.5f; // the player's own width
		constexpr float NearbyReach = 6.0f;
		constexpr float UnopenedCorpseReach = 8.0f;
		constexpr float HeightReach = 3.0f;
		constexpr float ShownReach = 0.4f; // what is shown counts as this much nearer
		constexpr float ShownFrontCosine = 0.34f; // and stays in front to 70 degrees
		const auto PlayerObject = World.GetObjects().find(World.GetPlayerId());
		if (PlayerObject == World.GetObjects().end() || !Context.Player.CellId)
		{
			return std::nullopt;
		}
		const FPublicWeenieDesc& Player = PlayerObject->second.Description.Weenie;
		const auto IsUsable = [&](uint32_t Id, const FShadowObject& Object)
		{
			const FPublicWeenieDesc& Description = Object.Description.Weenie;
			return !(Description.DescriptionFlags & (PlayerFlag | HiddenFlag)) &&
				!(Object.Description.Physics.State & CloakedState) &&
				(!IsAttackable(Player, Description) || (Description.DescriptionFlags & VendorFlag)) && CanUse(Id);
		};
		const FShadowObject* Selected = Context.Selection ? FindPlaced(World, Context.Selection) : nullptr;
		// In a fight the button never turns to a bystander, which would break off the attack.
		if (Selected && IsInCombatStance(World) && IsAttackable(Player, Selected->Description.Weenie) &&
			!(Selected->Description.Weenie.DescriptionFlags & VendorFlag) &&
			Distance2D(Context.Player, Selected->Description.Physics.Position) <= SelectionReach)
		{
			return std::nullopt;
		}
		if (Selected && !IsUsable(Context.Selection, *Selected))
		{
			Selected = nullptr;
		}
		constexpr float NudgeReach = 3.0f;
		if (Context.bSelectionFromUse && !(Context.BrokenOffAt && Distance2D(Context.Player, *Context.BrokenOffAt) <= NudgeReach))
		{
			// Only what it happened to be: it stands with the rest.
			Selected = nullptr;
		}
		if (Selected && Distance2D(Context.Player, Selected->Description.Physics.Position) -
			(Context.Selection == Context.ShownUse ? ShownReach : 0.0f) <=
			(Selected->Description.Weenie.DescriptionFlags & CorpseFlag ? CorpseReach : SelectionReach))
		{
			return Context.Selection;
		}
		const FQuaternion& Turn = Context.Player.Rotation;
		const float FacingX = 2.0f * (Turn.X * Turn.Y - Turn.W * Turn.Z);
		const float FacingY = 1.0f - 2.0f * (Turn.X * Turn.X + Turn.Z * Turn.Z);
		FSelectionKey Front{FarScore, 0};
		FSelectionKey Nearest{FarScore, 0};
		FSelectionKey NearestCorpse{FarScore, 0};
		FSelectionKey FarCorpse{FarScore, 0};
		FSelectionKey FrontOpened{FarScore, 0};
		FSelectionKey NearestOpened{FarScore, 0};
		bool bShownUsable = false;
		bool bShownOpened = false;
		for (const auto& [Id, Object] : World.GetObjects())
		{
			if (Id == World.GetPlayerId() || (Id == Context.Selection && !Context.bSelectionFromUse) || !FindPlaced(World, Id))
			{
				continue;
			}
			float X = 0.0f;
			float Y = 0.0f;
			float Z = 0.0f;
			Offset(Context.Player, Object.Description.Physics.Position, X, Y, Z);
			const bool bShown = Id == Context.ShownUse;
			const float TrueDistance = std::sqrt(X * X + Y * Y);
			const float Distance = bShown ? std::max(TrueDistance - ShownReach, 0.0f) : TrueDistance;
			const bool bCorpse = (Object.Description.Weenie.DescriptionFlags & CorpseFlag) != 0;
			const bool bOpened = IsOpenedCorpse(Context, Id, Object);
			if (Distance > (bCorpse && !bOpened ? InsteadOfOpenedReach : NearbyReach) || std::abs(Z) > HeightReach ||
				!IsUsable(Id, Object))
			{
				continue;
			}
			if (bCorpse && Context.IsBehindWall && Context.IsBehindWall(Id))
			{
				continue;
			}
			if (bShown)
			{
				bShownUsable = true;
				bShownOpened = bOpened;
			}
			const auto Offer = [](FSelectionKey& Best, const FSelectionKey& Candidate)
			{
				Best = IsFarther(Best, Candidate) ? Candidate : Best;
			};
			const FSelectionKey Near{Distance, Id};
			if (bCorpse && !bOpened && Distance > UnopenedCorpseReach)
			{
				Offer(FarCorpse, Near);
				continue;
			}
			Offer(bOpened ? NearestOpened : Nearest, Near);
			if (bCorpse && !bOpened)
			{
				Offer(NearestCorpse, Near);
			}
			const float Cosine = TrueDistance > 0.01f ? (X * FacingX + Y * FacingY) / TrueDistance : 1.0f;
			if (Distance <= TouchReach || (Distance <= FrontReach && Cosine >= (bShown ? ShownFrontCosine : FrontCosine)))
			{
				// What the player faces beats something as close off to the side. One stood in, as a house's marker, has no
				// side, but a player in a doorway has the open door behind them.
				const bool bStoodIn = Distance <= StoodInReach && !(Object.Description.Weenie.DescriptionFlags & DoorFlag);
				const float Turned = bStoodIn ? 0.0f : 2.0f * (1.0f - Cosine);
				Offer(bOpened ? FrontOpened : Front, {Distance + Turned, Id});
			}
		}
		// A corpse still to be opened comes before one done with, wherever it lies; a door behind the player does not.
		for (const uint32_t Found : {Front.Id, NearestCorpse.Id, FrontOpened.Id, Selected ? Context.Selection : 0u, Nearest.Id,
			NearestOpened.Id})
		{
			if (Found)
			{
				// Rather than open one again, it goes a little further for a new one.
				const bool bAgain = Found == FrontOpened.Id || Found == NearestOpened.Id;
				// One opened since it was shown is not what the player means any more.
				if (Context.bTakesShownUse && bShownUsable && (!bShownOpened || (bAgain && !FarCorpse.Id)))
				{
					return Context.ShownUse;
				}
				return bAgain && FarCorpse.Id ? FarCorpse.Id : Found;
			}
		}
		return std::nullopt;
	}

	std::optional<uint32_t> FindCombatAutoTarget(const FShadowState& World, const FSelectionKeyContext& Context,
		bool bRecentAttack, const std::function<bool(uint32_t)>& IsExcluded)
	{
		if (bRecentAttack)
		{
			const uint32_t Attacker = GetCurrentAttacker(World);
			if (Attacker && FindVisibleObject(World, Attacker) && (!IsExcluded || !IsExcluded(Attacker)))
			{
				return Attacker;
			}
		}
		return Cycle(World, Context, ECandidateKind::Monster, 0, false, IsExcluded);
	}

	bool IsSelectionKey(uint32_t RetailAction)
	{
		return (RetailAction >= static_cast<uint32_t>(ESelectionKey::PreviousSelection) &&
				RetailAction <= static_cast<uint32_t>(ESelectionKey::UseNextUnopenedCorpse)) ||
			RetailAction == static_cast<uint32_t>(ESelectionKey::ClosestUnopenedCorpse) ||
			RetailAction == static_cast<uint32_t>(ESelectionKey::NextUnopenedCorpse);
	}

	bool IsCorpseUseSelectionKey(ESelectionKey Key)
	{
		return Key == ESelectionKey::UseClosestUnopenedCorpse || Key == ESelectionKey::UseNextUnopenedCorpse;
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
		case ESelectionKey::ClosestUnopenedCorpse:
		case ESelectionKey::UseClosestUnopenedCorpse:
			return Cycle(World, Context, ECandidateKind::UnopenedCorpse, 0);
		case ESelectionKey::NextUnopenedCorpse:
		case ESelectionKey::UseNextUnopenedCorpse:
			return Cycle(World, Context, ECandidateKind::UnopenedCorpse, 1);
		}
		return std::nullopt;
	}
}
