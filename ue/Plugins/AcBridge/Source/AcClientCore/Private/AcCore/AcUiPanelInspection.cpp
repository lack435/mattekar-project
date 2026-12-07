#include "AcCore/AcUiPanel.h"

namespace AcCore
{
	FUiPanelInspection FUiPanel::InspectElements() const
	{
		FUiPanelInspection Result;
		Result.Elements.reserve(Nodes.size());
		for (size_t Index = 0; Index < Nodes.size(); ++Index)
		{
			const FNode& Node = Nodes[Index];
			FUiElementInspection Element;
			Element.Parent = Node.Parent;
			Element.Key = Node.Element->Key;
			Element.Id = Node.Element->Id;
			Element.Type = Node.Element->Type;
			Element.State = Node.State;
			Element.Image = Node.bHasImage ? Node.Image.File : 0;
			Element.DrawMode = Node.bHasImage ? Node.Image.DrawMode : 0;
			Element.bButton = IsButton(Index);
			// The label the renderer draws: text set at run time, else the element's inline text property (a list
			// row's label is built into its layout). A label only in a string table needs resources, so it stays null.
			const FUiLayoutProperty* TextProperty = Node.bHasText ? nullptr : FindProperty(Node, 0x17u);
			const std::u16string* Text = Node.bHasText ? &Node.Text
				: (TextProperty && !TextProperty->InlineText.empty() ? &TextProperty->InlineText : nullptr);
			if (Element.bButton && Text)
			{
				static constexpr size_t MaximumLabelUnits = 1024;
				Element.Label = Text->substr(0, MaximumLabelUnits);
				Element.bLabelTruncated = Text->size() > MaximumLabelUnits;
				if (Element.bLabelTruncated && !Element.Label->empty() &&
					Element.Label->back() >= 0xD800 && Element.Label->back() <= 0xDBFF)
				{
					Element.Label->pop_back();
				}
			}
			if (Element.Type == 0x10000035u)
			{
				const FUiLayoutProperty* Highlighted = FindProperty(Node, 0x0Eu);
				Element.Checked = Node.Highlighted.value_or(Highlighted && Highlighted->Word != 0);
			}
			Element.bGhosted = Element.bButton && IsGhosted(Index);
			Element.bVisible = Node.bVisible;
			Element.bImageOverride = Node.Surface || Node.ImageOverride;
			Result.Elements.push_back(Element);
		}
		VisitShown([&](size_t Index, const FUiRect& Box, const FUiRect& Clip)
		{
			FUiElementInspection& Element = Result.Elements[Index];
			Element.bShown = true;
			Element.Box = Box;
			Element.Clip = Clip;
		});
		return Result;
	}
}
