#include "AcCore/AcCombatGameplay.h"

#include "AcCore/AcGameEnvelopes.h"
#include "AcCore/AcShadowState.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace AcCore
{
	static constexpr uint32_t CombatModeQuality = 0x28;
	static constexpr uint32_t MeleeWeapon = 1u << 20;
	static constexpr uint32_t MissileWeapon = 1u << 22;
	static constexpr uint32_t HeldItem = 1u << 24;
	static constexpr uint32_t TwoHandedWeapon = 1u << 25;
	static constexpr uint32_t WeaponLocations = MeleeWeapon | MissileWeapon | TwoHandedWeapon;
	static constexpr uint32_t CasterItemType = 0x8000;
	static constexpr uint32_t CreatureItemType = 0x10;
	static constexpr uint32_t PlayerFlag = 1u << 3;
	static constexpr uint32_t AttackableFlag = 1u << 4;
	static constexpr uint32_t PlayerKillerFlag = 1u << 5;
	static constexpr uint32_t FreePlayerKillerFlag = 1u << 21;
	static constexpr uint32_t PlayerKillerLiteFlag = 1u << 25;
	static constexpr uint32_t MissileCombatUse = 2;
	static constexpr uint32_t DualWieldStyle = 0x80000046;

	static const FShadowObject* FindObject(const FShadowState& World, uint32_t Id)
	{
		const auto Object = World.GetObjects().find(Id);
		return Object == World.GetObjects().end() ? nullptr : &Object->second;
	}

	uint32_t FindPlayerKillerActionRefusal(const FShadowState& World, EPlayerKillerAction Action)
	{
		const FShadowObject* Player = FindObject(World, World.GetPlayerId());
		if (!Player)
		{
			return 0;
		}
		uint32_t Flags = Player->Description.Weenie.DescriptionFlags;
		if (const auto& Qualities = World.GetQualities())
		{
			constexpr uint32_t PlayerKillerStatusQuality = 134;
			const auto& Integers = Qualities->Properties.Integers.Entries;
			if (const auto Status = Integers.find(PlayerKillerStatusQuality); Status != Integers.end())
			{
				// Retail updates these two weenie flags when the status quality changes.
				constexpr int32_t PlayerKillerStatus = 4;
				constexpr int32_t PlayerKillerLiteStatus = 64;
				Flags = Status->second == PlayerKillerStatus ? PlayerKillerFlag
					: Status->second == PlayerKillerLiteStatus ? PlayerKillerLiteFlag : 0;
			}
		}
		switch (Action)
		{
		case EPlayerKillerAction::EnterLite:
			return (Flags & (PlayerKillerFlag | PlayerKillerLiteFlag)) != 0 ? 0x507u : 0;
		case EPlayerKillerAction::TravelToLiteArena:
			return (Flags & PlayerKillerLiteFlag) == 0 ? 0x560u : 0;
		case EPlayerKillerAction::TravelToArena:
			return (Flags & PlayerKillerFlag) == 0 ? 0x55Fu : 0;
		}
		return 0;
	}

	std::vector<uint8_t> EncodePlayerKillerAction(uint32_t Sequence, EPlayerKillerAction Action)
	{
		const uint32_t Words[] = {GameActionMessageType, Sequence, static_cast<uint32_t>(Action)};
		std::vector<uint8_t> Message(sizeof(Words));
		std::memcpy(Message.data(), Words, sizeof(Words));
		return Message;
	}

	ECombatMode GetPlayerCombatMode(const FShadowState& World)
	{
		const auto& Qualities = World.GetQualities();
		if (!Qualities || !FindObject(World, World.GetPlayerId()))
		{
			return ECombatMode::Unknown;
		}
		const auto& Integers = Qualities->Properties.Integers.Entries;
		const auto Mode = Integers.find(CombatModeQuality);
		return Mode == Integers.end() ? ECombatMode::NonCombat : static_cast<ECombatMode>(Mode->second);
	}

	bool SetSentPlayerCombatMode(FShadowState& World, ECombatMode Mode)
	{
		return FindObject(World, World.GetPlayerId()) &&
			World.SetLocalPlayerInteger(CombatModeQuality, static_cast<int32_t>(Mode));
	}

	ECombatMode GetDefaultCombatMode(const FShadowState& World)
	{
		const FShadowObject* Held = nullptr;
		for (const auto& [Id, Item] : World.GetItems())
		{
			if (!Item.bWielded || Item.ParentId != World.GetPlayerId() ||
				!(Item.WieldLocation & (WeaponLocations | HeldItem)))
			{
				continue;
			}
			const FShadowObject* Object = FindObject(World, Id);
			if (!Object)
			{
				return ECombatMode::Unknown;
			}
			if (Item.WieldLocation & WeaponLocations)
			{
				return Object->Description.Weenie.CombatUse == MissileCombatUse ? ECombatMode::Missile : ECombatMode::Melee;
			}
			Held = Object;
		}
		if (!Held)
		{
			return ECombatMode::Melee;
		}
		return (Held->Description.Weenie.ItemType & CasterItemType) ? ECombatMode::Magic : ECombatMode::Unknown;
	}

	const FShadowObject* FindReadiedItem(const FShadowState& World)
	{
		for (const uint32_t Locations : {WeaponLocations, HeldItem})
		{
			for (const auto& [Id, Item] : World.GetItems())
			{
				if (Item.bWielded && Item.ParentId == World.GetPlayerId() && (Item.WieldLocation & Locations))
				{
					return FindObject(World, Id);
				}
			}
		}
		return nullptr;
	}

	bool IsCombatModeCompatible(const FShadowState& World, ECombatMode Mode)
	{
		uint32_t Equipped = 0;
		for (const auto& [Id, Item] : World.GetItems())
		{
			if (Item.bWielded && Item.ParentId == World.GetPlayerId())
			{
				Equipped |= Item.WieldLocation;
			}
		}
		switch (Mode)
		{
		case ECombatMode::NonCombat: return true;
		case ECombatMode::Melee: return (Equipped & (MeleeWeapon | TwoHandedWeapon)) != 0 ||
			(Equipped & (WeaponLocations | HeldItem)) == 0;
		case ECombatMode::Missile: return (Equipped & MissileWeapon) != 0;
		case ECombatMode::Magic: return (Equipped & HeldItem) != 0;
		default: return false;
		}
	}

	bool IsCombatMotionReady(ECombatMode Mode, const FCombatMotionState& Motion, bool bForAttack)
	{
		if (!Motion.bAvailable || Motion.bInPortal)
		{
			return false;
		}
		switch (Mode)
		{
		case ECombatMode::NonCombat:
		case ECombatMode::Magic:
			return !bForAttack && Motion.PendingActionCount == 0;
		case ECombatMode::Melee:
			return Motion.bHasManeuverTable && (bForAttack || Motion.PendingActionCount == 0);
		case ECombatMode::Missile:
			// Retail's ready styles (re/wire/native-combat-actions.md): bow, crossbow, sling, thrown weapon, atlatl,
			// and a thrown weapon held with a shield. Without the last two the stance never left missile combat.
			return Motion.bForwardReady && (bForAttack || Motion.PendingActionCount == 0) &&
				(Motion.Style == 0x8000003F || Motion.Style == 0x80000041 || Motion.Style == 0x80000043 ||
				 Motion.Style == 0x80000047 || Motion.Style == 0x8000013B || Motion.Style == 0x8000013C);
		default:
			return false;
		}
	}

	uint32_t ResolveCombatTarget(const FShadowState& World, uint32_t Selection)
	{
		const FShadowObject* Player = FindObject(World, World.GetPlayerId());
		const FShadowObject* Target = FindObject(World, Selection);
		if (!Player || !Target || Selection == World.GetPlayerId())
		{
			return 0;
		}
		const auto SelectedItem = World.GetItems().find(Selection);
		if (SelectedItem != World.GetItems().end() && SelectedItem->second.ParentId == World.GetPlayerId())
		{
			return 0;
		}
		if (const uint32_t Parent = Target->Description.Physics.Parent.ObjectId)
		{
			Selection = Parent;
			Target = FindObject(World, Parent);
		}
		if (!Target || Selection == World.GetPlayerId() || !(Target->Description.Weenie.ItemType & CreatureItemType))
		{
			return 0;
		}
		const FPublicWeenieDesc& Local = Player->Description.Weenie;
		const FPublicWeenieDesc& Remote = Target->Description.Weenie;
		if ((Local.DescriptionFlags | Remote.DescriptionFlags) & FreePlayerKillerFlag)
		{
			return Selection;
		}
		if (Remote.DescriptionFlags & PlayerFlag)
		{
			return (Local.DescriptionFlags & Remote.DescriptionFlags &
				(PlayerKillerFlag | PlayerKillerLiteFlag)) ? Selection : 0;
		}
		return !Remote.PetOwnerId && (Remote.DescriptionFlags & AttackableFlag) ? Selection : 0;
	}

	void FAttackCharge::Begin(uint32_t InTarget, uint32_t InHeight, uint32_t Style, double Now)
	{
		Started = Now;
		Duration = Style == DualWieldStyle ? 0.8 : 1.0;
		Target = InTarget;
		Height = InHeight;
		ReleasedLevel = 0.0f;
		bBuilding = true;
		bHeld = true;
	}

	void FAttackCharge::Release(double Now)
	{
		if (bHeld)
		{
			ReleasedLevel = GetLevel(Now);
		}
		bHeld = false;
	}

	void FAttackCharge::Reset()
	{
		*this = {};
	}

	float FAttackCharge::GetLevel(double Now) const
	{
		return IsBuilding() ? static_cast<float>(std::clamp((Now - Started) / Duration, 0.0, 1.0)) : 0.0f;
	}

	std::optional<FTargetedAttack> FAttackCharge::TakeReady(double Now, float SliderPower, bool bAtSlider)
	{
		if (!IsBuilding() || IsHeld() || !std::isfinite(SliderPower) ||
			SliderPower < 0.0f || SliderPower > 1.0f ||
			(ReleasedLevel < SliderPower && GetLevel(Now) < SliderPower))
		{
			return std::nullopt;
		}
		const FTargetedAttack Attack{Target, Height, bAtSlider ? SliderPower : std::max(ReleasedLevel, SliderPower)};
		Reset();
		return Attack;
	}

	std::optional<FTargetedAttack> FAttackCharge::TakeReleased()
	{
		if (!IsBuilding() || IsHeld())
		{
			return std::nullopt;
		}
		const FTargetedAttack Attack{Target, Height, ReleasedLevel};
		Reset();
		return Attack;
	}
}
