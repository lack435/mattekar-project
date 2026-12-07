#include "AcOriginalViewScene.h"

#include "AcMarkerMirror.h"
#include "AcOriginalViewRaster.h"
#include "Components/TextRenderComponent.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "Misc/Char.h"

namespace
{
	struct FWorldTextGlyph
	{
		const FFontCharacter* Character = nullptr;
		FVector2f Position{FVector2f::ZeroVector};
	};
}

static void AppendWorldText(const UTextRenderComponent& Text, const FVector& Camera,
	AcOriginalView::FFrame& Frame, AcOriginalView::FFrameTexturePins& TexturePins)
{
	const UFont* Font = Text.Font;
	if (!Font || Text.Text.IsEmpty() || Font->GetMaxCharHeight() <= 0.0f)
	{
		return;
	}
	const FTransform& Transform = Text.GetComponentTransform();
	if (Transform.InverseTransformPosition(Camera).X <= 0.0)
	{
		return;
	}

	// Use the same font metrics, centered alignment and posed text plane as the Remastered marker.
	const float Scale = Text.WorldSize / Font->GetMaxCharHeight();
	const FVector2f GlyphScale(Scale * Text.XScale, Scale * Text.YScale);
	const FString Content = Text.Text.ToString().Replace(TEXT("<br>"), TEXT("\n"));
	TArray<FString> Lines;
	Content.ParseIntoArrayLines(Lines, false);
	TArray<FWorldTextGlyph, TInlineAllocator<64>> Glyphs;
	float Height = 0.0f;
	for (const FString& Line : Lines)
	{
		const int32 FirstGlyph = Glyphs.Num();
		float Width = 0.0f;
		float LineHeight = 0.0f;
		for (int32 Index = 0; Index < Line.Len(); ++Index)
		{
			const int32 CharacterIndex = Font->RemapChar(Line[Index]);
			if (!Font->Characters.IsValidIndex(CharacterIndex))
			{
				continue;
			}
			const FFontCharacter& Character = Font->Characters[CharacterIndex];
			Glyphs.Add({&Character, FVector2f(Width, Height + Character.VerticalOffset)});
			Width += Character.USize;
			LineHeight = FMath::Max(LineHeight, static_cast<float>(Character.VerticalOffset + Character.VSize));
			if (Index + 1 < Line.Len() && !FChar::IsWhitespace(Line[Index + 1]))
			{
				Width += Font->Kerning;
			}
		}
		for (int32 Index = FirstGlyph; Index < Glyphs.Num(); ++Index)
		{
			Glyphs[Index].Position.X -= 0.5f * Width;
		}
		Height += LineHeight > 0.0f ? LineHeight : Font->GetMaxCharHeight();
	}

	const FColor Color = Text.TextRenderColor;
	const FTextureReference* LastTexture = nullptr;
	for (const FWorldTextGlyph& Glyph : Glyphs)
	{
		const FFontCharacter& Character = *Glyph.Character;
		if (!Font->Textures.IsValidIndex(Character.TextureIndex) || Character.USize <= 0 || Character.VSize <= 0)
		{
			continue;
		}
		UTexture2D* Texture = Font->Textures[Character.TextureIndex];
		if (!Texture || !Texture->GetResource())
		{
			continue;
		}
		const FIntPoint Size = Texture->GetImportedSize();
		if (Size.X <= 0 || Size.Y <= 0)
		{
			continue;
		}
		if (LastTexture != &Texture->TextureReference)
		{
			TexturePins.Pin(*Texture);
			LastTexture = &Texture->TextureReference;
			AcOriginalView::FDraw& Draw = Frame.Draws.AddDefaulted_GetRef();
			Draw.Texture = LastTexture;
			Draw.FirstVertex = Frame.Vertices.Num();
			Draw.Color = FVector3f(Color.R, Color.G, Color.B) / 255.0f;
			Draw.Opacity = Color.A / 255.0f;
			Draw.Blend = AcOriginalView::EBlend::Alpha;
			Draw.bWriteDepth = false;
			Draw.bDistanceFieldText = true;
		}
		const FVector2f Origin(Glyph.Position.X, Glyph.Position.Y - 0.5f * Height);
		const FVector2f GlyphSize(Character.USize, Character.VSize);
		const FVector2f AtlasOrigin(Character.StartU, Character.StartV);
		const FVector2f InverseSize(1.0f / Size.X, 1.0f / Size.Y);
		const FVector2f Corners[] = {{0, 0}, {0, 1}, {1, 0}, {1, 0}, {0, 1}, {1, 1}};
		for (const FVector2f& Corner : Corners)
		{
			const FVector2f Offset = (Origin + Corner * GlyphSize) * GlyphScale;
			AcOriginalView::FVertex& Vertex = Frame.Vertices.AddDefaulted_GetRef();
			Vertex.CameraRelativePosition = FVector3f(Transform.TransformPosition(FVector(0.0, -Offset.X, -Offset.Y)) - Camera);
			Vertex.TextureCoordinate = (AtlasOrigin + Corner * GlyphSize) * InverseSize;
		}
		Frame.Draws.Last().TriangleCount += 2;
	}
}

void AcOriginalView::AppendWorldTextMarkers(const UAcMarkerMirror& Markers, const FVector& Camera,
	FFrame& Frame, FFrameTexturePins& TexturePins)
{
	Markers.VisitVisibleWorldText([&](const UTextRenderComponent& Text)
	{
		AppendWorldText(Text, Camera, Frame, TexturePins);
	});
}
