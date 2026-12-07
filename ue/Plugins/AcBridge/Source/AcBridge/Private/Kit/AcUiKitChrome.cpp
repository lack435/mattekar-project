#include "Kit/AcUiKitChrome.h"

#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"

// Named, not anonymous: a unity build puts this file beside others with helpers of these names.
namespace AcUiKitChromeDetail
{
	/** Deeper than any kit composite nests; a guard against a composite that lists itself. */
	constexpr int32 MaxDepth = 8;

	void VisitDeep(const UWidget& Composite, TFunctionRef<void(UWidget&)> Visitor, int32 Depth)
	{
		const IAcUiKitChrome* Chrome = Cast<IAcUiKitChrome>(&Composite);
		if (Chrome == nullptr || Depth >= MaxDepth)
		{
			return;
		}
		Chrome->ForEachKitControl([&Visitor, Depth](UWidget& Control)
		{
			Visitor(Control);
			VisitDeep(Control, Visitor, Depth + 1);
		});
	}

	void VisitDeepNamed(const UWidget& Composite, const FString& Prefix,
		TFunctionRef<void(UWidget&, const FString&)> Visitor, int32 Depth)
	{
		const IAcUiKitChrome* Chrome = Cast<IAcUiKitChrome>(&Composite);
		if (Chrome == nullptr || Depth >= MaxDepth)
		{
			return;
		}
		// A window frame's own controls keep their plain names (WindowClose, Tab0).
		const bool bPlain = Composite.IsA<UAcUiWindowFrame>();
		Chrome->ForEachKitControl([&Visitor, &Prefix, bPlain, Depth](UWidget& Control)
		{
			const FString Name = bPlain ? Control.GetName()
				: FString::Printf(TEXT("%s%c%s"), *Prefix, AcUiKitChrome::NameSeparator, *Control.GetName());
			Visitor(Control, Name);
			VisitDeepNamed(Control, Name, Visitor, Depth + 1);
		});
	}
}

UWidget* IAcUiKitChrome::FindKitControl(FName Name) const
{
	UWidget* Found = nullptr;
	ForEachKitControl([&Found, Name](UWidget& Control)
	{
		if (Found == nullptr && Control.GetFName() == Name)
		{
			Found = &Control;
		}
	});
	return Found;
}

namespace AcUiKitChrome
{
	void ForEachKitControlDeep(const UWidget& Composite, TFunctionRef<void(UWidget&)> Visitor)
	{
		AcUiKitChromeDetail::VisitDeep(Composite, Visitor, 0);
	}

	void ForEachWidgetAndKitControl(const UWidgetTree& Tree, TFunctionRef<void(UWidget&)> Visitor)
	{
		Tree.ForEachWidgetAndDescendants([&Visitor](UWidget* Widget)
		{
			if (Widget != nullptr)
			{
				Visitor(*Widget);
				AcUiKitChromeDetail::VisitDeep(*Widget, Visitor, 0);
			}
		});
	}

	void ForEachNamedWidgetAndKitControl(const UWidgetTree& Tree, TFunctionRef<void(UWidget&, const FString&)> Visitor)
	{
		Tree.ForEachWidgetAndDescendants([&Visitor](UWidget* Widget)
		{
			if (Widget != nullptr)
			{
				const FString Name = Widget->GetName();
				Visitor(*Widget, Name);
				AcUiKitChromeDetail::VisitDeepNamed(*Widget, Name, Visitor, 0);
			}
		});
	}

	UWidget* Resolve(const UWidgetTree& Tree, const UWidget* WindowFrame, const FString& Name,
		TArray<UWidget*>* OutComposites)
	{
		TArray<FString> Segments;
		const TCHAR Separator[] = {NameSeparator, TEXT('\0')};
		Name.ParseIntoArray(Segments, Separator, false);
		if (Segments.IsEmpty() || Segments.ContainsByPredicate([](const FString& Segment) { return Segment.IsEmpty(); }))
		{
			return nullptr;
		}
		if (Segments.Num() == 1 && WindowFrame != nullptr)
		{
			// A plain name the frame has is the frame's own control (WindowClose, Tab0, ...), even
			// when the panel's content has a widget of that name.
			if (const IAcUiKitChrome* Frame = Cast<IAcUiKitChrome>(WindowFrame))
			{
				if (UWidget* Control = Frame->FindKitControl(FName(*Segments[0])))
				{
					if (OutComposites != nullptr)
					{
						OutComposites->Add(const_cast<UWidget*>(WindowFrame));
					}
					return Control;
				}
			}
		}
		UWidget* Current = Tree.FindWidget(FName(*Segments[0]));
		for (int32 Index = 1; Current != nullptr && Index < Segments.Num(); ++Index)
		{
			const FName Segment(*Segments[Index]);
			UWidget* Next = nullptr;
			if (const IAcUiKitChrome* Composite = Cast<IAcUiKitChrome>(Current))
			{
				Next = Composite->FindKitControl(Segment);
			}
			// #2222: a user widget's own tree (an action bar or item shortcut slot wrapper, SpellSlot0/Slot),
			// when the segment is not a kit control of it.
			const UUserWidget* Nested = Cast<UUserWidget>(Current);
			if (Next == nullptr && Nested != nullptr && Nested->WidgetTree != nullptr)
			{
				Next = Nested->WidgetTree->FindWidget(Segment);
			}
			if (Next == nullptr)
			{
				return nullptr;
			}
			if (OutComposites != nullptr)
			{
				OutComposites->Add(Current);
			}
			Current = Next;
		}
		return Current;
	}
}
