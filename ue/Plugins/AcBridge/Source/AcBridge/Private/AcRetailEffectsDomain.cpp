#include "AcRetailEffectsDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "Algo/StableSort.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"

namespace AcRetailEffects
{
	static constexpr uint32 Layout = 0x2100001Bu;
	static constexpr uint32 BeneficialRoot = 0x1000011Fu;
	static constexpr uint32 HarmfulRoot = 0x10000121u;
	static constexpr uint32 Close = 0x100000FCu;
	static constexpr uint32 List = 0x10000123u;
	static constexpr uint32 Details = 0x10000126u;
	static constexpr uint32 RowTemplate = 0x10000128u;
	static constexpr uint32 Icon = 0x10000129u;
	static constexpr uint32 Name = 0x1000012Au;
	static constexpr uint32 Countdown = 0x1000012Bu;
	static constexpr uint32 GameStrings = 0x23000001u;
	static constexpr uint32 NoSpells = 0x0C8B7BF3u;
	static constexpr uint32 SelectSpell = 0x080E6E5Cu;
}

static FString FormatCountdown(const FAcMagicEffectValue& Effect, float Elapsed)
{
	const float Remaining = Effect.RemainingSeconds - Elapsed;
	if (Effect.Lifetime != EAcMagicEffectLifetime::Timed || !FMath::IsFinite(Remaining) || Remaining < 0.0f)
	{
		return {};
	}
	const int32 Seconds = static_cast<int32>(FMath::Min<double>(Remaining, MAX_int32));
	const int32 Hours = Seconds / 3600;
	const int32 Minutes = (Seconds / 60) % 60;
	return Hours > 0
		? FString::Printf(TEXT("%d:%02d:%02d"), Hours, Minutes, Seconds % 60)
		: FString::Printf(TEXT("%d:%02d"), Minutes, Seconds % 60);
}

void UAcRetailEffectsDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcRetailEffectsDomain::Deinitialize()
{
	OnBridgeLost();
	BeneficialPage.Surface = nullptr;
	HarmfulPage.Surface = nullptr;
	Subsystem = nullptr;
}

void UAcRetailEffectsDomain::OnBridgeLost()
{
	ReleasePages();
	ActiveBeneficialPage.Reset();
	BeneficialPage.SelectedSpell = 0;
	HarmfulPage.SelectedSpell = 0;
	PlayerId = 0;
	BridgeEpoch = 0;
}

bool UAcRetailEffectsDomain::HasEffects(bool bBeneficial) const
{
	const UAcMagicModel* Model = Subsystem ? Subsystem->GetMagicModel() : nullptr;
	const EAcMagicEffectClassification Classification =
		bBeneficial ? EAcMagicEffectClassification::Beneficial : EAcMagicEffectClassification::Harmful;
	return Model && Model->AreEffectsAvailable() && Model->GetEffectValues().ContainsByPredicate(
		[Classification](const FAcMagicEffectValue& Effect) { return Effect.Classification == Classification; });
}

void UAcRetailEffectsDomain::TogglePage(bool bBeneficial)
{
	if (!HasEffects(bBeneficial))
	{
		return;
	}
	if (ActiveBeneficialPage.IsSet() && *ActiveBeneficialPage == bBeneficial)
	{
		ClosePage(bBeneficial);
	}
	else
	{
		ActiveBeneficialPage = bBeneficial;
		GetPage(bBeneficial).NextRefreshSeconds = 0.0;
	}
}

void UAcRetailEffectsDomain::ClosePage(bool bBeneficial)
{
	if (ActiveBeneficialPage.IsSet() && *ActiveBeneficialPage == bBeneficial)
	{
		ActiveBeneficialPage.Reset();
	}
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (UAcRetailWindowSurface* Surface = GetPage(bBeneficial).Surface; Host && Surface)
	{
		Host->ReleasePanelPage(*Surface);
	}
}

void UAcRetailEffectsDomain::ReleasePages()
{
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	for (FAcRetailEffectsPage* Page : {&BeneficialPage, &HarmfulPage})
	{
		if (Page->Surface)
		{
			if (Host)
			{
				// View and session changes release directly so they do not reopen a covered page.
				Host->ReleaseWindow(*Page->Surface);
			}
			Page->Surface->Bind(nullptr);
		}
		Page->Window.Reset();
		Page->RowSpells.Reset();
		Page->Generation.Reset();
		Page->NextRefreshSeconds = 0.0;
	}
	WindowAppearance.Reset();
}

void UAcRetailEffectsDomain::TickDomain(const FAcFrameContextV2& Context, float DeltaTime)
{
	if (PlayerId && (!Context.bInWorld || PlayerId != Context.PlayerGuid || BridgeEpoch != Context.BridgeEpoch))
	{
		OnBridgeLost();
	}
	PlayerId = Context.PlayerGuid;
	BridgeEpoch = Context.BridgeEpoch;
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	const UAcMagicDomain* Magic = Subsystem ? Subsystem->GetDomain<UAcMagicDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Host && Host->IsHosting() && Legacy && Context.bInWorld ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	if (!Appearance || !Magic || !Magic->GetModel())
	{
		if (BeneficialPage.Window || HarmfulPage.Window)
		{
			ReleasePages();
		}
		return;
	}
	if (WindowAppearance.Pin() != Appearance)
	{
		ReleasePages();
		WindowAppearance = Appearance;
	}
	if (!ActiveBeneficialPage.IsSet())
	{
		return;
	}
	const bool bBeneficial = *ActiveBeneficialPage;
	if (BuildPage(bBeneficial, *Appearance))
	{
		RefreshPage(bBeneficial, *Magic);
		HostPage(bBeneficial, *Host);
	}
}

bool UAcRetailEffectsDomain::BuildPage(bool bBeneficial, const IAcOriginalViewUiAppearance& Appearance)
{
	FAcRetailEffectsPage& Page = GetPage(bBeneficial);
	if (!Page.Window)
	{
		const uint32 Root = bBeneficial ? AcRetailEffects::BeneficialRoot : AcRetailEffects::HarmfulRoot;
		Page.Window = Appearance.CreateRetailWindow(AcRetailEffects::Layout, Root);
		if (!Page.Window)
		{
			return false;
		}
		Page.Window->SetVisible(Root, true);
	}
	if (!Page.Surface)
	{
		UWorld* World = Subsystem->GetWorld();
		if (!World)
		{
			return false;
		}
		Page.Surface = CreateWidget<UAcRetailWindowSurface>(World, UAcRetailWindowSurface::StaticClass());
		const TWeakObjectPtr<UAcRetailEffectsDomain> Weak(this);
		Page.Surface->OnButtonClicked = [Weak, bBeneficial](uint32 ElementId)
		{
			if (UAcRetailEffectsDomain* Domain = Weak.Get(); Domain && ElementId == AcRetailEffects::Close)
			{
				Domain->ClosePage(bBeneficial);
			}
		};
		Page.Surface->OnSlotPressed = [Weak, bBeneficial](uint32 ListId, int32 Index)
		{
			if (UAcRetailEffectsDomain* Domain = Weak.Get())
			{
				Domain->SelectRow(bBeneficial, ListId, Index);
			}
		};
	}
	Page.Surface->Bind(Page.Window);
	return true;
}

void UAcRetailEffectsDomain::HostPage(bool bBeneficial, UAcRetailUiDomain& Host)
{
	FAcRetailEffectsPage& Page = GetPage(bBeneficial);
	Page.Surface->Present();
	FAcRetailPanelPageActions Actions;
	Actions.bRemembersPage = bBeneficial;
	const TWeakObjectPtr<UAcRetailEffectsDomain> Weak(this);
	Actions.Close = [Weak, bBeneficial]()
	{
		if (UAcRetailEffectsDomain* Domain = Weak.Get())
		{
			Domain->ClosePage(bBeneficial);
		}
	};
	Actions.Reopen = [Weak, bBeneficial]()
	{
		if (UAcRetailEffectsDomain* Domain = Weak.Get())
		{
			Domain->ActiveBeneficialPage = bBeneficial;
			Domain->GetPage(bBeneficial).NextRefreshSeconds = 0.0;
		}
	};
	Host.HostPanelPage(*Page.Surface, Page.Window, MoveTemp(Actions));
}

void UAcRetailEffectsDomain::RefreshPage(bool bBeneficial, const UAcMagicDomain& Magic)
{
	FAcRetailEffectsPage& Page = GetPage(bBeneficial);
	const UAcMagicModel& Model = *Magic.GetModel();
	const TOptional<int64> Generation = Model.AreEffectsAvailable() ? TOptional<int64>(Model.GetGeneration()) : TOptional<int64>();
	const double Now = FPlatformTime::Seconds();
	const bool bDisplayDurations = Model.ShouldDisplayEffectDurations();
	if (Page.Generation == Generation && Page.bDisplayDurations == bDisplayDurations && Now < Page.NextRefreshSeconds)
	{
		return;
	}
	Page.Generation = Generation;
	Page.bDisplayDurations = bDisplayDurations;
	Page.NextRefreshSeconds = Now + 1.0;
	TArray<const FAcMagicEffectValue*> Effects;
	if (Generation)
	{
		for (const FAcMagicEffectValue& Effect : Model.GetEffectValues())
		{
			if (((Effect.Bitfield & 0x04) != 0) == bBeneficial)
			{
				Effects.Add(&Effect);
			}
		}
	}
	Algo::StableSort(Effects, [](const FAcMagicEffectValue* Left, const FAcMagicEffectValue* Right)
	{
		return Left->Name.Compare(Right->Name, ESearchCase::CaseSensitive) < 0;
	});
	const float Elapsed = Magic.GetEffectElapsedSeconds();
	const FAcMagicEffectValue* Selected = nullptr;
	TArray<FAcRetailListRow> Rows;
	Rows.Reserve(Effects.Num());
	Page.RowSpells.Reset(Effects.Num());
	for (const FAcMagicEffectValue* Effect : Effects)
	{
		FAcRetailListRow& Row = Rows.AddDefaulted_GetRef();
		Row.TemplateKey = AcRetailEffects::RowTemplate;
		const bool bSelected = Effect->SpellId == Page.SelectedSpell;
		Row.State = bSelected ? 6u : 1u;
		if (bSelected)
		{
			Selected = Effect;
		}
		FAcRetailListField& IconField = Row.Fields.AddDefaulted_GetRef();
		IconField.ElementId = AcRetailEffects::Icon;
		FAcOriginalViewItemSlot Slot;
		Slot.bHasItem = Effect->IconId > 0 && Effect->IconId <= MAX_uint32;
		Slot.Icon = static_cast<uint32>(Effect->IconId);
		Slot.bSpell = true;
		Slot.SpellPowerLevel = static_cast<uint32>(FMath::Max(Effect->ScarabLevel, 0));
		Slot.SpellBitfield = static_cast<uint32>(Effect->Bitfield);
		IconField.ItemIcon = Slot;
		FAcRetailListField& NameField = Row.Fields.AddDefaulted_GetRef();
		NameField.ElementId = AcRetailEffects::Name;
		NameField.Text = Effect->Name;
		FAcRetailListField& TimeField = Row.Fields.AddDefaulted_GetRef();
		TimeField.ElementId = AcRetailEffects::Countdown;
		TimeField.Text = bDisplayDurations ? FormatCountdown(*Effect, Elapsed) : FString();
		Page.RowSpells.Add(Effect->SpellId);
	}
	Page.Window->SetLayoutList(AcRetailEffects::List, AcRetailEffects::Layout, Rows, INDEX_NONE);
	if (!Selected)
	{
		Page.SelectedSpell = 0;
	}
	const FString Detail = Selected
		? Selected->Name + TEXT("\n\n") + Selected->Description
		: Page.Window->ResolveTableText(AcRetailEffects::GameStrings,
			Rows.IsEmpty() ? AcRetailEffects::NoSpells : AcRetailEffects::SelectSpell);
	Page.Window->SetWrappedText(AcRetailEffects::Details, Detail);
}

void UAcRetailEffectsDomain::SelectRow(bool bBeneficial, uint32 ListId, int32 Index)
{
	FAcRetailEffectsPage& Page = GetPage(bBeneficial);
	if (ListId == AcRetailEffects::List && Page.RowSpells.IsValidIndex(Index))
	{
		const int64 SpellId = Page.RowSpells[Index];
		Page.SelectedSpell = SpellId != Page.SelectedSpell ? SpellId : 0;
		Page.NextRefreshSeconds = 0.0;
	}
}
