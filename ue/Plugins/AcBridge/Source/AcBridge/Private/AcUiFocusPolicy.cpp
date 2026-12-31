#include "AcUiFocusPolicy.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcGamepad.h"
#include "AcHudPanel.h"
#include "AcPreWorldScreen.h"
#include "AcRetailWindowSurface.h"
#include "AcSettingsWidget.h"
#include "AcShellGamepad.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiDropdown.h"
#include "Blueprint/UserWidget.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/NavigationConfig.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "MattekarSettingsSubsystem.h"
#include "Slate/SGameLayerManager.h"
#include "Slate/SObjectWidget.h"
#include "Widgets/SViewport.h"

bool AcUiFocusPolicy::ShouldReturnFocusToGame(const FFocusState& State)
{
	if (!State.bInWorld || State.bShellOpen)
	{
		return false;
	}
	if (State.bNoFocus)
	{
		return State.bFocusClearedInGame;
	}
	return State.bInGameViewport && !State.bOnViewport && !State.bTextEntry &&
		!State.bPanelKeepsKeyboard;
}

bool AcUiFocusPolicy::AllowsTabNavigation(const FFocusState& State)
{
	// Every in-game surface (HUD, windows, shell menus, pre-world) lives inside the game
	// viewport. Editor chrome around a PIE session does not, and keeps its Tab navigation.
	return !State.bInGameViewport;
}

EUINavigationAction AcUiFocusPolicy::ResolveNavigationAction(const FFocusState& State,
	const FKeyEvent& Event, EUINavigationAction EngineAction)
{
	// Space belongs to gameplay (jump) in-world; Enter stays Accept, and the pre-world
	// screens and editor chrome keep the engine's rules.
	if (Event.GetKey() == EKeys::SpaceBar && State.bInWorld && State.bInGameViewport)
	{
		return EUINavigationAction::Invalid;
	}
	return EngineAction;
}

bool AcUiFocusPolicy::IsTextEntryWidget(const SWidget& Widget)
{
	// Same rule as the input suppression's text-entry test: there is no public "is this a
	// text input" query, only Slate's editable-text type names.
	return Widget.GetTypeAsString().Contains(TEXT("EditableText"));
}

UAcHudPanel* AcUiFocusPolicy::FindOwningHudPanel(TSharedPtr<SWidget> Widget)
{
	static const FName ObjectWidgetType(TEXT("SObjectWidget"));
	for (; Widget.IsValid(); Widget = Widget->GetParentWidget())
	{
		if (Widget->GetType() == ObjectWidgetType)
		{
			if (UAcHudPanel* Panel = Cast<UAcHudPanel>(
				StaticCastSharedPtr<SObjectWidget>(Widget)->GetWidgetObject()))
			{
				return Panel;
			}
		}
	}
	return nullptr;
}

bool AcUiFocusPolicy::IsInsideShellWidget(TSharedPtr<SWidget> Widget)
{
	static const FName ObjectWidgetType(TEXT("SObjectWidget"));
	for (; Widget.IsValid(); Widget = Widget->GetParentWidget())
	{
		if (Widget->GetType() == ObjectWidgetType &&
			Cast<UAcSettingsWidget>(StaticCastSharedPtr<SObjectWidget>(Widget)->GetWidgetObject()))
		{
			return true;
		}
	}
	return false;
}

bool AcUiFocusPolicy::IsInsideBindingCapture(TSharedPtr<SWidget> Widget)
{
	static const FName ObjectWidgetType(TEXT("SObjectWidget"));
	for (; Widget.IsValid(); Widget = Widget->GetParentWidget())
	{
		if (Widget->GetType() != ObjectWidgetType)
		{
			continue;
		}
		const UUserWidget* Owner = StaticCastSharedPtr<SObjectWidget>(Widget)->GetWidgetObject();
		if (const UAcSettingsWidget* Settings = Cast<UAcSettingsWidget>(Owner))
		{
			return Settings->IsCapturingBinding();
		}
		if (const UAcRetailWindowSurface* Surface = Cast<UAcRetailWindowSurface>(Owner))
		{
			return Surface->IsCapturingBinding();
		}
	}
	return false;
}

namespace
{
	TArray<TWeakPtr<SWidget>>& KeyboardOwners()
	{
		static TArray<TWeakPtr<SWidget>> Owners;
		return Owners;
	}

	/** The owner's game viewport and its HUD layer host; every in-game widget is under one. */
	struct FGameViewportWidgets
	{
		TSharedPtr<SViewport> Viewport;
		TSharedPtr<IGameLayerManager> Layers;
	};

	FGameViewportWidgets GetGameViewportWidgets(const UMattekarSettingsSubsystem* Owner)
	{
		FGameViewportWidgets Widgets;
		const UGameInstance* GameInstance = Owner != nullptr ? Owner->GetGameInstance() : nullptr;
		const UGameViewportClient* ViewportClient = GameInstance != nullptr
			? GameInstance->GetGameViewportClient() : nullptr;
		if (ViewportClient != nullptr)
		{
			Widgets.Viewport = ViewportClient->GetGameViewportWidget();
			Widgets.Layers = ViewportClient->GetGameLayerManager();
		}
		return Widgets;
	}

	AcUiFocusPolicy::FFocusState CaptureFocus(const UMattekarSettingsSubsystem* Owner)
	{
		AcUiFocusPolicy::FFocusState State;
		if (Owner == nullptr || !FSlateApplication::IsInitialized())
		{
			return State;
		}
		const FGameViewportWidgets Game = GetGameViewportWidgets(Owner);
		const TSharedPtr<SViewport>& Viewport = Game.Viewport;
		const TSharedPtr<IGameLayerManager>& Layers = Game.Layers;
		if (!Viewport.IsValid())
		{
			return State;
		}
		State.bShellOpen = Owner->IsSystemMenuOpen();
		const UWorld* World = Owner->GetWorld();
		const UAcBridgeSubsystem* Bridge = World != nullptr
			? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		State.bInWorld = Bridge != nullptr && Bridge->WasLastFrameInWorld();
		FSlateApplication& Slate = FSlateApplication::Get();
		const TSharedPtr<SWidget> Focused = Slate.GetKeyboardFocusedWidget();
		if (!Focused.IsValid())
		{
			State.bNoFocus = true;
			return State;
		}
		State.bOnViewport = Focused.Get() == Viewport.Get();
		State.bInGameViewport = State.bOnViewport ||
			Slate.HasFocusedDescendants(Viewport.ToSharedRef()) ||
			(Layers.IsValid() && Slate.HasFocusedDescendants(Layers->AsWidget()));
		State.bTextEntry = AcUiFocusPolicy::IsTextEntryWidget(*Focused);
		if (State.bInGameViewport && !State.bOnViewport && !State.bTextEntry)
		{
			// Only a window's Confirmation claim keeps the keyboard, and only inside its scope:
			// a button pressed beside the prompt hands the next key back like any other.
			const UAcUiWindowManager* WindowManager = UAcUiWindowManager::Get(World);
			State.bPanelKeepsKeyboard = (WindowManager && WindowManager->IsInsideKeyboardClaimScope(Focused)) ||
				AcUiFocusPolicy::IsInsideKeyboardOwner(Slate, *Focused);
		}
		return State;
	}

	/**
	 * Returns keyboard focus to the game viewport before a key routes. Slate reads the
	 * focus path after its preprocessors, so the same key then reaches Enhanced Input.
	 * Never consumes the key.
	 */
	class FAcFocusReturnPreprocessor final : public IInputProcessor
	{
	public:
		explicit FAcFocusReturnPreprocessor(UMattekarSettingsSubsystem* InOwner)
			: Owner(InOwner)
		{
		}

		virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}

		/**
		 * Called on every focus change, so a later "nothing is focused" can tell focus
		 * cleared from the game apart from focus cleared from editor chrome.
		 */
		void NoteFocusChanging(const FWeakWidgetPath& OldPath, const TSharedPtr<SWidget>& NewWidget)
		{
			if (NewWidget.IsValid())
			{
				bFocusClearedInGame = false;
				return;
			}
			const FGameViewportWidgets Game = GetGameViewportWidgets(Owner.Get());
			bFocusClearedInGame =
				(Game.Viewport.IsValid() && OldPath.ContainsWidget(Game.Viewport.Get())) ||
				(Game.Layers.IsValid() && OldPath.ContainsWidget(&Game.Layers->AsWidget().Get()));
		}

		virtual bool HandleKeyDownEvent(FSlateApplication& Slate, const FKeyEvent& Event) override
		{
			AcUiFocusPolicy::FFocusState State = CaptureFocus(Owner.Get());
			State.bFocusClearedInGame = bFocusClearedInGame;
			// A pad steps through a window's open list, which taking the focus would shut (#9506).
			const bool bSteppingList = Event.GetKey().IsGamepadKey() && AcGamepad::IsEnabled() && UAcUiDropdown::IsAnyListOpen();
			if (!bSteppingList && AcUiFocusPolicy::ShouldReturnFocusToGame(State))
			{
				Slate.SetAllUserFocusToGameViewport(EFocusCause::SetDirectly);
			}
			return false;
		}

		virtual const TCHAR* GetDebugName() const override { return TEXT("MattekarUiFocusReturn"); }

	private:
		TWeakObjectPtr<UMattekarSettingsSubsystem> Owner;
		bool bFocusClearedInGame = false;
	};

	/**
	 * Slate has one navigation config per process, while each game instance (several in
	 * multi-client PIE) owns its own viewport. The config is therefore shared: it is
	 * installed with the first registered owner, consults every registered owner, and is
	 * removed with the last.
	 */
	TArray<TWeakObjectPtr<UMattekarSettingsSubsystem>>& RegisteredOwners()
	{
		static TArray<TWeakObjectPtr<UMattekarSettingsSubsystem>> Owners;
		return Owners;
	}

	struct FSharedNavigation
	{
		TSharedPtr<FNavigationConfig> Previous;
		TSharedPtr<FNavigationConfig> Installed;
	};

	FSharedNavigation& SharedNavigation()
	{
		static FSharedNavigation Navigation;
		return Navigation;
	}

	/**
	 * The previous config's rules, minus Tab navigation inside any game viewport and Space as
	 * Accept in-world inside one.
	 */
	class FAcUiNavigationConfig final : public FNavigationConfig
	{
	public:
		explicit FAcUiNavigationConfig(const FNavigationConfig& Previous)
		{
			bTabNavigation = Previous.bTabNavigation;
			bKeyNavigation = Previous.bKeyNavigation;
			bAnalogNavigation = Previous.bAnalogNavigation;
			bIgnoreModifiersForNavigationActions = Previous.bIgnoreModifiersForNavigationActions;
			AnalogNavigationHorizontalThreshold = Previous.AnalogNavigationHorizontalThreshold;
			AnalogNavigationVerticalThreshold = Previous.AnalogNavigationVerticalThreshold;
			AnalogHorizontalKey = Previous.AnalogHorizontalKey;
			AnalogVerticalKey = Previous.AnalogVerticalKey;
			KeyEventRules = Previous.KeyEventRules;
			KeyActionRules = Previous.KeyActionRules;
		}

		virtual EUINavigation GetNavigationDirectionFromKey(const FKeyEvent& Event) const override
		{
			if (Event.GetKey() == EKeys::Tab)
			{
				for (const TWeakObjectPtr<UMattekarSettingsSubsystem>& Owner : RegisteredOwners())
				{
					if (!AcUiFocusPolicy::AllowsTabNavigation(CaptureFocus(Owner.Get())))
					{
						return EUINavigation::Invalid;
					}
				}
			}
			return FNavigationConfig::GetNavigationDirectionFromKey(Event);
		}

		virtual EUINavigationAction GetNavigationActionFromKey(const FKeyEvent& Event) const override
		{
			const EUINavigationAction EngineAction = FNavigationConfig::GetNavigationActionFromKey(Event);
			if (Event.GetKey() == EKeys::SpaceBar)
			{
				for (const TWeakObjectPtr<UMattekarSettingsSubsystem>& Owner : RegisteredOwners())
				{
					const EUINavigationAction Action = AcUiFocusPolicy::ResolveNavigationAction(
						CaptureFocus(Owner.Get()), Event, EngineAction);
					if (Action != EngineAction)
					{
						return Action;
					}
				}
			}
			return EngineAction;
		}
	};
}

bool AcUiFocusPolicy::IsFocusInGameOrNowhere(const UMattekarSettingsSubsystem& Owner)
{
	const FFocusState State = CaptureFocus(&Owner);
	return State.bInGameViewport || State.bNoFocus;
}

bool AcUiFocusPolicy::IsFocusInGame(const UMattekarSettingsSubsystem& Owner)
{
	return CaptureFocus(&Owner).bInGameViewport;
}

/**
 * The nearest surface the panel registry names -- a HUD panel, the System Menu, or a
 * pre-world screen -- that contains the widget.
 */
static const UUserWidget* FindOwningUiSurface(TSharedPtr<SWidget> Widget)
{
	static const FName ObjectWidgetType(TEXT("SObjectWidget"));
	for (; Widget.IsValid(); Widget = Widget->GetParentWidget())
	{
		if (Widget->GetType() == ObjectWidgetType)
		{
			const UUserWidget* Surface =
				StaticCastSharedPtr<SObjectWidget>(Widget)->GetWidgetObject();
			if (!AcUiPanels::IdForSurface(Surface).IsNone())
			{
				return Surface;
			}
		}
	}
	return nullptr;
}

FAcUiFocusReport AcUiFocusPolicy::DescribeKeyboardFocus(const UMattekarSettingsSubsystem& Owner)
{
	FAcUiFocusReport Report;
	const UWorld* World = Owner.GetWorld();
	const UAcBridgeSubsystem* Bridge = World != nullptr
		? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (const UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr)
	{
		Report.bApplicationInactive = Input->IsApplicationInactive();
		Report.bGameplaySuppressed = Input->IsGameplayInputSuppressed();
	}
	if (!FSlateApplication::IsInitialized())
	{
		return Report;
	}
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	if (!Focused.IsValid())
	{
		return Report;
	}
	const FFocusState State = CaptureFocus(&Owner);
	if (!State.bInGameViewport)
	{
		Report.Kind = EAcUiFocusKind::OutsideGame;
		return Report;
	}
	if (State.bOnViewport)
	{
		Report.Kind = EAcUiFocusKind::GameViewport;
		return Report;
	}
	const UUserWidget* Surface = FindOwningUiSurface(Focused);
	Report.PanelId = AcUiPanels::IdForSurface(Surface);
	if (State.bTextEntry)
	{
		Report.Kind = EAcUiFocusKind::TextEntry;
	}
	else if (Cast<UAcSettingsWidget>(Surface) || Cast<UAcPreWorldScreen>(Surface))
	{
		Report.Kind = EAcUiFocusKind::Shell;
	}
	else
	{
		Report.Kind = EAcUiFocusKind::Panel;
	}
	return Report;
}

class FAcUiFocusGuard
{
public:
	explicit FAcUiFocusGuard(UMattekarSettingsSubsystem& InOwner)
		: Owner(&InOwner)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		Preprocessor = MakeShared<FAcFocusReturnPreprocessor>(&InOwner);
		Slate.RegisterInputPreProcessor(Preprocessor, 0);
		// Before the System Menu's keys, so Start reaches an open on-screen keyboard; the game's own go in between later.
		ShellGamepad = MakeShared<FAcShellGamepad>(&InOwner);
		Slate.RegisterInputPreProcessor(ShellGamepad, 1);
		FocusChangingHandle = Slate.OnFocusChanging().AddLambda(
			[WeakPreprocessor = TWeakPtr<FAcFocusReturnPreprocessor>(Preprocessor),
				WeakGamepad = TWeakPtr<FAcShellGamepad>(ShellGamepad)](
				const FFocusEvent& Event, const FWeakWidgetPath& OldPath, const TSharedPtr<SWidget>&,
				const FWidgetPath&, const TSharedPtr<SWidget>& NewWidget)
			{
				if (const TSharedPtr<FAcFocusReturnPreprocessor> Pinned = WeakPreprocessor.Pin())
				{
					Pinned->NoteFocusChanging(OldPath, NewWidget);
				}
				if (const TSharedPtr<FAcShellGamepad> Pinned = WeakGamepad.Pin())
				{
					Pinned->NoteFocusChanging(Event.GetCause());
				}
			});
		RegisteredOwners().Add(Owner);
		FSharedNavigation& Navigation = SharedNavigation();
		if (!Navigation.Installed.IsValid())
		{
			Navigation.Previous = Slate.GetNavigationConfig();
			Navigation.Installed = MakeShared<FAcUiNavigationConfig>(*Navigation.Previous);
			Slate.SetNavigationConfig(Navigation.Installed.ToSharedRef());
		}
	}

	~FAcUiFocusGuard()
	{
		RegisteredOwners().RemoveAll([this](const TWeakObjectPtr<UMattekarSettingsSubsystem>& Entry)
		{
			return !Entry.IsValid() || Entry == Owner;
		});
		if (!FSlateApplication::IsInitialized())
		{
			return;
		}
		FSlateApplication& Slate = FSlateApplication::Get();
		Slate.OnFocusChanging().Remove(FocusChangingHandle);
		Slate.UnregisterInputPreProcessor(Preprocessor);
		Slate.UnregisterInputPreProcessor(ShellGamepad);
		FSharedNavigation& Navigation = SharedNavigation();
		if (RegisteredOwners().IsEmpty() && Navigation.Installed.IsValid())
		{
			// Restore only our own install; never clobber a config someone set after us.
			if (&Slate.GetNavigationConfig().Get() == Navigation.Installed.Get())
			{
				Slate.SetNavigationConfig(Navigation.Previous.ToSharedRef());
			}
			Navigation = FSharedNavigation();
		}
	}

private:
	TWeakObjectPtr<UMattekarSettingsSubsystem> Owner;
	TSharedPtr<FAcFocusReturnPreprocessor> Preprocessor;
	TSharedPtr<FAcShellGamepad> ShellGamepad;
	FDelegateHandle FocusChangingHandle;
};

void AcUiFocusPolicy::RegisterKeyboardOwner(const TSharedRef<SWidget>& Surface)
{
	UnregisterKeyboardOwner(Surface);
	KeyboardOwners().Add(Surface);
}

void AcUiFocusPolicy::UnregisterKeyboardOwner(const TSharedRef<SWidget>& Surface)
{
	KeyboardOwners().RemoveAll([&Surface](const TWeakPtr<SWidget>& Entry)
	{
		const TSharedPtr<SWidget> Pinned = Entry.Pin();
		return !Pinned.IsValid() || Pinned == Surface;
	});
}

bool AcUiFocusPolicy::IsInsideKeyboardOwner(FSlateApplication& Slate, const SWidget& Focused)
{
	for (const TWeakPtr<SWidget>& Entry : KeyboardOwners())
	{
		if (const TSharedPtr<SWidget> Surface = Entry.Pin())
		{
			if (Surface.Get() == &Focused || Slate.HasFocusedDescendants(Surface.ToSharedRef()))
			{
				return true;
			}
		}
	}
	return false;
}

TSharedPtr<FAcUiFocusGuard> AcUiFocusPolicy::Install(UMattekarSettingsSubsystem& Owner)
{
	if (!FSlateApplication::IsInitialized())
	{
		return nullptr;
	}
	return MakeShared<FAcUiFocusGuard>(Owner);
}
