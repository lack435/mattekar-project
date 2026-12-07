#include "AcUiThemeFonts.h"

#include "AcBridgeLog.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "MattekarPlayerSettings.h"

#include "Fonts/CompositeFont.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"

namespace
{
	/** One typeface entry of a shipped face: its name ("Regular", ...) and its file. */
	struct FFaceFile
	{
		const TCHAR* Name;
		const TCHAR* File;
	};

	constexpr uint8 SlotBit(AcUiThemeFonts::ESlot Slot) { return static_cast<uint8>(1u << static_cast<uint8>(Slot)); }
	constexpr uint8 DisplayOnly = SlotBit(AcUiThemeFonts::ESlot::Display);
	constexpr uint8 NotFunctional = DisplayOnly | SlotBit(AcUiThemeFonts::ESlot::Prose);
	constexpr uint8 AnySlot = NotFunctional | SlotBit(AcUiThemeFonts::ESlot::Functional);

	/**
	 * A face this build ships and the slots it may fill. Roboto has no files: it is the
	 * engine's default font. A small-caps face is display only, because the prose and
	 * functional slots carry names whose real case must survive ("+Re", a creature's name);
	 * a serif face stays out of the functional slot, which is read mid-play at small sizes.
	 */
	struct FFaceDef
	{
		const TCHAR* Id;
		uint8 Slots;
		TArray<FFaceFile> Files;
	};

	const TArray<FFaceDef>& GetFaceDefs()
	{
		// The canonical copies of these files are in assets/fonts (tools/make_brand_assets.py
		// copies them here), and each face's OFL text ships in the bundle (NOTICE.md).
		static const TArray<FFaceDef> Defs = {
			{TEXT("roboto"), AnySlot, {}},
			{TEXT("firaSans"), AnySlot, {
				{TEXT("Regular"), TEXT("FiraSans-Regular.ttf")},
				{TEXT("Medium"), TEXT("FiraSans-Medium.ttf")},
				{TEXT("Bold"), TEXT("FiraSans-Bold.ttf")},
			}},
			// Single-entry faces: every weight request resolves to the primary entry. EB Garamond
			// is a variable font; Slate binds a face, not a variation axis, so it renders the
			// file's default instance (weight 400).
			{TEXT("imFellEnglishSc"), DisplayOnly, {{TEXT("Regular"), TEXT("IMFellEnglishSC-Regular.ttf")}}},
			{TEXT("ebGaramond"), NotFunctional, {{TEXT("Regular"), TEXT("EBGaramond[wght].ttf")}}},
		};
		return Defs;
	}

	const FFaceDef* FindFace(const FString& FaceId)
	{
		return GetFaceDefs().FindByPredicate([&FaceId](const FFaceDef& Def)
			{ return FaceId.Equals(Def.Id, ESearchCase::CaseSensitive); });
	}

	/**
	 * Built composites by "<face>|<directory>". A null value is a face that fell back to
	 * Roboto, cached so its missing file is logged once. Composites are never released, not
	 * even when AcBridge unloads, so the map is allocated once and never destroyed:
	 * FCompositeFontCache caches typefaces by composite address, so freeing one while Slate
	 * lives could hand its cache entry to a later allocation, and the shared pointers that
	 * fonts and widgets elsewhere hold would run this module's deleter after it unloaded.
	 * Flushing Slate's font cache at shutdown fixes only the first. A plain FCompositeFont
	 * rather than FStandaloneCompositeFont: the faces load from files, so there is no
	 * UObject for the GC to see, and no FGCObject to outlive the UObject system at exit.
	 */
	TMap<FString, TSharedPtr<const FCompositeFont>>& Composites()
	{
		static TMap<FString, TSharedPtr<const FCompositeFont>>* const Map =
			new TMap<FString, TSharedPtr<const FCompositeFont>>();
		return *Map;
	}

	TSharedPtr<const FCompositeFont> BuildComposite(const FFaceDef& Def, const FString& Directory)
	{
		const TSharedRef<FCompositeFont> Font = MakeShared<FCompositeFont>();
		for (const FFaceFile& Entry : Def.Files)
		{
			const FString Path = FPaths::Combine(Directory, Entry.File);
			if (!FPaths::FileExists(Path))
			{
				UE_LOG(LogAcUi, Warning, TEXT("Theme fonts: %s not found; face %s renders in Roboto"),
					*FPaths::ConvertRelativePathToFull(Path), Def.Id);
				return nullptr;
			}
			Font->DefaultTypeface.AppendFont(Entry.Name, Path, EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
		}
		// Glyphs the face lacks (arrows, triangles, most of Latin Extended-A in IM Fell SC)
		// come from the same fallback the engine's own default font uses.
		Font->FallbackTypeface = FCoreStyle::GetDefaultFont()->FallbackTypeface;
		// LazyLoad: the files are only found here; Slate opens each on its first draw.
		UE_LOG(LogAcUi, Display, TEXT("Theme fonts: face %s found in %s (%d file%s, loaded on first use)"), Def.Id,
			*FPaths::ConvertRelativePathToFull(Directory), Def.Files.Num(), Def.Files.Num() == 1 ? TEXT("") : TEXT("s"));
		return Font;
	}
}

float FAcUiThemeFaces::FunctionalSizeScale() const
{
	if (Functional == TEXT("roboto"))
	{
		return RobotoSizeScale;
	}
	if (Functional == TEXT("firaSans"))
	{
		return FiraSansSizeScale;
	}
	return 1.0f;
}

namespace AcUiThemeFonts
{
	bool IsFaceAllowed(ESlot Slot, const FString& FaceId)
	{
		const FFaceDef* Def = FindFace(FaceId);
		return Def != nullptr && (Def->Slots & SlotBit(Slot)) != 0;
	}

	FString DescribeFacesFor(ESlot Slot)
	{
		TArray<FString> Ids;
		for (const FFaceDef& Def : GetFaceDefs())
		{
			if ((Def.Slots & SlotBit(Slot)) != 0)
			{
				Ids.Add(Def.Id);
			}
		}
		return FString::Join(Ids, TEXT(", "));
	}

	FString FontDirectory()
	{
		return FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Slate/Fonts/Mattekar"));
	}

	TSharedPtr<const FCompositeFont> GetComposite(const FString& FaceId, const FString& Directory)
	{
		const FFaceDef* Def = FindFace(FaceId);
		if (Def == nullptr || Def->Files.IsEmpty())
		{
			return nullptr;
		}
		const FString Key = FaceId + TEXT("|") + Directory;
		if (const TSharedPtr<const FCompositeFont>* Found = Composites().Find(Key))
		{
			return *Found;
		}
		return Composites().Add(Key, BuildComposite(*Def, Directory));
	}

	const FString& FaceFor(const FAcUiThemeFaces& Faces, ESlot Slot)
	{
		switch (Slot)
		{
		case ESlot::Display: return Faces.Display;
		case ESlot::Prose: return Faces.Prose;
		case ESlot::Functional:
		default: return Faces.Functional;
		}
	}

	FSlateFontInfo MakeFont(const FAcUiThemeFaces& Faces, ESlot Slot, float Size, float TextScale,
		FName Weight, int32 LetterSpacing, const FString& Directory)
	{
		float Effective = Size * TextScale;
		if (Slot == ESlot::Display && Effective < DisplayFloor)
		{
			// The fallback is for legibility, so it drops the tracking tuned for the display
			// face's small caps too: functional text is set untracked, as a HUD title is.
			Slot = ESlot::Functional;
			LetterSpacing = 0;
		}
		const TSharedPtr<const FCompositeFont> Composite = GetComposite(FaceFor(Faces, Slot), Directory);
		if (Slot == ESlot::Functional)
		{
			// The scale belongs to the face drawn: a functional face whose file is missing
			// draws Roboto, at Roboto's scale.
			Effective *= Composite.IsValid() ? Faces.FunctionalSizeScale() : Faces.RobotoSizeScale;
		}
		Effective = FMath::Max(8.0f, Effective);
		FSlateFontInfo Info = Composite.IsValid()
			? FSlateFontInfo(Composite, Effective, Weight)
			: FCoreStyle::GetDefaultFontStyle(Weight, Effective);
		Info.LetterSpacing = LetterSpacing;
		return Info;
	}

	FSlateFontInfo MakeFont(ESlot Slot, float Size, FName Weight, int32 LetterSpacing)
	{
		return MakeFont(AcUiTheme::Get().Refs.Face, Slot, Size, AcUiPresentation::GetTextScale(),
			Weight, LetterSpacing, FontDirectory());
	}

	void PrepareFaces(const FAcUiThemeFaces& Faces, const FString& Source)
	{
		for (const ESlot Slot : {ESlot::Display, ESlot::Prose, ESlot::Functional})
		{
			GetComposite(FaceFor(Faces, Slot), FontDirectory());
		}
		UE_LOG(LogAcUi, Display, TEXT("Theme fonts: display=%s prose=%s functional=%s (sizeScale %.3f) from %s"),
			*Faces.Display, *Faces.Prose, *Faces.Functional, Faces.FunctionalSizeScale(), *Source);
	}
}
