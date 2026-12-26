// UAcMagicWidget for a gamepad that steps through it (#9506, AcGamepadWindow.h).

#include "AcMagicWidget.h"

#include "AcGamepadSpellsDomain.h"
#include "AcGamepadWindow.h"
#include "AcLayoutProfileStore.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcNativePlayerState.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/ScrollBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"

#define LOCTEXT_NAMESPACE "MattekarMagic"

static const FName GAcSpellExamine(TEXT("Examine"));
static const FName GAcSpellCast(TEXT("Cast"));
static const FName GAcSpellForget(TEXT("Forget"));

void UAcMagicWidget::DescribeForGamepad(FAcGamepadWindow& Out)
{
	const UWidget* const Lists[] = {SpellRows, EffectRows, ComponentRows};
	const UWidget* const Controls[] = {SpellControls, EffectFilterStrip, ComponentFilterStrip};
	if (!Domain || !Model || !Lists[ActiveTab] || !Controls[ActiveTab])
	{
		return;
	}
	Out.Panes = {{Controls[ActiveTab]->GetCachedWidget(), ActiveTab}, {Lists[ActiveTab]->GetCachedWidget(), ActiveTab}};
	Out.StartPane = 1;
	if (UAcGamepadSpellsDomain* Spells = ActiveTab == 0 && Domain->UsesNativeCasting() ? Domain->GetGamepadSpells() : nullptr;
		Spells && Spells->CanPlace())
	{
		// The spell bar itself is the window's next part.
		Out.Panes.AddDefaulted_GetRef().Enter = [this, Spells]() { Spells->StartBrowsing(*this); };
	}
	Out.RowPress = [this](const UAcUiListRow& Row)
	{
		return ActiveTab == 0 ? DescribeSpellPress(Row) : ActiveTab == 1 ? DescribeEffectPress(Row) : DescribeComponentPress(Row);
	};
}

FAcGamepadWindow::FItemPress UAcMagicWidget::DescribeSpellPress(const UAcUiListRow& Row)
{
	const int64 SpellId = Row.GetPayload().Id;
	const FAcMagicSpellValue* Spell = Model->FindSpell(SpellId);
	FAcGamepadWindow::FItemPress Press;
	Press.Label = LOCTEXT("GamepadExamine", "Examine");
	Press.Act = []() {};
	if (!Spell || !Spell->bLearned)
	{
		return Press;
	}
	if (UAcGamepadSpellsDomain* Spells = Domain->GetGamepadSpells(); Spells && Domain->UsesNativeCasting() && Spells->CanPlace())
	{
		Press.Label = LOCTEXT("GamepadPlace", "Put on Spell Bar");
		Press.Act = [this, Spells, SpellId, Name = Spell->Name]()
		{
			Spells->StartPlacing(*this, SpellId, Name, [this, Name](int32 Tab)
			{
				if (WindowChrome)
				{
					WindowChrome->SetStatus(FText::Format(LOCTEXT("GamepadPlaced", "{0} is on spell tab {1}."),
						FText::FromString(Name), FText::AsNumber(Tab + 1)), EAcUiTone::Positive);
				}
			});
		};
	}
	Press.Options = [this, SpellId, &Row]() { OpenSpellMenu(SpellId, Row); };
	if (Domain->UsesNativeCasting())
	{
		Press.MainLabel = LOCTEXT("Cast", "Cast");
		Press.Main = [this, SpellId]() { Domain->CastLearnedSpell(SpellId); };
	}
	return Press;
}

FAcGamepadWindow::FItemPress UAcMagicWidget::DescribeEffectPress(const UAcUiListRow& Row)
{
	const int64 EffectId = Row.GetPayload().Id;
	const FAcMagicEffectValue* Effect = Model->GetEffectValues().FindByPredicate(
		[EffectId](const FAcMagicEffectValue& Each) { return Each.RawEnchantmentId == EffectId; });
	const bool bPinned = Effect && Domain->IsEffectPinned(*Effect);
	FAcGamepadWindow::FItemPress Press;
	Press.Label = bPinned ? LOCTEXT("UnpinEffect", "Unpin from HUD") : LOCTEXT("PinEffect", "Pin to HUD");
	Press.Act = [this, EffectId, bPinned]()
	{
		ActivateRow(EffectId, true);
		if (!bPinned && !Domain->HasRoomForEffectPin() && WindowChrome)
		{
			WindowChrome->SetStatus(FText::Format(LOCTEXT("PinEffectFull",
				"You can pin up to {0} effects. Unpin one to pin this."), AcLayoutProfileFormat::MaxEffectPins), EAcUiTone::Negative);
			return;
		}
		HandlePinClicked();
		if (WindowChrome && WindowChrome->GetStatusTone() == EAcUiTone::Negative)
		{
			// There is room now: the counts again.
			ApplyModel();
		}
	};
	return Press;
}

FAcGamepadWindow::FItemPress UAcMagicWidget::DescribeComponentPress(const UAcUiListRow& Row)
{
	FAcGamepadWindow::FItemPress Press;
	Press.Label = LOCTEXT("ComponentApply", "Set Amount");
	Press.Act = [this, Payload = Row.GetPayload()]()
	{
		TArray<FAcNativeComponentDefinition> Components;
		Domain->CopyNativeComponents(Components);
		const uint32 Id = static_cast<uint32>(Payload.Id);
		const FAcNativeComponentDefinition* Component = Components.FindByPredicate(
			[Id](const FAcNativeComponentDefinition& Each) { return Each.Id == Id; });
		if (Component && ComponentPrompt)
		{
			ComponentPrompt->AskQuantity(FText::Format(LOCTEXT("ComponentQuestion", "{0}: how many to keep?"),
				FText::FromString(Component->Name)), LOCTEXT("ComponentApply", "Set Amount"), 0, MaxComponentLevel,
				Domain->GetNativeComponentLevel(Id), LOCTEXT("ComponentAmount", "Amount"), EAcUiButtonRole::Primary, Payload);
			RequestLayoutSettle();
		}
	};
	return Press;
}

void UAcMagicWidget::OpenSpellMenu(int64 SpellId, const UAcUiListRow& Row)
{
	UCanvasPanel* Canvas = Cast<UCanvasPanel>(WidgetTree->RootWidget);
	if (!SpellMenu && Canvas)
	{
		SpellMenu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("MagicSpellMenu"));
		SpellMenu->OnItemChosen().AddUObject(this, &UAcMagicWidget::HandleSpellMenuChosen);
		if (UCanvasPanelSlot* MenuSlot = Canvas->AddChildToCanvas(SpellMenu))
		{
			MenuSlot->SetAutoSize(false);
			MenuSlot->SetSize(FVector2D::ZeroVector);
		}
	}
	if (!SpellMenu)
	{
		return;
	}
	TArray<FAcUiMenuItem> Items;
	if (Domain->UsesNativeCasting())
	{
		FAcUiMenuItem& Cast = Items.AddDefaulted_GetRef();
		Cast.Label = LOCTEXT("Cast", "Cast");
		Cast.Payload.Id = SpellId;
		Cast.Payload.Key = GAcSpellCast;
	}
	FAcUiMenuItem& Examine = Items.AddDefaulted_GetRef();
	Examine.Label = LOCTEXT("GamepadExamine", "Examine");
	Examine.Payload.Id = SpellId;
	Examine.Payload.Key = GAcSpellExamine;
	if (ForgetPrompt)
	{
		FAcUiMenuItem& Forget = Items.AddDefaulted_GetRef();
		Forget.Label = LOCTEXT("Forget", "Forget");
		Forget.Payload.Id = SpellId;
		Forget.Payload.Key = GAcSpellForget;
		Forget.Role = EAcUiButtonRole::Destructive;
		Forget.bSeparatorBefore = true;
	}
	// As a right click in the Inventory: the menu's row is the selected one.
	ActivateRow(SpellId, false);
	SpellMenu->SetItems(Items);
	SpellMenu->OpenBelow(Row, false);
}

void UAcMagicWidget::HandleSpellMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload)
{
	// The spell's detail shows under the list, and Forget asks about the spell shown there.
	ActivateRow(Payload.Id, false);
	if (Payload.Key == GAcSpellCast)
	{
		Domain->CastLearnedSpell(Payload.Id);
	}
	else if (Payload.Key == GAcSpellForget)
	{
		HandleForgetClicked();
	}
}

void UAcMagicWidget::HandleComponentPromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	SetComponentLevel(static_cast<uint32>(Payload.Id), Prompt.GetQuantity());
}

#undef LOCTEXT_NAMESPACE
