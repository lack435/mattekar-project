// #2190: the effects the player pins to the HUD (the Effects window's Pin button, the HUD row under the
// effects indicator). The Magic domain owns the pins and follows the layout profile's `EffectPins` `pins`,
// as the Chat domain follows its tabs (AcMagicDomain.cpp builds the domain). The Spellbook's saved filters follow the
// same profile pushes.

#include "AcMagicDomain.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcEffectPinsWidget.h"
#include "AcMagicEffectPins.h"
#include "AcMagicWidget.h"
#include "AcUiWindowManager.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/PlatformTime.h"

UAcUiWindowManager* UAcMagicDomain::GetWindowManager() const
{
	if (Subsystem)
	{
		return Subsystem->GetDomain<UAcUiWindowManager>();
	}
	return TestWindowManager.Get();
}

void UAcMagicDomain::BindWindowManagerForTesting(UAcUiWindowManager* WindowManager)
{
	if (UAcUiWindowManager* Previous = TestWindowManager.Get())
	{
		Previous->OnLayoutProfilePushed().Remove(LayoutPushedHandle);
	}
	LayoutPushedHandle.Reset();
	TestWindowManager = WindowManager;
	if (WindowManager)
	{
		LayoutPushedHandle = WindowManager->OnLayoutProfilePushed().AddUObject(this, &UAcMagicDomain::HandleLayoutProfilePushed);
		HandleLayoutProfilePushed();
	}
}

void UAcMagicDomain::HandleLayoutProfilePushed()
{
	const UAcUiWindowManager* WindowManager = GetWindowManager();
	if (WindowManager && WindowManager->GetLayoutProfiles().IsActive())
	{
		LastLayoutGeneration = WindowManager->GetLayoutGeneration();
		SyncEffectPinsFromProfile();
		// The Spellbook's filters are the character's too (a character switch, a reset, a copy).
		if (MagicWidget)
		{
			MagicWidget->FollowSavedSpellFilters();
			MagicWidget->FollowSavedComponentView();
		}
	}
}

bool UAcMagicDomain::GetSavedSpellFilters(TArray<int32>& OutHiddenSchools, TArray<int32>& OutHiddenLevels) const
{
	if (UsesNativeCasting())
	{
		GetNativeSpellFilters(OutHiddenSchools, OutHiddenLevels);
		return true;
	}
	if (const UAcUiWindowManager* WindowManager = GetWindowManager())
	{
		return WindowManager->GetSpellFilters(OutHiddenSchools, OutHiddenLevels);
	}
	OutHiddenSchools.Reset();
	OutHiddenLevels.Reset();
	return false;
}

void UAcMagicDomain::SaveSpellFilters(TConstArrayView<int32> HiddenSchools, TConstArrayView<int32> HiddenLevels)
{
	if (UsesNativeCasting())
	{
		SetNativeSpellFilters(HiddenSchools, HiddenLevels);
		return;
	}
	if (UAcUiWindowManager* WindowManager = GetWindowManager())
	{
		WindowManager->RecordSpellFilters(HiddenSchools, HiddenLevels);
	}
}

EAcSpellTargetFilter UAcMagicDomain::GetSavedSpellTargetFilter() const
{
	// Retail has no server filter bit for self/other (#9857): always read from the character's layout profile.
	if (const UAcUiWindowManager* WindowManager = GetWindowManager())
	{
		return WindowManager->GetSpellTargetFilter();
	}
	return EAcSpellTargetFilter::All;
}

void UAcMagicDomain::SaveSpellTargetFilter(EAcSpellTargetFilter Filter)
{
	// Never sent to the server (#9857): always stored per character in the layout profile.
	if (UAcUiWindowManager* WindowManager = GetWindowManager())
	{
		WindowManager->RecordSpellTargetFilter(Filter);
	}
}

void UAcMagicDomain::SyncEffectPinsFromProfile()
{
	TArray<FAcLayoutEffectPin> Pins;
	if (const UAcUiWindowManager* WindowManager = GetWindowManager())
	{
		WindowManager->GetEffectPins(Pins);
	}
	EffectPins = MoveTemp(Pins);
	EffectPinsChanged.Broadcast();
}

void UAcMagicDomain::CommitEffectPins()
{
	if (UAcUiWindowManager* WindowManager = GetWindowManager())
	{
		// A tooling op (FAcUiToolingLayoutScope) records nothing: the edit lasts this session only.
		WindowManager->RecordEffectPins(EffectPins);
	}
	EffectPinsChanged.Broadcast();
}

bool UAcMagicDomain::IsEffectPinned(const FAcMagicEffectValue& Effect) const
{
	return AcMagicEffectPins::FindPin(EffectPins, Effect) != INDEX_NONE;
}

bool UAcMagicDomain::HasRoomForEffectPin() const
{
	return EffectPins.Num() < AcLayoutProfileFormat::MaxEffectPins;
}

bool UAcMagicDomain::ToggleEffectPin(const FAcMagicEffectValue& Effect)
{
	const int32 Existing = AcMagicEffectPins::FindPin(EffectPins, Effect);
	if (Existing != INDEX_NONE)
	{
		EffectPins.RemoveAt(Existing);
	}
	else if (HasRoomForEffectPin() && Effect.SpellId > 0 && Effect.SpellId <= AcLayoutProfileFormat::MaxEffectPinSpellId)
	{
		EffectPins.Add(AcMagicEffectPins::MakePin(Effect));
	}
	else
	{
		return false;
	}
	CommitEffectPins();
	return true;
}

bool UAcMagicDomain::UnpinEffect(int32 PinIndex)
{
	if (!EffectPins.IsValidIndex(PinIndex))
	{
		return false;
	}
	EffectPins.RemoveAt(PinIndex);
	CommitEffectPins();
	return true;
}

float UAcMagicDomain::GetEffectElapsedSeconds() const
{
	return Model ? static_cast<float>(FMath::Max(0.0, FPlatformTime::Seconds() - Model->GetObservedSeconds())) : 0.0f;
}

bool UAcMagicDomain::OpenEffectPin(int32 PinIndex)
{
	if (!Model || !Model->IsValid() || !EffectPins.IsValidIndex(PinIndex))
	{
		return false;
	}
	const TArray<AcMagicEffectPins::FResolvedPin> Resolved = AcMagicEffectPins::Resolve(
		MakeArrayView(&EffectPins[PinIndex], 1), Model->GetEffectValues(),
		[this](int64 SpellId) { return Model->FindSpell(SpellId); }, GetEffectElapsedSeconds());
	const AcMagicEffectPins::FResolvedPin& Pin = Resolved[0];
	if (!Pin.IsActive() && !Pin.bLearned)
	{
		return false;
	}
	EnsureMagicWidget();
	if (!MagicWidget)
	{
		return false;
	}
	if (Pin.IsActive())
	{
		MagicWidget->ShowEffect(Model->GetEffectValues()[Pin.EffectIndex].RawEnchantmentId);
	}
	else
	{
		MagicWidget->ShowSpell(Pin.SpellId);
	}
	return true;
}

void UAcMagicDomain::RefreshEffectPinCache(const TArray<FAcMagicEffectValue>& Effects)
{
	bool bChanged = false;
	for (FAcLayoutEffectPin& Pin : EffectPins)
	{
		const int32 Winner = AcMagicEffectPins::FindWinner(Pin, Effects, 0.0f);
		if (Winner == INDEX_NONE)
		{
			continue;
		}
		const FAcLayoutEffectPin Fresh = AcMagicEffectPins::MakePin(Effects[Winner]);
		// A category pin follows its line's latest spell; a spell pin's spell never changes.
		if (Fresh.SpellId != Pin.SpellId || Fresh.Name != Pin.Name || Fresh.IconId != Pin.IconId)
		{
			Pin.SpellId = Fresh.SpellId;
			Pin.Name = Fresh.Name;
			Pin.IconId = Fresh.IconId;
			bChanged = true;
		}
	}
	if (bChanged)
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Effect pins: display cache refreshed from the active effects (recorded with the next pin edit)"));
	}
}

void UAcMagicDomain::PoseEffectPinsForTooling(TConstArrayView<int64> SpellIds)
{
	if (SpellIds.IsEmpty())
	{
		SyncEffectPinsFromProfile();
		return;
	}
	TArray<FAcLayoutEffectPin> Pins;
	for (const int64 SpellId : SpellIds)
	{
		FAcLayoutEffectPin Pin;
		Pin.SpellId = SpellId;
		const FAcMagicEffectValue* Effect = Model
			? Model->GetEffectValues().FindByPredicate([SpellId](const FAcMagicEffectValue& Each) { return Each.SpellId == SpellId; })
			: nullptr;
		if (Effect)
		{
			Pin = AcMagicEffectPins::MakePin(*Effect);
		}
		else if (const FAcMagicSpellValue* Spell = Model ? Model->FindSpell(SpellId) : nullptr)
		{
			Pin.Name = Spell->Name.Left(AcLayoutProfileFormat::MaxEffectPinNameLength);
			Pin.IconId = Spell->IconId;
		}
		if (!Pins.ContainsByPredicate([&Pin](const FAcLayoutEffectPin& Each) { return Each.HasSameKey(Pin); }) &&
			Pins.Num() < AcLayoutProfileFormat::MaxEffectPins)
		{
			Pins.Add(MoveTemp(Pin));
		}
	}
	EffectPins = MoveTemp(Pins);
	UE_LOG(LogAcUi, Log, TEXT("Effect pins posed for this session (%d), not recorded"), EffectPins.Num());
	EffectPinsChanged.Broadcast();
}

void UAcMagicDomain::EnsureEffectPinsWidget()
{
	if (EffectPinsWidget)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	EffectPinsWidget = CreateWidget<UAcEffectPinsWidget>(World, UAcEffectPinsWidget::StaticClass());
	if (EffectPinsWidget)
	{
		EffectPinsWidget->SetMagicDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, EffectPinsWidget);
	}
}

void UAcMagicDomain::TeardownEffectPinsWidget()
{
	if (EffectPinsWidget)
	{
		EffectPinsWidget->RemoveFromParent();
		EffectPinsWidget->SetMagicDomain(nullptr);
		EffectPinsWidget = nullptr;
	}
}
