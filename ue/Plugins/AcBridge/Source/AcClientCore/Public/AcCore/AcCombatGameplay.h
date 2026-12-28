#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcMagicCombatEvents.h"

#include <vector>

namespace AcCore
{
	class FShadowState;
	struct FShadowObject;

	enum class ECombatMode : uint32_t
	{
		Unknown = 0,
		NonCombat = 1,
		Melee = 2,
		Missile = 4,
		Magic = 8
	};

	enum class EPlayerKillerAction : uint32_t
	{
		EnterLite = 0x028F,
		TravelToLiteArena = 0x0026,
		TravelToArena = 0x0027,
	};

	// Zero lets the server decide. A refusal uses retail's local failure code.
	AC_CORE_API uint32_t FindPlayerKillerActionRefusal(const FShadowState& World, EPlayerKillerAction Action);
	AC_CORE_API std::vector<uint8_t> EncodePlayerKillerAction(uint32_t Sequence, EPlayerKillerAction Action);

	struct FCombatMotionState
	{
		uint32_t Style = 0;
		bool bAvailable = false;
		bool bInPortal = false;
		bool bForwardReady = false;
		uint32_t PendingActionCount = 0;
		bool bHasManeuverTable = false;
	};

	AC_CORE_API ECombatMode GetPlayerCombatMode(const FShadowState& World);
	// Retail's ClientCombatSystem::SetCombatMode takes the mode it sends at once and follows the server's CombatMode
	// quality only when one arrives; a server that answers with the stance motion alone (GDLE) never sends it.
	AC_CORE_API bool SetSentPlayerCombatMode(FShadowState& World, ECombatMode Mode);
	AC_CORE_API ECombatMode GetDefaultCombatMode(const FShadowState& World);
	// What the player has in the hand that decides the combat mode: the weapon, else the held item. Null with neither.
	AC_CORE_API const FShadowObject* FindReadiedItem(const FShadowState& World);
	AC_CORE_API bool IsCombatModeCompatible(const FShadowState& World, ECombatMode Mode);
	AC_CORE_API bool IsCombatMotionReady(ECombatMode Mode, const FCombatMotionState& Motion, bool bForAttack);
	AC_CORE_API uint32_t ResolveCombatTarget(const FShadowState& World, uint32_t Selection);

	class FAttackCharge final
	{
	public:
		AC_CORE_API void Begin(uint32_t InTarget, uint32_t InHeight, uint32_t Style, double Now);
		// The key came up: the charge reached then is what the release can send (ClientCombatSystem::EndAttackRequest).
		AC_CORE_API void Release(double Now);
		AC_CORE_API void Reset();
		// A height chosen while the attack builds: it goes at that one.
		void SetHeight(uint32_t InHeight) { Height = InHeight; }
		AC_CORE_API float GetLevel(double Now) const;
		// The ordinary interface: released at or past the slider's power, the attack goes at once at the charge reached;
		// released short of it, it goes when the charge reaches the slider's power, at that power. Retail's release takes
		// max(charge, slider) (ClientCombatSystem::EndAttackRequest), and a short charge keeps building to the slider
		// (UseTime). bAtSlider is Mattekar's own: the player set the slider while holding this attack, so a charge already
		// past it goes at the slider's power too.
		AC_CORE_API std::optional<FTargetedAttack> TakeReady(double Now, float SliderPower, bool bAtSlider = false);
		// The advanced combat interface (player option 12): the attack goes on release, at the charge reached when released
		// (ClientCombatSystem::EndAttackRequest). Its target may be 0: the advanced build starts without one.
		AC_CORE_API std::optional<FTargetedAttack> TakeReleased();

		uint32_t GetTarget() const { return Target; }
		uint32_t GetHeight() const { return Height; }
		bool IsBuilding() const { return bBuilding; }
		bool IsHeld() const { return bHeld; }

	private:
		double Started = 0.0;
		double Duration = 1.0;
		float ReleasedLevel = 0.0f;
		uint32_t Target = 0;
		uint32_t Height = 0;
		bool bBuilding = false;
		bool bHeld = false;
	};
}
