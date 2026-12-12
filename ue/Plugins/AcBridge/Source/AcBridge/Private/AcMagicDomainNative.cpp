#include "AcMagicDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeMagic.h"
#include "AcLobbyNativePlayerState.h"
#include "AcMagicWidget.h"
#include "AcMagicWidgetParts.h"
#include "AcNativePlayerState.h"
#include "AcUiWindowManager.h"

static constexpr uint32 NativeSchoolFilterBits[] = {0x8, 0x4, 0x2, 0x1, 0x2000};
static_assert(UE_ARRAY_COUNT(NativeSchoolFilterBits) == AcMagicWidgetParts::SchoolCount);

bool UAcMagicDomain::ForgetNativeSpell(int64 SpellId)
{
	if (UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		Lobby && SpellId > 0 && SpellId <= MAX_uint32)
	{
		return AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {FAcNativeForgetSpell{static_cast<uint32>(SpellId)}});
	}
	return false;
}

bool UAcMagicDomain::CopyNativeComponents(TArray<FAcNativeComponentDefinition>& Out) const
{
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby && AcLobbyNativeMagic::CopyComponents(*Lobby, Out);
}

int32 UAcMagicDomain::GetNativeComponentLevel(uint32 Id) const
{
	return NativeDesiredComponents.FindRef(Id);
}

bool UAcMagicDomain::SetNativeComponentLevel(uint32 Id, int32 Level)
{
	if (UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		Lobby && Id && Level >= 0 && Level <= 5000 &&
		AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {AcCore::FSetDesiredComponent{Id, Level}}))
	{
		NativeDesiredComponents.Add(Id, Level);
		return true;
	}
	return false;
}

UAcUiInventoryModel* UAcMagicDomain::GetInventoryModel() const
{
	const UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
	return Inventory ? Inventory->GetModel() : nullptr;
}

FString UAcMagicDomain::GetSavedComponentOption(const TCHAR* Key) const
{
	FString Value;
	if (const UAcUiWindowManager* WindowManager = GetWindowManager();
		!WindowManager || !WindowManager->GetPanelOption(TEXT("Magic"), Key, Value))
	{
		Value.Reset();
	}
	return Value;
}

void UAcMagicDomain::SaveComponentOption(const TCHAR* Key, const FString& Value)
{
	if (UAcUiWindowManager* WindowManager = GetWindowManager())
	{
		// A tooling op (FAcUiToolingLayoutScope) records nothing: the choice lasts this session only.
		WindowManager->RecordPanelOption(TEXT("Magic"), Key, Value);
	}
}

void UAcMagicDomain::UpdateNativePlayerState()
{
	const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
	FAcNativePlayerState Native;
	if (!Lobby || !AcLobbyNativePlayerState::CopyPlayerState(*Lobby, NativePlayerStateRevision, Native))
	{
		return;
	}
	NativeDesiredComponents = MoveTemp(Native.DesiredComponents);
	if (NativeSpellFilters != Native.SpellbookFilters)
	{
		NativeSpellFilters = Native.SpellbookFilters;
		if (MagicWidget)
		{
			MagicWidget->FollowSavedSpellFilters();
		}
	}
}

void UAcMagicDomain::GetNativeSpellFilters(TArray<int32>& OutHiddenSchools, TArray<int32>& OutHiddenLevels) const
{
	OutHiddenSchools.Reset();
	OutHiddenLevels.Reset();
	for (int32 School = 1; School <= AcMagicWidgetParts::SchoolCount; ++School)
	{
		if (!(NativeSpellFilters & NativeSchoolFilterBits[School - 1]))
		{
			OutHiddenSchools.Add(School);
		}
	}
	for (int32 Level = 1; Level <= AcMagicWidgetParts::LevelCount; ++Level)
	{
		if (!(NativeSpellFilters & (1u << (Level + 3))))
		{
			OutHiddenLevels.Add(Level);
		}
	}
}

void UAcMagicDomain::SetNativeSpellFilters(TConstArrayView<int32> HiddenSchools, TConstArrayView<int32> HiddenLevels)
{
	uint32 EnabledBits = 0x2fffu;
	for (int32 School : HiddenSchools)
	{
		if (School >= 1 && School <= AcMagicWidgetParts::SchoolCount)
		{
			EnabledBits &= ~NativeSchoolFilterBits[School - 1];
		}
	}
	for (int32 Level : HiddenLevels)
	{
		if (Level >= 1 && Level <= AcMagicWidgetParts::LevelCount)
		{
			EnabledBits &= ~(1u << (Level + 3));
		}
	}
	SetNativeSpellFilterWord(EnabledBits);
}

bool UAcMagicDomain::SetNativeSpellFilterWord(uint32 EnabledBits)
{
	EnabledBits &= AC_SPELLBOOK_FILTER_CONTROLS;
	if (UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		Lobby && AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {FAcNativeFilterEdit{EnabledBits}}))
	{
		NativeSpellFilters = (NativeSpellFilters & ~AC_SPELLBOOK_FILTER_CONTROLS) | EnabledBits;
		return true;
	}
	return false;
}
