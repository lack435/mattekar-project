#include "AcChatNameHit.h"

#include "Fonts/FontMeasure.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"

bool AcChatNameHit::IsOnName(const FVector2D& LocalPoint, float NameLeft, float NameRight, float FirstLineHeight)
{
	if (NameRight <= NameLeft || FirstLineHeight <= 0.0f)
	{
		return false;
	}
	return LocalPoint.X >= NameLeft && LocalPoint.X < NameRight && LocalPoint.Y >= 0.0 && LocalPoint.Y < FirstLineHeight;
}

bool AcChatNameHit::MeasureName(const FString& Line, int32 Start, int32 Length, const FSlateFontInfo& Font,
	float LineWidth, FExtent& OutExtent)
{
	OutExtent = FExtent();
	if (Length <= 0 || Start < 0 || Start + Length > Line.Len() || LineWidth <= 0.0f || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const int32 End = Start + Length;
	// The name's word runs on to the next space ("Ann:"): that whole word must fit on the first row.
	int32 WordEnd = End;
	while (WordEnd < Line.Len() && !FChar::IsWhitespace(Line[WordEnd]))
	{
		++WordEnd;
	}
	const FVector2D Through = Measure->Measure(Line.Left(WordEnd), Font);
	if (Through.X > LineWidth)
	{
		return false;
	}
	OutExtent.Left = Start > 0 ? static_cast<float>(Measure->Measure(Line.Left(Start), Font).X) : 0.0f;
	OutExtent.Right = static_cast<float>(Measure->Measure(Line.Left(End), Font).X);
	OutExtent.FirstLineHeight = static_cast<float>(Measure->GetMaxCharacterHeight(Font));
	return OutExtent.Right > OutExtent.Left;
}
