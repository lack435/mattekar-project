#include "AcPreWorldTips.h"

#include "AcInputActionCatalog.h"
#include "AcLegacyViewUtilities.h"

FString AcPreWorldTips::DescribeKeys(const FAcInputBindingSet& Bindings, FName ActionId)
{
	TArray<FString> Keys;
	for (const EAcInputBindingSlot Slot : {EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
	{
		const FAcInputChord* Chord = Bindings.Find(ActionId, EAcInputBindingDevice::KeyboardMouse, Slot);
		if (Chord && Chord->IsValid())
		{
			Keys.AddUnique(Chord->ToDisplayString());
		}
	}
	return FString::Join(Keys, TEXT(" or "));
}

FText AcPreWorldTips::Describe(ETip Tip, const FContext& Context)
{
	switch (Tip)
	{
	case ETip::OriginalViewToggle:
	{
		const FString Keys = Context.Bindings
			? DescribeKeys(*Context.Bindings, AcLegacyViewPrivate::OriginalViewToggleAction)
			: FString();
		if (Keys.IsEmpty())
		{
			return FText();
		}
		if (Context.bOverScene)
		{
			return FText::Format(NSLOCTEXT("MattekarPreWorld", "TipOriginalViewQuiet",
				"Press {0} to switch to Original View and back."), FText::FromString(Keys));
		}
		// The toggle works at character select too, so the player can try it on the spot.
		return FText::Format(NSLOCTEXT("MattekarPreWorld", "TipOriginalView",
			"Press {0} to switch to Original View and back. Try it now!"), FText::FromString(Keys));
	}
	case ETip::Feedback:
		if (!Context.bFeedbackAvailable)
		{
			return FText();
		}
		return NSLOCTEXT("MattekarPreWorld", "TipFeedback",
			"Type /bug or /feedback in chat to report a bug or tell us what you think of any Mattekar system.");
	case ETip::EditHud:
	{
		const FString Keys = Context.Bindings ? DescribeKeys(*Context.Bindings, FName(TEXT("ui.edit_hud"))) : FString();
		if (Keys.IsEmpty())
		{
			return FText();
		}
		return FText::Format(NSLOCTEXT("MattekarPreWorld", "TipEditHud",
			"In the world, press {0} to edit your HUD. You can customize just about anything on it!"),
			FText::FromString(Keys));
	}
	case ETip::SplitSpellBar:
		// Settings > Interface > HUD Layout's Spell Bar Mode (#2590), a per-character choice made in the world.
		return NSLOCTEXT("MattekarPreWorld", "TipSplitSpellBar",
			"In the world, set Spell Bar Mode to Split in Settings > Interface to have several spell bars out at once!");
	default:
		return FText();
	}
}

TArray<FText> AcPreWorldTips::DescribeFirstSteps(const FContext& Context)
{
	const auto Key = [&Context](const TCHAR* Action)
	{
		// The first key alone: with both, four directions make a long line.
		const FString Keys = Context.Bindings ? DescribeKeys(*Context.Bindings, FName(Action)) : FString();
		return Keys.Left(Keys.Find(TEXT(" or ")) == INDEX_NONE ? Keys.Len() : Keys.Find(TEXT(" or ")));
	};
	TArray<FText> Steps;
	const FString Moves[] = {Key(TEXT("move.forward")), Key(TEXT("move.turn_left")), Key(TEXT("move.backward")),
		Key(TEXT("move.turn_right"))};
	const FString Look = Key(TEXT("camera.look"));
	if (!MakeArrayView(Moves).Contains(FString()) && !Look.IsEmpty())
	{
		Steps.Add(FText::Format(NSLOCTEXT("MattekarPreWorld", "FirstStepMove", "Move with {0}. Hold {1} to look around."),
			FText::FromString(FString::Join(Moves, TEXT(", "))), FText::FromString(Look)));
	}
	// Classic keys have retail's use of what is selected in its place.
	if (const FString Use = Key(TEXT("world.use")).IsEmpty() ? Key(TEXT("selected.use")) : Key(TEXT("world.use"));
		!Use.IsEmpty())
	{
		Steps.Add(FText::Format(NSLOCTEXT("MattekarPreWorld", "FirstStepTalk",
			"Click a person, then press {0} to talk."), FText::FromString(Use)));
	}
	Steps.Add(NSLOCTEXT("MattekarPreWorld", "FirstStepTown",
		"Each starting town has shops and people to meet."));
	Steps.Add(NSLOCTEXT("MattekarPreWorld", "FirstStepHeal",
		"Health returns with time. Food, potions and healing kits are faster."));
	return Steps;
}

TArray<AcPreWorldTips::ETip> AcPreWorldTips::Applicable(const FContext& Context)
{
	TArray<ETip> Tips;
	for (uint8 Index = 0; Index < static_cast<uint8>(ETip::Count); ++Index)
	{
		const ETip Tip = static_cast<ETip>(Index);
		if (!Describe(Tip, Context).IsEmpty())
		{
			Tips.Add(Tip);
		}
	}
	return Tips;
}
