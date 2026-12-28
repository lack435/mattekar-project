#include "AcGamepadSpellsDomain.h"

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcGamepad.h"
#include "AcHudPanel.h"
#include "AcHudVisibility.h"
#include "AcShellGamepad.h"
#include "AcSpellDragOperation.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "MattekarPlayerSettings.h"
#include "SAcGamepadWheel.h"

#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/App.h"

#define LOCTEXT_NAMESPACE "MattekarGamepadSpells"

void UAcGamepadSpellsDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	ActionBar = Owner.GetDomain<UAcActionBarDomain>();
}

void UAcGamepadSpellsDomain::Deinitialize()
{
	Close();
	ActionBar = nullptr;
	Subsystem = nullptr;
}

void UAcGamepadSpellsDomain::OnBridgeLost()
{
	Close();
}

void UAcGamepadSpellsDomain::TickDomain(const FAcFrameContextV2& Ctx, float)
{
	UAcBridgeInput* const Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (Input)
	{
		Input->TellGamepadMagic();
	}
	if (!Input || !ActionBar || !AcGamepad::IsEnabled() || !Ctx.bInWorld)
	{
		Close();
		return;
	}
	FAcGamepadWheel& Wheel = Input->GetGamepadTabWheel();
	FAcGamepadSpellWalk& Walk = Input->GetGamepadSpellWalk();
	FAcGamepadSpellPlacer& Placer = Input->GetGamepadSpellPlacer();
	const bool bPadInUse = Input->GetLastInputDevice() == EAcInputDevice::Gamepad && !Input->IsWholePadWheelOpen();
	const UAcUiWindowManager* const Windows = UAcUiWindowManager::Get(Subsystem->GetWorld());
	if (Placer.IsOn() && (!bPadInUse || !CanPlace() || !Input->GetGamepadFocus().IsOn() || Input->GetGamepadFocus().GetQuestion() ||
		!Windows || !Windows->GetStack().ContainsByPredicate([this](const UAcHudPanel* Each) { return Each == Asker.Get(); })))
	{
		Placer.Stop();
		Wheel.Close();
	}
	const bool bLeads = bPadInUse && Input->CanUseGamepadSpells();
	StartWithSpell(bLeads);
	if (!bLeads)
	{
		Walk.LetGo();
		if (!Placer.IsOn())
		{
			Wheel.Close();
			Wheel.TakeTap();
		}
		ActionBar->ForgetSpellForGamepad();
	}
	const float DeltaSeconds = static_cast<float>(FApp::GetDeltaTime());
	Input->TickGamepadCast(DeltaSeconds);
	Input->TickGamepadSides(DeltaSeconds);
	Follow();
	const FAcUiActionBarState* const Bar = ActionBar->GetActionBarState();
	Wheel.Tick(Bar ? Bar->Tabs.Num() : 0, Input->GetStickDeadZone(), DeltaSeconds);
	const bool bOpen = Wheel.IsOpen();
	if (bOpen && !bWasOpen)
	{
		Walk.LetGo();
	}
	bWasOpen = bOpen;
	// Each starts from what the one before left on the bar.
	if (ActionBar->SettleSpellForGamepad())
	{
		if (const int32 Chosen = Wheel.TakeChosen(); Chosen != INDEX_NONE)
		{
			if (Placer.IsOn())
			{
				if (ActionBar->OpenTabForGamepad(Chosen))
				{
					Placer.AwaitTab(Chosen);
				}
				else
				{
					Placer.NoteRefused();
				}
			}
			else
			{
				ActionBar->ChooseTabForGamepad(Chosen);
			}
		}
		else if (Wheel.TakeTap())
		{
			if (Placer.IsOn())
			{
				Placer.StepTabBack();
			}
			else if (TabBefore != INDEX_NONE)
			{
				ActionBar->ChooseTabForGamepad(TabBefore);
			}
			else
			{
				// None used before this one yet: a tap still does something.
				ActionBar->ChooseNextTabForGamepad();
			}
		}
		else if (const TOptional<FAcGamepadSpellWalk::FStep> Step = Walk.TakeStep(DeltaSeconds))
		{
			ActionBar->StepSpellForGamepad(Step->bNext, Step->bPressed);
		}
	}
	TickPlacer(*Input, DeltaSeconds);
	if (bOpen)
	{
		Show(*Input);
	}
	if (Overlay && !Overlay->Fade(bOpen, UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion(), DeltaSeconds))
	{
		Hide();
	}
}

void UAcGamepadSpellsDomain::StartWithSpell(bool bLeads)
{
	if (!bLeads)
	{
		bStarted = false;
		return;
	}
	if (const int32 Tab = bStarted ? INDEX_NONE : ActionBar->FindSpellInUse().Tab; Tab != INDEX_NONE)
	{
		bStarted = true;
		ActionBar->ChooseTabForGamepad(Tab);
	}
}

bool UAcGamepadSpellsDomain::CanPlace() const
{
	const FAcUiActionBarState* const Bar = ActionBar ? ActionBar->GetActionBarState() : nullptr;
	return Bar && Bar->bValid && Bar->bSpellsValid && ActionBar->GetTabInUse() != INDEX_NONE && ActionBar->IsActionBarPresent();
}

void UAcGamepadSpellsDomain::StartPlacing(const UAcHudPanel& NewAsker, int64 SpellId, const FString& Name,
	TFunction<void(int32)> NewOnPut)
{
	StartBrowsing(NewAsker);
	OnPut = MoveTemp(NewOnPut);
	Subsystem->GetInputSource()->GetGamepadSpellPlacer().Start(SpellId, Name);
}

void UAcGamepadSpellsDomain::StartBrowsing(const UAcHudPanel& NewAsker)
{
	Asker = &NewAsker;
	OnPut = nullptr;
	ActionBar->SetShownForPlacing(true);
	const FAcUiActionBarState* const Bar = ActionBar->GetActionBarState();
	const int32 Tab = ActionBar->GetTabInUse();
	const int32 Selected = Bar && Tab != INDEX_NONE ? Bar->Tabs[Tab].Spells.IndexOfByPredicate(
		[&Shown = Bar->Tabs[Tab]](const FAcUiActionBarSpell& Each) { return Each.SpellId == Shown.SelectedSpellId; }) : 0;
	Subsystem->GetInputSource()->GetGamepadSpellPlacer().Browse(FMath::Max(Selected, 0));
}

void UAcGamepadSpellsDomain::TickPlacer(UAcBridgeInput& Input, float DeltaSeconds)
{
	using EOrder = FAcGamepadSpellPlacer::EOrder;
	FAcGamepadSpellPlacer& Placer = Input.GetGamepadSpellPlacer();
	const FAcUiActionBarState* const Bar = Placer.IsOn() ? ActionBar->GetActionBarState() : nullptr;
	const int32 Tab = Bar ? ActionBar->GetTabInUse() : INDEX_NONE;
	const auto Take = [this](const FAcGamepadSpellPlacer::FHeld& Held)
	{
		if (!Drag)
		{
			Drag = NewObject<UAcSpellDragOperation>(this);
		}
		Drag->SpellId = Held.SpellId;
		Drag->Name = Held.Name;
		Drag->Source = Held.FromTab == INDEX_NONE ? EAcSpellDragSource::Spellbook : EAcSpellDragSource::ActionBar;
		Drag->SourceTab = Held.FromTab;
		Drag->SourceIndex = Held.FromPlace;
	};
	if (Tab != INDEX_NONE)
	{
		UAcActionBarWidget* const Window = ActionBar->GetLastUsedSpellBarWindow();
		FAcGamepadSpellPlacer::FBar Now;
		Now.Tab = Tab;
		Now.TabCount = Bar->Tabs.Num();
		for (const FAcUiActionBarSpell& Spell : Bar->Tabs[Tab].Spells)
		{
			Now.Spells.Add(Spell.SpellId);
		}
		Now.Order = Window->ReadPlaces();
		Now.bWaits = ActionBar->AwaitsSpellBar();
		if (const TOptional<FAcGamepadSpellPlacer::FOrder> Order = Placer.Tick(Now, DeltaSeconds))
		{
			bool bDone = false;
			if (Order->Kind == EOrder::OpenTab)
			{
				bDone = ActionBar->OpenTabForGamepad(Order->Tab);
			}
			else if (Order->Kind == EOrder::TakeOff)
			{
				bDone = Window->RequestRemoveSpell(Order->Spell.SpellId);
			}
			else
			{
				Take(Order->Spell);
				const EAcUiItemSlotDrop Verdict = ActionBar->PutSpellForGamepad(*Drag, Order->Place);
				bDone = Verdict == EAcUiItemSlotDrop::Accept;
				if (Verdict != EAcUiItemSlotDrop::Reject && Order->Spell.FromTab == INDEX_NONE && OnPut && Asker.IsValid())
				{
					// Where it goes, or already was.
					OnPut(Order->Tab);
				}
				// The bar stays a moment, to show the spell where it was put.
				LingerSeconds = bDone ? 1.5f : 0.0f;
			}
			if (!bDone)
			{
				Placer.NoteRefused();
			}
		}
	}
	if (!Placer.IsOn())
	{
		ShowPlaceIn(nullptr, nullptr, INDEX_NONE);
		LingerSeconds -= DeltaSeconds;
		ActionBar->SetShownForPlacing(LingerSeconds > 0.0f);
		return;
	}
	if (const FAcGamepadSpellPlacer::FHeld* const Held = Placer.GetHeld())
	{
		Take(*Held);
	}
	ShowPlaceIn(ActionBar->GetLastUsedSpellBarWindow(), Placer.GetHeld() ? Drag.Get() : nullptr, Placer.GetPlace());
}

void UAcGamepadSpellsDomain::ShowPlaceIn(UAcActionBarWidget* Window, const UAcSpellDragOperation* NewDrag, int32 Place)
{
	if (UAcActionBarWidget* const Before = PlaceShownIn.Get(); Before && Before != Window)
	{
		Before->ShowPlace(nullptr, INDEX_NONE);
	}
	PlaceShownIn = Window;
	if (Window)
	{
		Window->ShowPlace(NewDrag, Place);
	}
}

void UAcGamepadSpellsDomain::DescribePlacing(TOptional<FBox2D>& OutMark, const void*& OutMarkOn,
	TArray<FAcGamepadHint>& OutHints) const
{
	const FAcGamepadSpellPlacer& Placer = Subsystem->GetInputSource()->GetGamepadSpellPlacer();
	const FAcUiActionBarState* const Bar = ActionBar->GetActionBarState();
	const UAcActionBarWidget* const Window = ActionBar->GetLastUsedSpellBarWindow();
	const int32 Tab = ActionBar->GetTabInUse();
	if (!Bar || !Window || Tab == INDEX_NONE)
	{
		return;
	}
	const int32 Place = Placer.GetPlace();
	OutMark = Window->FindPlaceRect(Place);
	OutMarkOn = Window->GetSpellSlot(Place);
	const auto FindName = [Bar](int64 SpellId)
	{
		for (const FAcUiActionBarTab& Each : Bar->Tabs)
		{
			if (const FAcUiActionBarSpell* const Spell = Each.Spells.FindByPredicate(
				[SpellId](const FAcUiActionBarSpell& Candidate) { return Candidate.SpellId == SpellId; }))
			{
				return FText::FromString(Spell->Name);
			}
		}
		return FText::GetEmpty();
	};
	const TArray<FAcUiActionBarSpell>& Spells = Bar->Tabs[Tab].Spells;
	const FAcGamepadSpellPlacer::FHeld* const Held = Placer.GetHeld();
	const bool bOnSpell = Spells.IsValidIndex(Place);
	OutHints.Add({EKeys::Gamepad_DPad_Left, Held ? (Held->Name.IsEmpty() ? FindName(Held->SpellId) : FText::FromString(Held->Name))
		: bOnSpell ? FText::FromString(Spells[Place].Name) : LOCTEXT("NoSpells", "No Spells Here"), EKeys::Gamepad_DPad_Right});
	const FText TabNumber = FText::AsNumber(Tab + 1);
	// One already on this tab moves: counted once, and it leaves its own place.
	const int32 Own = Held ? Spells.IndexOfByPredicate([Held](const FAcUiActionBarSpell& Each) { return Each.SpellId == Held->SpellId; })
		: INDEX_NONE;
	const int32 Count = Spells.Num() + (Held && Own == INDEX_NONE ? 1 : 0);
	const int32 Number = FMath::Max(Place, 0) + (Own != INDEX_NONE && Own < Place ? 0 : 1);
	OutHints.Add({EKeys::Gamepad_DPad_Up, Count == 0 ? FText::Format(LOCTEXT("Tab", "Tab {0}"), TabNumber)
		: FText::Format(LOCTEXT("TabPlace", "Tab {0}, {1} of {2}"), TabNumber, FText::AsNumber(Number),
			FText::AsNumber(Count)), EKeys::Gamepad_DPad_Down});
	if (Held)
	{
		OutHints.Add({EKeys::Gamepad_FaceButton_Bottom, LOCTEXT("PutHere", "Put Here")});
		OutHints.Add({EKeys::Gamepad_FaceButton_Right, LOCTEXT("Cancel", "Cancel")});
		return;
	}
	if (bOnSpell)
	{
		OutHints.Add({EKeys::Gamepad_FaceButton_Bottom, LOCTEXT("PickUp", "Pick Up")});
		OutHints.Add({EKeys::Gamepad_FaceButton_Top, LOCTEXT("TakeOff", "Take Off")});
	}
	OutHints.Add({EKeys::Gamepad_FaceButton_Right, LOCTEXT("Back", "Back")});
}

void UAcGamepadSpellsDomain::Follow()
{
	const UAcActionBarDomain::FSpellInUse Now = ActionBar->FindSpellInUse();
	if (Now.Tab == INDEX_NONE)
	{
		return;
	}
	const int64 Spell = Now.Spell && !Now.bEndowment ? Now.Spell->SpellId : 0;
	const bool bOtherTab = Now.Tab != TabInUse;
	if (bOtherTab)
	{
		TabBefore = TabInUse;
		TabInUse = Now.Tab;
	}
	if (bOtherTab || Spell != SpellInView)
	{
		SpellInView = Spell;
		UAcActionBarWidget* const Window = ActionBar->GetLastUsedSpellBarWindow();
		if (Window && Subsystem->GetInputSource()->GetLastInputDevice() == EAcInputDevice::Gamepad)
		{
			// Another tab opens at its first spell.
			Window->ScrollSelectionIntoView();
		}
	}
}

void UAcGamepadSpellsDomain::Show(const UAcBridgeInput& Input)
{
	UWorld* const World = Subsystem->GetWorld();
	UGameViewportClient* const Viewport = World ? World->GetGameViewport() : nullptr;
	const FAcUiActionBarState* const Bar = ActionBar->GetActionBarState();
	const UAcActionBarWidget* const Window = ActionBar->GetLastUsedSpellBarWindow();
	if (!Viewport || !Bar || !Window)
	{
		return;
	}
	if (!Overlay || OverlayViewport.Get() != Viewport)
	{
		Hide();
		Overlay = SNew(SAcGamepadWheel)
			.Title(LOCTEXT("SpellTabs", "Spell Tabs"))
			.LetGo(LOCTEXT("LetGo", "Let Go to Open"))
			.OverPlay(true);
		OverlayViewport = Viewport;
		Viewport->AddViewportWidgetContent(Overlay.ToSharedRef(), AcUiZBands::GamepadWheel);
	}
	Icons.Reset();
	TArray<SAcGamepadWheel::FPlace> Places;
	for (int32 Tab = 0; Tab < Bar->Tabs.Num(); ++Tab)
	{
		SAcGamepadWheel::FPlace& Place = Places.AddDefaulted_GetRef();
		const TArray<int64> Spells = Window->ReadSpells(*Bar, Tab);
		Place.Label = FText::AsNumber(Tab + 1);
		Place.Name = FText::Format(LOCTEXT("Tab", "Tab {0}"), Place.Label);
		Place.State = Spells.IsEmpty() ? LOCTEXT("Empty", "Empty")
			: FText::Format(LOCTEXT("Count", "{0} {0}|plural(one=Spell,other=Spells)"), Spells.Num());
		Place.bEnabled = true;
		Place.bFaint = Spells.IsEmpty();
		Place.bOpen = Tab == TabInUse;
		for (int32 Index = 0; Index < FMath::Min(Spells.Num(), SAcGamepadWheel::MaxPictures); ++Index)
		{
			const FAcUiActionBarSpell* const Spell = Bar->Tabs[Tab].Spells.FindByPredicate(
				[Id = Spells[Index]](const FAcUiActionBarSpell& Each) { return Each.SpellId == Id; });
			UTexture2D* const Icon = Spell ? ActionBar->ResolveSpellIcon(static_cast<uint32>(Spell->IconId)) : nullptr;
			if (Icon)
			{
				Icons.Add(Icon);
				Place.Pictures.AddDefaulted_GetRef().SetResourceObject(Icon);
			}
		}
	}
	Overlay->Show(MoveTemp(Places), Input.GetGamepadTabWheel().GetMarked(), Input.GetGamepadTabWheel().GetHeldKey());
	Overlay->SetRenderOpacity(AcHudVisibility::IsCleanFeedActive(World) ? 0.0f : 1.0f);
}

void UAcGamepadSpellsDomain::Hide()
{
	if (Overlay)
	{
		if (UGameViewportClient* const Viewport = OverlayViewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(Overlay.ToSharedRef());
		}
	}
	Overlay.Reset();
	OverlayViewport.Reset();
	Icons.Reset();
}

void UAcGamepadSpellsDomain::Close()
{
	if (UAcBridgeInput* const Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		FAcGamepadWheel& Wheel = Input->GetGamepadTabWheel();
		Wheel.Close();
		Wheel.TakeTap();
		Wheel.TakeChosen();
		Input->GetGamepadSpellWalk().LetGo();
		Input->GetGamepadSpellPlacer().Stop();
	}
	if (ActionBar)
	{
		ShowPlaceIn(nullptr, nullptr, INDEX_NONE);
		ActionBar->SetShownForPlacing(false);
	}
	LingerSeconds = 0.0f;
	Asker.Reset();
	OnPut = nullptr;
	bWasOpen = bStarted = false;
	TabInUse = TabBefore = INDEX_NONE;
	SpellInView = 0;
	Hide();
}

#undef LOCTEXT_NAMESPACE
