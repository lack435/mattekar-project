#include "AcRetailIndicatorsDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterDomain.h"
#include "AcCharacterModel.h"
#include "AcCharacterSheetTypes.h"
#include "AcCore/AcUiDialog.h"
#include "AcFrameContext.h"
#include "AcIndicatorsRetailLayout.h"
#include "AcLegacyViewDomain.h"
#include "AcLinkStatusDomain.h"
#include "AcLinkStatusModel.h"
#include "AcMiniGameDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailDialogSurface.h"
#include "AcRetailEffectsDomain.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcUiInventoryModel.h"
#include "Blueprint/UserWidget.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"

namespace IndicatorsRetail = AcIndicatorsRetail;

void UAcRetailIndicatorsDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcRetailIndicatorsDomain::Deinitialize()
{
	Release();
	Surface = nullptr;
	LogoffQuestion = nullptr;
	LinkPageSurface = nullptr;
	VitaePageSurface = nullptr;
	Subsystem = nullptr;
}

void UAcRetailIndicatorsDomain::OnBridgeLost()
{
	Release();
}

void UAcRetailIndicatorsDomain::Release()
{
	ReleasePages();
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (Host && Surface && Host->IsHosted(*Surface))
	{
		Host->ReleaseWindow(*Surface);
	}
	if (Surface)
	{
		Surface->Bind(nullptr);
	}
	if (LogoffQuestion)
	{
		LogoffQuestion->HideDialog();
	}
	bLogoffAsked = false;
	Window.Reset();
	WindowAppearance.Reset();
	// A window built again starts as PostInit leaves it: the link good, not yet read.
	LinkState = ELinkState::Good;
	LastLinkReading.Reset();
	LinkFailingSince = 0.0;
}

void UAcRetailIndicatorsDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Legacy && Host && Host->IsHosting() && Ctx.bInWorld ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	if (!Appearance)
	{
		Release();
		return;
	}
	if (!Window || WindowAppearance.Pin() != Appearance)
	{
		Release();
		Window = Appearance->CreateRetailWindow(IndicatorsRetail::LayoutId, IndicatorsRetail::RootKey);
		WindowAppearance = Appearance;
		if (!Window)
		{
			return;
		}
		Window->SetVisible(IndicatorsRetail::RootKey, true);
	}
	if (UWorld* World = Subsystem->GetWorld())
	{
		EnsureSurface(*World);
	}
	if (!Surface)
	{
		return;
	}
	Surface->Bind(Window);
	SyncIndicators(FPlatformTime::Seconds());
	Surface->Present();
	if (!Host->IsHosted(*Surface))
	{
		Host->HostWindow(AcRetailUiWindow::Indicators, *Surface, Window);
	}
	SyncLogoffQuestion(*Host, *Appearance);
	SyncPage(*Host, *Appearance, FPlatformTime::Seconds());
}

UAcRetailWindowSurface* UAcRetailIndicatorsDomain::EnsureSurface(UWorld& World)
{
	if (Surface)
	{
		return Surface;
	}
	Surface = CreateWidget<UAcRetailWindowSurface>(&World, UAcRetailWindowSurface::StaticClass());
	if (!Surface)
	{
		return nullptr;
	}
	const TWeakObjectPtr<UAcRetailIndicatorsDomain> Weak(this);
	Surface->OnButtonClicked = [Weak](uint32 ElementId)
	{
		if (UAcRetailIndicatorsDomain* Domain = Weak.Get())
		{
			Domain->HandleButtonClicked(ElementId);
		}
	};
	return Surface;
}

void UAcRetailIndicatorsDomain::SyncIndicators(double Now)
{
	// gmUIElement_BurdenIndicator::Update: the load against the capacity (InqLoad), under one, under two or more; no load
	// known reads as the lightest. The Inventory's encumbrance is the same band.
	const UAcUiInventoryModel* Inventory = Subsystem ? Subsystem->GetInventoryModel() : nullptr;
	const int32 Encumbrance = Inventory && Inventory->IsValid() ? Inventory->GetEncumbranceState() : 0;
	Window->SetState(IndicatorsRetail::Burden, Encumbrance >= 2 ? IndicatorsRetail::OverloadedState
		: Encumbrance == 1 ? IndicatorsRetail::EncumberedState : IndicatorsRetail::UnencumberedState);

	// gmUIElement_VitaeIndicator::Update: lit while the registry holds a vitae penalty (a multiplier below 1).
	const UAcCharacterDomain* Character = Subsystem ? Subsystem->GetDomain<UAcCharacterDomain>() : nullptr;
	const UAcCharacterModel* CharacterModel = Character ? Character->GetModel() : nullptr;
	const bool bVitae = CharacterModel && CharacterModel->IsValid() && CharacterModel->GetVitae().bPresent;
	Window->SetState(IndicatorsRetail::Vitae, bVitae ? IndicatorsRetail::LitState : IndicatorsRetail::DarkState);
	Window->SetGhosted(IndicatorsRetail::Vitae, !bVitae);

	// gmUIElement_MiniGameIndicator: lit from BeginGame to EndGame.
	const UAcMiniGameDomain* MiniGame = Subsystem ? Subsystem->GetDomain<UAcMiniGameDomain>() : nullptr;
	Window->SetState(IndicatorsRetail::MiniGame,
		MiniGame && MiniGame->IsInGame() ? IndicatorsRetail::LitState : IndicatorsRetail::DarkState);
	Window->SetGhosted(IndicatorsRetail::MiniGame, !MiniGame || !MiniGame->IsInGame());

	const UAcRetailEffectsDomain* Effects = Subsystem ? Subsystem->GetDomain<UAcRetailEffectsDomain>() : nullptr;
	Window->SetGhosted(IndicatorsRetail::PositiveEffects, !Effects || !Effects->HasEffects(true));
	Window->SetGhosted(IndicatorsRetail::NegativeEffects, !Effects || !Effects->HasEffects(false));
	SyncLink(Now);
}

static uint8 ReadIndicatorLinkState(const UAcLinkStatusModel* Model, uint8 Shown)
{
	// UpdateLinkState: not connected, or no heartbeat for over 40 s, is lost; over 20 s failing; over 5 s late. With no
	// reading at all (no sample, or a stale one) the indicator keeps what it shows, which starts good (PostInit).
	if (!Model || !Model->IsValid())
	{
		return Shown;
	}
	if (!Model->IsConnected())
	{
		return 4;
	}
	const int32 AgeMs = Model->HasHeartbeat() ? Model->GetHeartbeatAgeMs() : 0;
	return AgeMs > IndicatorsRetail::LinkLostMs ? 4 : AgeMs > IndicatorsRetail::LinkFailingMs ? 3
		: AgeMs > IndicatorsRetail::LinkLateMs ? 2 : 1;
}

void UAcRetailIndicatorsDomain::SyncLink(double Now)
{
	// UseTime reads the link every four seconds; SetLinkState acts only on a change, and entering failing starts the
	// flashing there.
	if (!LastLinkReading || Now - *LastLinkReading > IndicatorsRetail::LinkEvaluationSeconds)
	{
		LastLinkReading = Now;
		const UAcLinkStatusDomain* Link = Subsystem ? Subsystem->GetDomain<UAcLinkStatusDomain>() : nullptr;
		const ELinkState Read = static_cast<ELinkState>(
			ReadIndicatorLinkState(Link ? Link->GetModel() : nullptr, static_cast<uint8>(LinkState)));
		if (Read != LinkState)
		{
			LinkState = Read;
			LinkFailingSince = Now;
		}
	}
	uint32 State = IndicatorsRetail::LinkGoodState;
	switch (LinkState)
	{
	case ELinkState::Late:
		State = IndicatorsRetail::LinkLateState;
		break;
	case ELinkState::Failing:
	{
		// Red on entering it, then yellow and red in turn every 0.75 s.
		const int64 Flips = FMath::FloorToInt64(FMath::Max(0.0, Now - LinkFailingSince) / IndicatorsRetail::LinkFlashSeconds);
		State = Flips % 2 == 0 ? IndicatorsRetail::LinkFailingState : IndicatorsRetail::LinkLateState;
		break;
	}
	case ELinkState::Lost:
		State = IndicatorsRetail::LinkLostState;
		break;
	default:
		break;
	}
	Window->SetState(IndicatorsRetail::LinkStatus, State);
}

void UAcRetailIndicatorsDomain::HandleButtonClicked(uint32 ElementId)
{
	// gmFloatyIndicatorsUI: the logoff button ends the character session, which asks first
	// (MakeLogoutConfirmationDialog); one question at a time.
	if (ElementId == IndicatorsRetail::LogoffButton)
	{
		RequestLogoffConfirmation();
	}
	else if (ElementId == IndicatorsRetail::PositiveEffects || ElementId == IndicatorsRetail::NegativeEffects)
	{
		if (UAcRetailEffectsDomain* Effects = Subsystem ? Subsystem->GetDomain<UAcRetailEffectsDomain>() : nullptr)
		{
			Effects->TogglePage(ElementId == IndicatorsRetail::PositiveEffects);
		}
	}
	else if (ElementId == IndicatorsRetail::MiniGame)
	{
		UAcMiniGameDomain* MiniGame = Subsystem ? Subsystem->GetDomain<UAcMiniGameDomain>() : nullptr;
		if (MiniGame)
		{
			MiniGame->ToggleGameCenter();
		}
	}
	else if (ElementId == IndicatorsRetail::Burden)
	{
		if (UAcCharacterDomain* Character = Subsystem ? Subsystem->GetDomain<UAcCharacterDomain>() : nullptr)
		{
			Character->ToggleCharacterSheetTab(static_cast<int32>(EAcCharacterSheetTab::Summary));
		}
	}
	else if (ElementId == IndicatorsRetail::LinkStatus)
	{
		TogglePage(EPage::Link);
	}
	else if (ElementId == IndicatorsRetail::Vitae)
	{
		const UAcCharacterDomain* Character = Subsystem ? Subsystem->GetDomain<UAcCharacterDomain>() : nullptr;
		if (Character && Character->GetModel() && Character->GetModel()->GetVitae().bPresent)
		{
			TogglePage(EPage::Vitae);
		}
	}
}

void UAcRetailIndicatorsDomain::RequestLogoffConfirmation()
{
	bLogoffAsked = true;
}

void UAcRetailIndicatorsDomain::SyncLogoffQuestion(UAcRetailUiDomain& Host,
	const IAcOriginalViewUiAppearance& Appearance)
{
	if (!LogoffQuestion && bLogoffAsked && Subsystem->GetWorld())
	{
		LogoffQuestion = CreateWidget<UAcRetailDialogSurface>(Subsystem->GetWorld(), UAcRetailDialogSurface::StaticClass());
		const TWeakObjectPtr<UAcRetailIndicatorsDomain> Weak(this);
		LogoffQuestion->OnClicked = [Weak](uint32 Button)
		{
			if (UAcRetailIndicatorsDomain* Domain = Weak.Get())
			{
				Domain->AnswerLogoffQuestion(Button);
			}
		};
	}
	if (LogoffQuestion)
	{
		const FString Text = bLogoffAsked ? Appearance.FormatRetailText(IndicatorsRetail::ClientStringTable,
			IndicatorsRetail::LogoffQuestionRow, {}) : FString();
		LogoffQuestion->Sync(&Host, &Appearance, bLogoffAsked, AcCore::UiConfirmationDialogRoot, Text);
	}
}

void UAcRetailIndicatorsDomain::AnswerLogoffQuestion(uint32 Button)
{
	if (Button != AcCore::UiDialogYes && Button != AcCore::UiDialogNo)
	{
		return;
	}
	bLogoffAsked = false;
	// Yes leaves the world for the character list, as Shift+Esc does on either backend; the game keeps running.
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (Button == AcCore::UiDialogYes && Input)
	{
		Input->RequestLogoff();
	}
}
