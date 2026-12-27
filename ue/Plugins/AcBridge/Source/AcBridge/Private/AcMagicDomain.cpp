#include "AcMagicDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcUiWindowManager.h"
#include "AcPresentationFrame.h"
#include "AcActionBarDomain.h"
#include "AcGamepadSpellsDomain.h"
#include "AcAssetLibrary.h"
#include "AcMagicWidget.h"
#include "AcSpellIconArt.h"
#include "AcEffectsIndicatorWidget.h"
#include "AcMessageShadowDomain.h"
#include "AcRetailSpellbookDomain.h"
#include "AcRetailUiDomain.h"
#include "AcSettingsDomain.h"
#include "AcPlayerOptionCatalog.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"

bool UAcMagicDomain::UsesNativeCasting() const
{
	const UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	return Input && Input->UsesNativeGameplayInput();
}

UAcActionBarDomain* UAcMagicDomain::GetSpellBar() const
{
	return Subsystem ? Subsystem->GetDomain<UAcActionBarDomain>() : nullptr;
}

UAcGamepadSpellsDomain* UAcMagicDomain::GetGamepadSpells() const
{
	return Subsystem ? Subsystem->GetDomain<UAcGamepadSpellsDomain>() : nullptr;
}

void UAcMagicDomain::CastLearnedSpell(int64 SpellId)
{
	if (SpellId > 0 && UsesNativeCasting())
	{
		Subsystem->RequestSpellCast(SpellId);
	}
}

namespace
{
	UAcMagicDomain* FindMagicDomain(UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World != nullptr
			? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		return Bridge != nullptr ? Bridge->GetDomain<UAcMagicDomain>() : nullptr;
	}

	FAutoConsoleCommandWithWorld GMagicToggleCmd(
		TEXT("ac.Magic.Toggle"),
		TEXT("Toggle the ADR 0035 Magic window."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			if (UAcMagicDomain* Magic = FindMagicDomain(World)) Magic->ToggleMagicWindow();
		}));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GMagicStatusCmd(
		TEXT("ac.Magic.Status"),
		TEXT("Report the current ADR 0035 Magic model."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
			[](const TArray<FString>&, UWorld* World, FOutputDevice& Ar)
			{
				UAcMagicDomain* Magic = FindMagicDomain(World);
				UAcMagicModel* Model = Magic != nullptr ? Magic->GetModel() : nullptr;
				if (Model == nullptr)
				{
					Ar.Log(TEXT("magic_model_unavailable"));
					return;
				}
				int32 Learned = 0;
				for (const FAcMagicSpellValue& Spell : Model->GetSpellValues())
					Learned += Spell.bLearned ? 1 : 0;
				int32 Helpful = 0;
				int32 Harmful = 0;
				int32 Sustained = 0;
				for (const FAcMagicEffectValue& Effect : Model->GetEffectValues())
				{
					Helpful += Effect.Classification == EAcMagicEffectClassification::Beneficial ? 1 : 0;
					Harmful += Effect.Classification == EAcMagicEffectClassification::Harmful ? 1 : 0;
					Sustained += Effect.Lifetime == EAcMagicEffectLifetime::SourceSustained ? 1 : 0;
				}
				Ar.Logf(TEXT("connected=%s valid=%s generation=%lld learned=%d effects=%d helpful=%d harmful=%d sustained=%d"),
					Model->IsConnected() ? TEXT("true") : TEXT("false"),
					Model->IsValid() ? TEXT("true") : TEXT("false"),
					Model->GetGeneration(), Learned, Model->GetEffectValues().Num(),
					Helpful, Harmful, Sustained);
			}));
}

// #2190 tooling (the UI gallery): "pose <spell id> ..." pins those spells for the session, never recorded;
// "clear" follows the profile again; no argument lists the pins.
static FAutoConsoleCommandWithWorldArgsAndOutputDevice GMagicEffectPinsCmd(
	TEXT("ac.Magic.EffectPins"),
	TEXT("ac.Magic.EffectPins [pose <spell id> ... | clear]: list, pose (session only) or clear the HUD's pinned effects."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			UAcMagicDomain* Magic = FindMagicDomain(World);
			if (Magic == nullptr)
			{
				Ar.Log(TEXT("magic_domain_unavailable"));
				return;
			}
			if (!Args.IsEmpty() && Args[0] == TEXT("clear"))
			{
				Magic->PoseEffectPinsForTooling({});
			}
			else if (!Args.IsEmpty() && Args[0] == TEXT("pose"))
			{
				TArray<int64> SpellIds;
				for (int32 Index = 1; Index < Args.Num(); ++Index)
				{
					const int64 SpellId = FCString::Strtoi64(*Args[Index], nullptr, 0);
					if (SpellId <= 0 || SpellId > AcLayoutProfileFormat::MaxEffectPinSpellId)
					{
						Ar.Logf(TEXT("error bad_spell_id %s"), *Args[Index]);
						return;
					}
					SpellIds.Add(SpellId);
				}
				if (SpellIds.IsEmpty() || SpellIds.Num() > AcLayoutProfileFormat::MaxEffectPins)
				{
					Ar.Logf(TEXT("error pose takes 1-%d spell ids"), AcLayoutProfileFormat::MaxEffectPins);
					return;
				}
				Magic->PoseEffectPinsForTooling(SpellIds);
			}
			else if (!Args.IsEmpty())
			{
				Ar.Log(TEXT("error usage: ac.Magic.EffectPins [pose <spell id> ... | clear]"));
				return;
			}
			FString Listed;
			for (const FAcLayoutEffectPin& Pin : Magic->GetEffectPins())
			{
				Listed += FString::Printf(TEXT(" %lld:%lld"), Pin.Category, Pin.SpellId);
			}
			Ar.Logf(TEXT("ok pins=%d%s"), Magic->GetEffectPins().Num(), *Listed);
		}));

/** Why the spellbook cannot be shown, in the player's words (the Magic window's state blocks). */
static FString MagicDisconnectedText()
{
	return NSLOCTEXT("MattekarMagic", "StatusDisconnected", "The game is not connected.").ToString();
}

static FString MagicWaitingText()
{
	return NSLOCTEXT("MattekarMagic", "StatusWaiting", "Your spellbook has not arrived yet.").ToString();
}

static FString MagicUnreadableText()
{
	return NSLOCTEXT("MattekarMagic", "StatusUnreadable",
		"Your spellbook could not be read. It will show again with the next update.").ToString();
}

void UAcMagicDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Model = NewObject<UAcMagicModel>(this);
	Model->SetSpellSource([this](int64 SpellId, FAcMagicSpellValue& Out)
	{
		return FindSpellDefinition(SpellId, Out);
	});
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		RegisterWindowHooks(*WindowManager);
		// #2190: the pins follow every profile push (a character switch, a reset, a copy).
		LayoutPushedHandle = WindowManager->OnLayoutProfilePushed().AddUObject(this, &UAcMagicDomain::HandleLayoutProfilePushed);
	}
}

void UAcMagicDomain::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	// Toggle-only: the key's toggle opens and closes; a tab opens through the show-tab path.
	const TWeakObjectPtr<UAcMagicDomain> Weak(this);
	FAcUiWindowHooks Hooks;
	Hooks.TabCount = UsesNativeCasting() ? 3 : 2;
	Hooks.Open = [Weak](int32 Tab, FAcUiControlOutcome& Outcome)
	{
		UAcMagicDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		if (Tab != INDEX_NONE)
		{
			Domain->ShowMagicTab(Tab);
			Outcome.Via = TEXT("UAcMagicDomain::ShowMagicTab");
			return true;
		}
		if (!Domain->IsMagicWindowOpen())
		{
			Domain->ToggleMagicWindow();
		}
		Outcome.Via = TEXT("UAcMagicDomain::ToggleMagicWindow");
		return true;
	};
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcMagicDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		if (Domain->IsMagicWindowOpen())
		{
			Domain->ToggleMagicWindow();
		}
		Outcome.Via = TEXT("UAcMagicDomain::ToggleMagicWindow");
		return true;
	};
	Hooks.Toggle = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcMagicDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		Domain->ToggleMagicWindow();
		Outcome.Via = TEXT("UAcMagicDomain::ToggleMagicWindow");
		return true;
	};
	WindowManager.RegisterWindowHooks(TEXT("Magic"), MoveTemp(Hooks));
}

void UAcMagicDomain::Deinitialize()
{
	if (Model != nullptr) Model->SetUnavailable(MagicDisconnectedText());
	if (UAcUiWindowManager* WindowManager = GetWindowManager())
	{
		WindowManager->OnLayoutProfilePushed().Remove(LayoutPushedHandle);
	}
	LayoutPushedHandle.Reset();
	TeardownEffectPinsWidget();
	TeardownEffectsIndicator();
	TeardownMagicWidget();
	LastSnapshotSeq = 0u;
	LastPlayerIid = 0u;
	Model = nullptr;
	Subsystem = nullptr;
}

void UAcMagicDomain::TickDomain(const FAcFrameContextV2& Ctx, float)
{
	if (Subsystem == nullptr || Model == nullptr || Subsystem->GetReader() == nullptr) return;
	bool bDisplayDurations = true;
	if (const UAcSettingsDomain* Settings = Subsystem->GetDomain<UAcSettingsDomain>())
	{
		Settings->ReadPlayerOption(AcPlayerOptionCatalog::DisplaySpellDurationsOptionId, bDisplayDurations);
	}
	Model->SetDisplayEffectDurations(bDisplayDurations);
	if (!Ctx.bInWorld || LastPlayerIid != Ctx.PlayerGuid)
	{
		AttemptedComponentLevelRepairs.Reset();
	}
	UpdateRetailSpellbook(Ctx);
	if (const UAcUiWindowManager* WindowManager = GetWindowManager();
		WindowManager && WindowManager->GetLayoutProfiles().IsActive() &&
		WindowManager->GetLayoutGeneration() != LastLayoutGeneration)
	{
		// Fallback: a generation that moved without a push is followed here (as Chat's tabs are).
		HandleLayoutProfilePushed();
	}
	if (Ctx.bInWorld)
	{
		if (LastPlayerIid != 0u && LastPlayerIid != Ctx.PlayerGuid)
		{
			if (MagicWidget != nullptr) MagicWidget->SetMagicOpen(false);
			LastSnapshotSeq = 0u;
			Model->SetUnavailable(MagicWaitingText());
		}
		LastPlayerIid = Ctx.PlayerGuid;
		UpdateNativePlayerState();
		EnsureMagicWidget();
		EnsureEffectsIndicator();
		EnsureEffectPinsWidget();
		HandleToggleKey();
	}
	else
	{
		LastSnapshotSeq = 0u;
		LastPlayerIid = 0u;
		NativePlayerStateRevision = 0u;
		NativeSpellFilters = 0x2fffu;
		NativeDesiredComponents.Reset();
		Model->SetUnavailable(MagicWaitingText());
		TeardownEffectPinsWidget();
		TeardownEffectsIndicator();
		TeardownMagicWidget();
	}
	// #2370: the frame's client clock, the one the bridge stamped the countdowns with.
	const AcLighting* Lighting = Ctx.Frame != nullptr ? &Ctx.Frame->header.lighting : nullptr;
	const TOptional<double> ClientNowSeconds = Lighting != nullptr && (Lighting->flags & AC_LIGHTING_STATE_VALID) != 0u
		? TOptional<double>(Lighting->game_time) : TOptional<double>();
	FAcMagicSnapshotState Snapshot;
	bool bRejected = false;
	if (Subsystem->GetReader()->ReadMagic(LastSnapshotSeq, Snapshot, &bRejected))
	{
		if (Snapshot.bValid && (Snapshot.bComplete || Snapshot.bSpellbookOnly) && Ctx.bInWorld &&
			Ctx.PlayerGuid != 0u && Snapshot.PlayerIid == Ctx.PlayerGuid)
		{
			ApplySnapshot(Snapshot, ClientNowSeconds);
		}
		else
		{
			Model->SetUnavailable(MagicWaitingText());
		}
	}
	else if (bRejected)
	{
		Model->SetUnavailable(MagicUnreadableText());
	}
	else if (ClientNowSeconds.IsSet())
	{
		AgeUnagedEffects(ClientNowSeconds.GetValue());
	}
}

void UAcMagicDomain::OnBridgeLost()
{
	ResetRetailSpellbook();
	LastSnapshotSeq = 0u;
	LastPlayerIid = 0u;
	NativePlayerStateRevision = 0u;
	NativeSpellFilters = 0x2fffu;
	NativeDesiredComponents.Reset();
	if (Model != nullptr) Model->SetUnavailable(MagicDisconnectedText());
	TeardownEffectPinsWidget();
	TeardownEffectsIndicator();
	TeardownMagicWidget();
}

static FAcMagicSpellValue MakeSpellValue(const FAcMagicSpellState& Source)
{
	FAcMagicSpellValue Value;
	Value.SpellId = static_cast<int64>(Source.SpellId);
	Value.IconId = static_cast<int64>(Source.IconId);
	Value.Category = static_cast<int64>(Source.Category);
	Value.Level = static_cast<int32>(Source.IconPowerLevel);
	Value.School = static_cast<int32>(Source.School);
	Value.Power = Source.Power;
	Value.BaseMana = Source.BaseMana;
	Value.BaseRange = Source.BaseRange;
	Value.RangePerSkill = Source.RangePerSkill;
	Value.DurationSeconds = static_cast<float>(Source.DurationSeconds);
	Value.DisplayOrder = Source.DisplayOrder;
	Value.bLearned = Source.bLearned;
	Value.bHelpful = (Source.Bitfield & 0x04u) != 0u;
	Value.Name = Source.Name;
	Value.Description = Source.Description;
	Value.Bitfield = static_cast<int32>(Source.Bitfield);
	Value.TargetType = static_cast<int32>(Source.TargetType);
	Value.ScarabLevel = static_cast<int32>(Source.ScarabLevel);
	return Value;
}

bool UAcMagicDomain::FindSpellDefinition(int64 SpellId, FAcMagicSpellValue& Out) const
{
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	FAcMagicSpellState Definition;
	if (!Reader || SpellId <= 0 || SpellId > MAX_uint32 || !Reader->FindSpellDefinition(static_cast<uint32>(SpellId), Definition))
	{
		return false;
	}
	Out = MakeSpellValue(Definition);
	return true;
}

void UAcMagicDomain::ApplySnapshot(const FAcMagicSnapshotState& Snapshot, TOptional<double> ClientNowSeconds)
{
	TArray<FAcMagicSpellValue> Spells;
	Spells.Reserve(Snapshot.Spells.Num());
	TMap<uint32, const FAcMagicSpellState*> Definitions;
	for (const FAcMagicSpellState& Source : Snapshot.Spells)
	{
		Definitions.Add(Source.SpellId, &Source);
		Spells.Add(MakeSpellValue(Source));
	}
	TArray<FAcMagicEffectValue> Effects;
	Effects.Reserve(Snapshot.Effects.Num());
	for (const FAcMagicEffectState& Source : Snapshot.Effects)
	{
		const FAcMagicSpellState* const* Definition = Definitions.Find(Source.SpellId);
		if (Definition == nullptr || *Definition == nullptr) continue;
		FAcMagicEffectValue Value;
		Value.RawEnchantmentId = static_cast<int64>(Source.RawEnchantmentId);
		Value.SpellId = static_cast<int64>(Source.SpellId);
		Value.SourceObjectId = static_cast<int64>(Source.SourceIid);
		Value.Category = static_cast<int64>(Source.Category);
		Value.PowerLevel = Source.PowerLevel;
		Value.Classification = Source.bHelpful
			? EAcMagicEffectClassification::Beneficial
			: Source.bHarmful ? EAcMagicEffectClassification::Harmful
			: EAcMagicEffectClassification::Unclassified;
		Value.Lifetime = Source.bTimed ? EAcMagicEffectLifetime::Timed
			: Source.bSourceSustained ? EAcMagicEffectLifetime::SourceSustained
			: EAcMagicEffectLifetime::Unknown;
		Value.DurationSeconds = Source.DurationSeconds;
		Value.RemainingSeconds = Source.RemainingSeconds;
		Value.Name = (*Definition)->Name;
		Value.Description = (*Definition)->Description;
		Value.IconId = static_cast<int64>((*Definition)->IconId);
		Value.Bitfield = static_cast<int32>((*Definition)->Bitfield);
		Value.ScarabLevel = static_cast<int32>((*Definition)->ScarabLevel);
		Effects.Add(MoveTemp(Value));
	}
	RefreshEffectPinCache(Effects);
	// #2370: the snapshot republishes only on a change, so its countdowns may be older than this read.
	// With no clock yet they count from now until a frame brings one (#2387, AgeUnagedEffects).
	const double AgeSeconds = Snapshot.bObservedTimeValid && ClientNowSeconds.IsSet()
		? AcBridge_ClientClockAgeSeconds(AcBridge_ClientClockMs(ClientNowSeconds.GetValue()), Snapshot.ObservedClientMs)
		: 0.0;
	bUnagedObserved = Snapshot.bObservedTimeValid && !ClientNowSeconds.IsSet();
	UnagedObservedClientMs = Snapshot.ObservedClientMs;
	UnagedGeneration = Snapshot.Generation;
	Model->ReplaceSnapshot(Snapshot.PlayerIid, Snapshot.Generation,
		MoveTemp(Spells), MoveTemp(Effects), AgeSeconds, !Snapshot.bSpellbookOnly);
}

void UAcMagicDomain::AgeUnagedEffects(double ClientNowSeconds)
{
	if (!bUnagedObserved)
	{
		return;
	}
	bUnagedObserved = false;
	// Only the effects that snapshot built: the model may since have gone unavailable.
	if (Model != nullptr && Model->IsValid() && Model->GetGeneration() == static_cast<int64>(UnagedGeneration))
	{
		// Never later than the read: the basis only moves back.
		const double ReadAge = FPlatformTime::Seconds() - Model->GetObservedSeconds();
		const double ClockAge = AcBridge_ClientClockAgeSeconds(AcBridge_ClientClockMs(ClientNowSeconds), UnagedObservedClientMs);
		Model->RebaseEffectCountdowns(FMath::Max(ReadAge, ClockAge));
	}
}

// While Original View hosts retail's UI, the Magic window is retail's spellbook page; each view keeps its own open
// state.
static UAcRetailSpellbookDomain* FindHostedSpellbook(const UAcBridgeSubsystem* Subsystem)
{
	const UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	return Host && Host->IsHosting() ? Subsystem->GetDomain<UAcRetailSpellbookDomain>() : nullptr;
}

bool UAcMagicDomain::IsMagicWindowOpen() const
{
	if (const UAcRetailSpellbookDomain* Spellbook = FindHostedSpellbook(Subsystem))
	{
		return Spellbook->IsOpen();
	}
	return MagicWidget != nullptr && MagicWidget->IsMagicOpen();
}

uint32 UAcMagicDomain::GetSpellbookFilterMask() const
{
	if (UsesNativeCasting())
	{
		return NativeSpellFilters;
	}
	if ((RetailSpellbook.flags & AC_SPELLBOOK_FILTER_VALID) != 0u)
	{
		return RetailSpellbook.filters;
	}
	const UAcMessageShadowDomain* Shadow = Subsystem ? Subsystem->GetDomain<UAcMessageShadowDomain>() : nullptr;
	const std::optional<AcCore::FPlayerDescriptionOptions>& Options =
		Shadow && LastPlayerIid != 0u && Shadow->GetShadow().GetPlayerId() == LastPlayerIid
			? Shadow->GetShadow().GetPlayerOptions() : std::optional<AcCore::FPlayerDescriptionOptions>();
	return Options ? Options->SpellbookFilters : AcCore::FPlayerDescriptionOptions().SpellbookFilters;
}

void UAcMagicDomain::ToggleMagicWindow()
{
	if (UAcRetailSpellbookDomain* Spellbook = FindHostedSpellbook(Subsystem))
	{
		Spellbook->SetOpen(!Spellbook->IsOpen());
		return;
	}
	EnsureMagicWidget();
	if (MagicWidget != nullptr) MagicWidget->SetMagicOpen(!MagicWidget->IsMagicOpen());
}

void UAcMagicDomain::ShowMagicTab(int32 Index)
{
	if (UAcRetailSpellbookDomain* Spellbook = FindHostedSpellbook(Subsystem))
	{
		Spellbook->SetOpen(true);
		return;
	}
	EnsureMagicWidget();
	if (MagicWidget != nullptr)
	{
		MagicWidget->SetActiveTabForVerification(Index);
		MagicWidget->SetMagicOpen(true);
	}
}

void UAcMagicDomain::ShowEffects(int32 Filter)
{
	EnsureMagicWidget();
	if (MagicWidget)
	{
		MagicWidget->ShowEffects(Filter);
	}
}

void UAcMagicDomain::ToggleEffects(int32 Filter)
{
	if (MagicWidget && MagicWidget->IsShowingEffects(Filter))
	{
		MagicWidget->SetMagicOpen(false);
		return;
	}
	ShowEffects(Filter);
}

// The spell bar's resolver is the one rendition plan for spell icons, so Magic, its effect pins and
// examine show the same Remastered art the bar does (the asset library alone knows only the runtime
// Restored and Classic corpora).
UTexture2D* UAcMagicDomain::ResolveSpellIcon(uint32 IconId, bool bReversed, UMaterialInterface** OutReversedRim) const
{
	if (OutReversedRim)
	{
		*OutReversedRim = nullptr;
	}
	UAcActionBarDomain* ActionBar = Subsystem != nullptr
		? Subsystem->GetDomain<UAcActionBarDomain>() : nullptr;
	if (ActionBar == nullptr)
	{
		return nullptr;
	}
	bool bReversedFill = false;
	UTexture2D* Icon = ActionBar->ResolveSpellIcon(IconId, bReversed, &bReversedFill);
	if (Icon && bReversed && !bReversedFill && OutReversedRim)
	{
		*OutReversedRim = ActionBar->ResolveSpellIconRim(*Icon);
	}
	return Icon;
}

FAcUiItemArt UAcMagicDomain::SpellArt(int64 IconId, int32 ScarabLevel, int32 Bitfield) const
{
	UAcActionBarDomain* ActionBar = Subsystem != nullptr
		? Subsystem->GetDomain<UAcActionBarDomain>() : nullptr;
	return ActionBar != nullptr ? ActionBar->SpellArt(IconId, ScarabLevel, Bitfield) : FAcUiItemArt();
}

uint64 UAcMagicDomain::GetSpellIconResidencyGeneration() const
{
	const UAcAssetLibrary* Assets = Subsystem != nullptr
		? Subsystem->GetDomain<UAcAssetLibrary>() : nullptr;
	const UAcActionBarDomain* ActionBar = Subsystem != nullptr
		? Subsystem->GetDomain<UAcActionBarDomain>() : nullptr;
	return (Assets != nullptr ? Assets->GetRuntimeSpellIconResidencyGeneration() : 0u) +
		(ActionBar != nullptr ? ActionBar->GetSpellIconLoadGeneration() : 0u);
}

void UAcMagicDomain::EnsureMagicWidget()
{
	if (MagicWidget != nullptr) return;
	UWorld* World = Subsystem != nullptr ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr) return;
	MagicWidget = CreateWidget<UAcMagicWidget>(World, UAcMagicWidget::StaticClass());
	if (MagicWidget != nullptr)
	{
		MagicWidget->SetMagicDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, MagicWidget);
		MagicWidget->SetMagicOpen(false);
	}
}

void UAcMagicDomain::TeardownMagicWidget()
{
	if (MagicWidget != nullptr)
	{
		MagicWidget->RemoveFromParent();
		MagicWidget->SetMagicDomain(nullptr);
		MagicWidget = nullptr;
	}
}

void UAcMagicDomain::EnsureEffectsIndicator()
{
	if (EffectsIndicator)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	EffectsIndicator = CreateWidget<UAcEffectsIndicatorWidget>(World, UAcEffectsIndicatorWidget::StaticClass());
	if (EffectsIndicator)
	{
		EffectsIndicator->SetMagicDomain(this);
		// #3311: the vitae indicator reads the character (its model lives as long as the subsystem).
		EffectsIndicator->SetCharacterModel(Subsystem->GetCharacterModel());
		UAcUiWindowManager::PresentIn(Subsystem, EffectsIndicator);
	}
}

void UAcMagicDomain::TeardownEffectsIndicator()
{
	if (EffectsIndicator)
	{
		EffectsIndicator->RemoveFromParent();
		EffectsIndicator->SetMagicDomain(nullptr);
		EffectsIndicator->SetCharacterModel(nullptr);
		EffectsIndicator = nullptr;
	}
}

void UAcMagicDomain::HandleToggleKey()
{
	UAcBridgeInput* Input = Subsystem != nullptr ? Subsystem->GetInputSource() : nullptr;
	if (!Input)
	{
		return;
	}
	// #5942: in Original View the keys are retail's F5 and F6, each its spellbook tab (re/wire/ui-spellbook.md). In
	// Remastered the Magic window has no components tab (they are Inventory items), so the components key does nothing.
	UAcRetailSpellbookDomain* Hosted = FindHostedSpellbook(Subsystem);
	if (Input->ConsumeActionPressed(TEXT("ui.magic")))
	{
		if (Hosted)
		{
			Hosted->ToggleTab(false);
		}
		else
		{
			ToggleMagicWindow();
		}
	}
	else if (Input->ConsumeActionPressed(TEXT("ui.spell_components")) && Hosted)
	{
		Hosted->ToggleTab(true);
	}
}
