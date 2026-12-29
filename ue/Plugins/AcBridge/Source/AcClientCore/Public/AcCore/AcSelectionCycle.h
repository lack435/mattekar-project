#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcMotionMessages.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace AcCore
{
	class FShadowState;

	/** The keyboard selection keys retail's CPlayerSystem::OnAction takes, by retail input action. */
	enum class ESelectionKey : uint32_t
	{
		PreviousSelection = 0x1000002Eu,
		ClosestCompassItem = 0x1000002Fu,
		PreviousCompassItem = 0x10000030u,
		NextCompassItem = 0x10000031u,
		ClosestItem = 0x10000032u,
		PreviousItem = 0x10000033u,
		NextItem = 0x10000034u,
		ClosestMonster = 0x10000035u,
		PreviousMonster = 0x10000036u,
		NextMonster = 0x10000037u,
		LastAttacker = 0x10000038u,
		ClosestPlayer = 0x10000039u,
		PreviousPlayer = 0x1000003Au,
		NextPlayer = 0x1000003Bu,
		PreviousFellow = 0x1000003Cu,
		NextFellow = 0x1000003Du,
		UseClosestUnopenedCorpse = 0x1000003Eu,
		UseNextUnopenedCorpse = 0x1000003Fu,
		ClosestUnopenedCorpse = 0x10000121u,
		NextUnopenedCorpse = 0x10000122u,
	};

	/** Whether the player may attack the object now (ClientCombatSystem::ObjectIsAttackable). */
	AC_CORE_API bool IsAttackable(const FShadowState& World, uint32_t Id);
	AC_CORE_API bool IsSelectionKey(uint32_t RetailAction);
	AC_CORE_API bool IsCorpseUseSelectionKey(ESelectionKey Key);

	struct FSelectionKeyContext
	{
		/** Where the player stands (its cell picks the radar radius: 75 m outdoors, 25 m inside). */
		FObjectPosition Player;
		uint32_t Selection = 0;
		/** Retail's one-slot history (SetSelectedObject keeps the object it replaces). */
		uint32_t PreviousSelection = 0;
		/** Retail's ACCWeenieObject::HasCorpseBeenOpened: true for corpses already opened this session. */
		std::function<bool(uint32_t)> IsCorpseOpened;
		/** The use button picked the selection by itself (FindUseTarget), so its next press looks again. */
		bool bSelectionFromUse = false;
		/** Where the player broke off the walk to that selection: a nudge from there does not let go of it. */
		std::optional<FObjectPosition> BrokenOffAt;
		/** A corpse the player has just closed with things left in it, which Previous returns to first (FindStanceTarget). */
		uint32_t JustClosedCorpse = 0;
		/** True for a corpse the player cannot see, which the use button leaves alone (FindUseTarget). */
		std::function<bool(uint32_t)> IsBehindWall;
		/** FindUseTarget: what the player is shown that the use button uses (#10023). It is kept a little longer than it was
		 *  picked for, so that two things about as near don't take turns. */
		uint32_t ShownUse = 0;
		/** FindUseTarget: the button is pressed, which takes ShownUse while it still can be used. */
		bool bTakesShownUse = false;
		/** FindStanceTarget: whether the player sees the object, on screen and with no wall between. Unset: not known. */
		std::function<bool(uint32_t)> IsInSight;
		/** The step follows another one closely: it goes on from a selection out of sight. */
		bool bStepsOn = false;
		/** FindStanceTarget: who has just attacked the player, which Nearest takes first in peace if it is a monster. 0: nobody. */
		uint32_t Attacker = 0;
		/** Meters the walk looks out to when that is less than the radar's. */
		std::optional<float> Reach;
	};

	/** What a selection key selects (#5765): the object, 0 to clear the selection, or nothing to leave it (retail
	 *  says nothing when no object qualifies). Candidates are what retail's CPlayerSystem::SelectNext
	 *  walks: placed objects of the key's kind within the radar radius, ordered by 2D distance plus 1.2 times the
	 *  height difference, then by id; Next steps farther and wraps to the closest, Previous steps nearer and wraps
	 *  to the farthest. */
	AC_CORE_API std::optional<uint32_t> FindSelectionKeyTarget(const FShadowState& World, ESelectionKey Key,
		const FSelectionKeyContext& Context);

	enum class ETargetStep : uint8_t { Nearest, Previous, Next };

	/** What a gamepad's target buttons select (#9506): monsters in a combat stance, else who and what the player can
	 *  deal with (townsfolk, vendors, portals, lifestones) and other players, whom Nearest only takes when there is
	 *  nothing else. Corpses within 25 m are among them in peace, and in a combat stance once no monster is left: those
	 *  already opened after everything else, and a step from one of them goes to one still to be opened. With no monster
	 *  to fight, Previous goes to JustClosedCorpse first. Ordered as the selection keys are; a step from anything that is
	 *  not such a target starts at the nearest. Nothing when none is in radar range.
	 *  With IsInSight, those in sight come before all others, and in peace the monsters in sight are among them, a few
	 *  meters farther than they are so that someone to talk to just as near comes first. A step from a selection out of
	 *  sight starts at the nearest in sight, unless bStepsOn. A lock (Reach) and a spell that helps others don't ask.
	 *  Attacker comes before everything else for Nearest in peace, in sight or not.
	 *  bHelpsOthers: the spell to be cast helps others, so in the magic stance the fellows come first, in the roster's
	 *  order (#10029), then the other players near to far, and the monsters after them; bTakesCaster: it goes on the player as well, who is before them all. Without it no player who can't be attacked is a target in a combat stance. */
	AC_CORE_API std::optional<uint32_t> FindStanceTarget(const FShadowState& World, ETargetStep Step,
		const FSelectionKeyContext& Context, bool bHelpsOthers = false, bool bTakesCaster = false);

	/** What a gamepad's use button uses (#9506): the selection when the player chose it and it is usable and near, else the
	 *  best usable thing in front of the player, else a corpse close by not opened yet, else an opened one in front, else
	 *  the chosen selection from farther off, else the nearest usable thing close by, an opened corpse last. Rather than
	 *  open one again it goes up to 15 m for one not opened yet. Never
	 *  another player nor a living monster, and nothing at all while a living monster near by is selected in a combat
	 *  stance. CanUse answers for an object the world holds. */
	AC_CORE_API std::optional<uint32_t> FindUseTarget(const FShadowState& World, const FSelectionKeyContext& Context,
		const std::function<bool(uint32_t)>& CanUse);

	/** The corpses near enough for FindUseTarget to look at, nearest first. */
	AC_CORE_API std::vector<uint32_t> FindUseCorpses(const FShadowState& World, const FObjectPosition& Player);

	/** What the use button does with an object (#10023). */
	enum class EUseKind : uint8_t { Use, Talk, Open, Enter, PickUp };
	/** bPicksUp: using it takes it into the pack. */
	AC_CORE_API EUseKind GetUseKind(const FShadowState& World, uint32_t Id, bool bPicksUp);

	/** Whether the object stands or lies in the world, with nobody carrying or wearing it. */
	AC_CORE_API bool IsPlaced(const FShadowState& World, uint32_t Id);

	/** What a gamepad's target buttons select while an item waits for its target (#9506): only what Accepts takes, near
	 *  enough to walk to. Ordered and stepped as FindStanceTarget. bFellowsFirst: fellows come before all others, in the
	 *  roster's order, and Nearest takes the nearest of them. */
	AC_CORE_API std::optional<uint32_t> FindAimTarget(const FShadowState& World, ETargetStep Step,
		const FSelectionKeyContext& Context, const std::function<bool(uint32_t)>& Accepts,
		bool bFellowsFirst = false);

	/** Which side a selected object is on (#10029): a player or fellow to help, or something to attack. */
	enum class ETargetSide : uint8_t { Neither, Friend, Enemy };
	AC_CORE_API ETargetSide GetTargetSide(const FShadowState& World, uint32_t Id);

	/** Whether the target buttons could still come to an object selected before: placed, shown and within the radar's
	 *  range, or near enough to walk to with an item (bForItem). */
	AC_CORE_API bool CanReturnTo(const FShadowState& World, const FSelectionKeyContext& Context, uint32_t Id, bool bForItem);

	/** Who the server says attacks the player, however long ago; 0 for nobody. */
	AC_CORE_API uint32_t GetCurrentAttacker(const FShadowState& World);

	/** A recent, still-present attacker takes precedence over the Closest Monster search. Both skip excluded ids. */
	AC_CORE_API std::optional<uint32_t> FindCombatAutoTarget(const FShadowState& World,
		const FSelectionKeyContext& Context, bool bRecentAttack, const std::function<bool(uint32_t)>& IsExcluded = {});

	/** Timer for a selected world object's range registration. The owner supplies the current draw latch. */
	class AC_CORE_API FSelectionRangeCheck final
	{
	public:
		void Register(const FObjectPosition& Player, double Now);
		bool IsRegistered() const { return Radius > 0.0f; }
		bool IsDue(double Now) const { return Now >= NextCheck; }
		bool ShouldClear(const FObjectPosition& Player, const FObjectPosition& Target, double Now, bool bInView);

	private:
		float Radius = 0.0f;
		double NextCheck = 0.0;
	};
}
