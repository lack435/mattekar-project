#include "AcUiTheme.h"

#include "AcInstallRelease.h"
#include "AcUiPresentation.h"

#include "AcBridgeLog.h"
#include "AcTextStyle.h"
#include "AcUiThemeFonts.h"
#include "AcUiThemeLegibility.h"
#include "AcUiThemeOverlay.h"
#include "AcUiThemeOverlays.h"
#include "MattekarPlayerSettings.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UnrealType.h"

namespace
{
	const TCHAR* const PaletteSchemaName = TEXT("mattekar.brand.palette");
	const TCHAR* const NormalKey = TEXT("normal");
	const TCHAR* const HighContrastKey = TEXT("highContrast");

	/** The JSON key for a schema property: its name with the first letter lowered. */
	FString JsonKey(const FProperty& Property)
	{
		FString Key = Property.GetName();
		if (!Key.IsEmpty())
		{
			Key[0] = FChar::ToLower(Key[0]);
		}
		return Key;
	}

	/** One schema field: its group and field properties and its token. */
	struct FThemeField
	{
		const FStructProperty* Group = nullptr;
		const FStructProperty* Field = nullptr;
		FString GroupKey;
		FString FieldKey;
		FName Token;
	};

	/** The schema walked once by reflection, so the token list and the file reader agree. */
	const TArray<FThemeField>& GetFields()
	{
		static const TArray<FThemeField> Fields = []()
		{
			TArray<FThemeField> Result;
			const UScriptStruct* ColorStruct = FAcUiThemeColor::StaticStruct();
			for (TFieldIterator<FStructProperty> GroupIt(FAcUiThemeSchema::StaticStruct()); GroupIt; ++GroupIt)
			{
				const FStructProperty* Group = *GroupIt;
				for (TFieldIterator<FStructProperty> FieldIt(Group->Struct); FieldIt; ++FieldIt)
				{
					if (FieldIt->Struct != ColorStruct)
					{
						continue;
					}
					FThemeField Entry;
					Entry.Group = Group;
					Entry.Field = *FieldIt;
					Entry.GroupKey = JsonKey(*Group);
					Entry.FieldKey = JsonKey(**FieldIt);
					Entry.Token = FName(*FString::Printf(TEXT("%s.%s"), *Entry.GroupKey, *Entry.FieldKey));
					Result.Add(MoveTemp(Entry));
				}
			}
			return Result;
		}();
		return Fields;
	}

	FAcUiThemeColor& FieldValue(FAcUiThemeSchema& Schema, const FThemeField& Field)
	{
		void* Group = Field.Group->ContainerPtrToValuePtr<void>(&Schema);
		return *Field.Field->ContainerPtrToValuePtr<FAcUiThemeColor>(Group);
	}

	const FAcUiThemeColor& FieldValue(const FAcUiThemeSchema& Schema, const FThemeField& Field)
	{
		return FieldValue(const_cast<FAcUiThemeSchema&>(Schema), Field);
	}

	bool ParseHexColor(const FString& Text, FColor& OutColor)
	{
		if (!Text.StartsWith(TEXT("#")) || (Text.Len() != 7 && Text.Len() != 9))
		{
			return false;
		}
		uint8 Bytes[4] = {0, 0, 0, 255};
		for (int32 Index = 1; Index < Text.Len(); Index += 2)
		{
			if (!FChar::IsHexDigit(Text[Index]) || !FChar::IsHexDigit(Text[Index + 1]))
			{
				return false;
			}
			Bytes[(Index - 1) / 2] = static_cast<uint8>(
				FParse::HexDigit(Text[Index]) * 16 + FParse::HexDigit(Text[Index + 1]));
		}
		OutColor = FColor(Bytes[0], Bytes[1], Bytes[2], Bytes[3]);
		return true;
	}

	/** A plain decimal in [0, 1]: digits with at most one point, no sign or exponent. */
	bool ParseAlpha(const FString& Text, float& OutAlpha)
	{
		int32 Digits = 0;
		int32 Points = 0;
		for (const TCHAR Char : Text)
		{
			if (FChar::IsDigit(Char))
			{
				++Digits;
			}
			else if (Char == TEXT('.'))
			{
				++Points;
			}
			else
			{
				return false;
			}
		}
		if (Digits == 0 || Points > 1)
		{
			return false;
		}
		OutAlpha = FCString::Atof(*Text);
		return OutAlpha >= 0.0f && OutAlpha <= 1.0f;
	}

	bool IsPaletteName(const FString& Text)
	{
		if (Text.IsEmpty())
		{
			return false;
		}
		for (const TCHAR Char : Text)
		{
			if (!(FChar::IsDigit(Char) || (Char >= TEXT('a') && Char <= TEXT('z')) || Char == TEXT('_')))
			{
				return false;
			}
		}
		return true;
	}

	/** The label a built-in value's source reads. */
	const TCHAR* const BuiltInSource = TEXT("built-in");

	/** One layer being merged: the theme file, or an overlay. */
	struct FThemeLayer
	{
		/** What logs and the dump call it: the theme file's name, or the overlay's path. */
		FString Label;
		/** Ends each rejection it causes: empty for the theme file, " [<overlay path>]" for an overlay. */
		FString RejectTag;
		/** The schema version it was written for: an unknown key from a later one is expected. */
		int32 Version = 0;
	};

	void LogRejected(const FThemeLayer& Layer, FName Token, const TCHAR* Variant, const FString& Value,
		const FString& Reason)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Theme: %s %s (%s) '%s' rejected: %s; keeping the value beneath it"),
			*Layer.Label, *Token.ToString(), Variant, *Value, *Reason);
	}

	/**
	 * An unknown key. In a layer from a newer schema it is expected (a key this build predates),
	 * so it is only noted; otherwise it is probably a typo, so it warns.
	 */
	void LogUnknownKey(const FThemeLayer& Layer, const FString& Key, const TCHAR* Why)
	{
		if (Layer.Version > AcUiTheme::SchemaVersion)
		{
			UE_LOG(LogAcUi, Display, TEXT("Theme: %s %s '%s' ignored"), *Layer.Label, Why, *Key);
		}
		else
		{
			UE_LOG(LogAcUi, Warning, TEXT("Theme: %s %s '%s' ignored"), *Layer.Label, Why, *Key);
		}
	}

	/**
	 * Take one variant's reference from the layer if it resolves (true), naming the layer as its
	 * source; otherwise log it, record it, and leave InOutRef, the value beneath, alone.
	 */
	bool ReadVariant(const FThemeLayer& Layer, const FThemeField& Field, const TCHAR* Variant,
		const TSharedPtr<FJsonValue>& Value, const TMap<FString, FColor>& Palette, FString& InOutRef,
		FString& InOutSource, FAcUiResolvedTheme& Theme)
	{
		const FString Rejected = FString::Printf(TEXT("%s (%s)%s"), *Field.Token.ToString(), Variant, *Layer.RejectTag);
		if (!Value.IsValid() || Value->Type != EJson::String)
		{
			LogRejected(Layer, Field.Token, Variant, TEXT("<not a string>"), TEXT("not a string"));
			Theme.Rejected.Add(Rejected);
			return false;
		}
		const FString Reference = Value->AsString();
		FLinearColor Unused;
		FString Reason;
		if (!AcUiTheme::ResolveReference(Reference, Palette, Unused, Reason))
		{
			LogRejected(Layer, Field.Token, Variant, Reference, Reason);
			Theme.Rejected.Add(Rejected);
			return false;
		}
		InOutRef = Reference;
		InOutSource = Layer.Label;
		return true;
	}

	/** One field's JSON value: a string for both variants, or {normal, highContrast}. */
	void ReadField(const FThemeLayer& Layer, const FThemeField& Field, const TSharedPtr<FJsonValue>& Value,
		const TMap<FString, FColor>& Palette, FAcUiResolvedTheme& Theme)
	{
		FAcUiThemeColor& Target = FieldValue(Theme.Refs, Field);
		FAcUiTokenSources& Sources = Theme.ColorSources.FindOrAdd(Field.Token);
		if (Value.IsValid() && Value->Type == EJson::String)
		{
			FString Both;
			FString Source;
			if (ReadVariant(Layer, Field, TEXT("both"), Value, Palette, Both, Source, Theme))
			{
				Target.Normal = Both;
				Target.HighContrast = Both;
				Sources.Normal = Source;
				Sources.HighContrast = Source;
			}
			return;
		}
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!Value.IsValid() || !Value->TryGetObject(Object))
		{
			LogRejected(Layer, Field.Token, TEXT("both"), TEXT("<not a string or object>"),
				TEXT("expected a reference or {normal, highContrast}"));
			Theme.Rejected.Add(FString::Printf(TEXT("%s (both)%s"), *Field.Token.ToString(), *Layer.RejectTag));
			return;
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*Object)->Values)
		{
			if (Pair.Key.Equals(NormalKey, ESearchCase::CaseSensitive))
			{
				ReadVariant(Layer, Field, NormalKey, Pair.Value, Palette, Target.Normal, Sources.Normal, Theme);
			}
			else if (Pair.Key.Equals(HighContrastKey, ESearchCase::CaseSensitive))
			{
				ReadVariant(Layer, Field, HighContrastKey, Pair.Value, Palette, Target.HighContrast,
					Sources.HighContrast, Theme);
			}
			else
			{
				LogUnknownKey(Layer, Field.Token.ToString() + TEXT(".") + Pair.Key, TEXT("unknown key"));
			}
		}
	}

	const TCHAR* const FaceGroupKey = TEXT("face");
	constexpr double MinSizeScale = 0.5;
	constexpr double MaxSizeScale = 2.0;

	void RejectFace(const FThemeLayer& Layer, const FString& Token, const FString& Value, const FString& Reason,
		FAcUiResolvedTheme& Theme)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Theme: %s %s '%s' rejected: %s; keeping the value beneath it"),
			*Layer.Label, *Token, *Value, *Reason);
		Theme.Rejected.Add(Token + Layer.RejectTag);
	}

	/** The slot a `face` string field fills (display, prose, or functional). */
	AcUiThemeFonts::ESlot SlotForFaceField(const FProperty& Property)
	{
		const FName Name = Property.GetFName();
		if (Name == GET_MEMBER_NAME_CHECKED(FAcUiThemeFaces, Display))
		{
			return AcUiThemeFonts::ESlot::Display;
		}
		if (Name == GET_MEMBER_NAME_CHECKED(FAcUiThemeFaces, Prose))
		{
			return AcUiThemeFonts::ESlot::Prose;
		}
		// A new string field must be mapped above; until it is, it gets the strictest set.
		ensureMsgf(Name == GET_MEMBER_NAME_CHECKED(FAcUiThemeFaces, Functional),
			TEXT("face field %s names no slot"), *Name.ToString());
		return AcUiThemeFonts::ESlot::Functional;
	}

	/** The `face` field whose JSON key is Key ("display"), or null. */
	FProperty* FindFaceField(const FString& Key)
	{
		for (TFieldIterator<FProperty> It(FAcUiThemeFaces::StaticStruct()); It; ++It)
		{
			if (JsonKey(**It).Equals(Key, ESearchCase::CaseSensitive))
			{
				return *It;
			}
		}
		return nullptr;
	}

	/** One `face` field's value: a face id for a string field, a size scale for a number field. */
	void ReadFaceField(const FThemeLayer& Layer, FProperty& Property, const FString& Token,
		const TSharedPtr<FJsonValue>& Field, FAcUiResolvedTheme& Theme)
	{
		void* Target = Property.ContainerPtrToValuePtr<void>(&Theme.Refs.Face);
		if (FStrProperty* String = CastField<FStrProperty>(&Property))
		{
			FString FaceId;
			if (!Field.IsValid() || !Field->TryGetString(FaceId) || Field->Type != EJson::String)
			{
				RejectFace(Layer, Token, TEXT("<not a string>"), TEXT("not a string"), Theme);
			}
			else if (!AcUiThemeFonts::IsFaceAllowed(SlotForFaceField(Property), FaceId))
			{
				RejectFace(Layer, Token, FaceId, FString::Printf(TEXT("not a face for this slot (allowed: %s)"),
					*AcUiThemeFonts::DescribeFacesFor(SlotForFaceField(Property))), Theme);
			}
			else
			{
				String->SetPropertyValue(Target, FaceId);
				Theme.FaceSources.Add(FName(*Token), Layer.Label);
			}
		}
		else if (FFloatProperty* Number = CastField<FFloatProperty>(&Property))
		{
			double Scale = 0.0;
			if (!Field.IsValid() || Field->Type != EJson::Number || !Field->TryGetNumber(Scale))
			{
				RejectFace(Layer, Token, TEXT("<not a number>"), TEXT("not a number"), Theme);
			}
			else if (Scale < MinSizeScale || Scale > MaxSizeScale)
			{
				RejectFace(Layer, Token, FString::SanitizeFloat(Scale),
					FString::Printf(TEXT("outside %.1f to %.1f"), MinSizeScale, MaxSizeScale), Theme);
			}
			else
			{
				Number->SetPropertyValue(Target, static_cast<float>(Scale));
				Theme.FaceSources.Add(FName(*Token), Layer.Label);
			}
		}
	}

	/**
	 * The `face` group: plain strings (a face id) and numbers (a size scale), with no contrast
	 * variant. A bad value keeps the value beneath it, as a bad colour reference does.
	 */
	void ReadFaceGroup(const FThemeLayer& Layer, const TSharedPtr<FJsonValue>& Value, FAcUiResolvedTheme& Theme)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!Value.IsValid() || !Value->TryGetObject(Object))
		{
			UE_LOG(LogAcUi, Warning, TEXT("Theme: %s group '%s' ignored: not an object"), *Layer.Label, FaceGroupKey);
			return;
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*Object)->Values)
		{
			const FString Token = FString::Printf(TEXT("%s.%s"), FaceGroupKey, *Pair.Key);
			FProperty* Property = FindFaceField(Pair.Key);
			if (Property == nullptr)
			{
				LogUnknownKey(Layer, Token, TEXT("unknown key"));
				continue;
			}
			ReadFaceField(Layer, *Property, Token, Pair.Value, Theme);
		}
	}

	/**
	 * Read one overlay over Theme.Refs, through the same checks as the theme file: its colours
	 * (an empty variant sets nothing) and its face fields (a number field's value is a decimal).
	 */
	void ReadOverlay(const UAcUiThemeOverlay& Overlay, const TMap<FString, FColor>& Palette, FAcUiResolvedTheme& Theme)
	{
		FThemeLayer Layer;
		Layer.Label = Overlay.GetPathName();
		Layer.RejectTag = FString::Printf(TEXT(" [%s]"), *Layer.Label);
		Layer.Version = Overlay.SchemaVersion;
		Theme.Overlays.Add(Layer.Label);
		if (Layer.Version < 1)
		{
			UE_LOG(LogAcUi, Warning, TEXT("Theme: overlay %s has schema version %d; it needs 1 or more and is left out"),
				*Layer.Label, Layer.Version);
			Theme.Rejected.Add(FString::Printf(TEXT("%s: schema version %d"), *Layer.Label, Layer.Version));
			return;
		}
		if (Layer.Version > AcUiTheme::SchemaVersion)
		{
			UE_LOG(LogAcUi, Display, TEXT("Theme: overlay %s is schema version %d; this build reads version %d and "
				"loads the tokens it knows"), *Layer.Label, Layer.Version, AcUiTheme::SchemaVersion);
		}
		const TArray<FThemeField>& Fields = GetFields();
		for (const TPair<FName, FAcUiThemeOverlayColor>& Pair : Overlay.Colors)
		{
			const FThemeField* Field = Fields.FindByPredicate([&Pair](const FThemeField& Entry)
				{ return Entry.Token == Pair.Key; });
			if (Field == nullptr)
			{
				LogUnknownKey(Layer, Pair.Key.ToString(), TEXT("unknown token"));
				continue;
			}
			FAcUiThemeColor& Target = FieldValue(Theme.Refs, *Field);
			FAcUiTokenSources& Sources = Theme.ColorSources.FindOrAdd(Field->Token);
			if (!Pair.Value.Normal.IsEmpty())
			{
				ReadVariant(Layer, *Field, NormalKey, MakeShared<FJsonValueString>(Pair.Value.Normal), Palette,
					Target.Normal, Sources.Normal, Theme);
			}
			if (!Pair.Value.HighContrast.IsEmpty())
			{
				ReadVariant(Layer, *Field, HighContrastKey, MakeShared<FJsonValueString>(Pair.Value.HighContrast),
					Palette, Target.HighContrast, Sources.HighContrast, Theme);
			}
		}
		const FString FacePrefix = FString::Printf(TEXT("%s."), FaceGroupKey);
		for (const TPair<FName, FString>& Pair : Overlay.Faces)
		{
			const FString Token = Pair.Key.ToString();
			FProperty* Property = Token.StartsWith(FacePrefix, ESearchCase::IgnoreCase)
				? FindFaceField(Token.RightChop(FacePrefix.Len())) : nullptr;
			if (Property == nullptr)
			{
				LogUnknownKey(Layer, Token, TEXT("unknown key"));
				continue;
			}
			const FString CanonicalToken = FacePrefix + JsonKey(*Property);
			// A size scale is written as a number; anything else is rejected as not one.
			const FString Text = Pair.Value.TrimStartAndEnd();
			const TSharedPtr<FJsonValue> Value = CastField<FFloatProperty>(Property) != nullptr &&
				!Text.IsEmpty() && FCString::IsNumeric(*Text)
				? StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueNumber>(FCString::Atod(*Text)))
				: StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueString>(Pair.Value));
			ReadFaceField(Layer, *Property, CanonicalToken, Value, Theme);
		}
	}

	/** Every token's and face field's source: the built-in value. */
	void ResetSources(FAcUiResolvedTheme& Theme)
	{
		Theme.ColorSources.Reset();
		for (const FThemeField& Field : GetFields())
		{
			Theme.ColorSources.Add(Field.Token, FAcUiTokenSources{BuiltInSource, BuiltInSource});
		}
		Theme.FaceSources.Reset();
		for (TFieldIterator<FProperty> It(FAcUiThemeFaces::StaticStruct()); It; ++It)
		{
			Theme.FaceSources.Add(FName(*FString::Printf(TEXT("%s.%s"), FaceGroupKey, *JsonKey(**It))), BuiltInSource);
		}
	}

	/** Read the file's groups into Theme.Refs; false when the header rejects the whole file. */
	bool ReadThemeDocument(const FString& ThemeJson, const FString& FileLabel,
		const TMap<FString, FColor>& Palette, FAcUiResolvedTheme& Theme)
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ThemeJson);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			UE_LOG(LogAcUi, Warning, TEXT("Theme: %s is not a JSON object; using the built-in theme"), *FileLabel);
			return false;
		}
		FString Schema;
		int32 Version = 0;
		if (!Root->TryGetStringField(TEXT("schema"), Schema) || Schema != AcUiTheme::SchemaName ||
			!Root->TryGetNumberField(TEXT("version"), Version) || Version < 1)
		{
			UE_LOG(LogAcUi, Warning, TEXT("Theme: %s is not a '%s' document with a version of 1 or more; "
				"using the built-in theme"), *FileLabel, AcUiTheme::SchemaName);
			return false;
		}
		Theme.FileVersion = Version;
		FThemeLayer Layer;
		Layer.Label = FileLabel;
		Layer.Version = Version;
		if (Version > AcUiTheme::SchemaVersion)
		{
			UE_LOG(LogAcUi, Display, TEXT("Theme: %s is schema version %d; this build reads version %d and "
				"loads the keys it knows"), *FileLabel, Version, AcUiTheme::SchemaVersion);
		}
		const TArray<FThemeField>& Fields = GetFields();
		for (const TPair<FString, TSharedPtr<FJsonValue>>& GroupPair : Root->Values)
		{
			if (GroupPair.Key == TEXT("schema") || GroupPair.Key == TEXT("version"))
			{
				continue;
			}
			if (GroupPair.Key.Equals(FaceGroupKey, ESearchCase::CaseSensitive))
			{
				ReadFaceGroup(Layer, GroupPair.Value, Theme);
				continue;
			}
			const TSharedPtr<FJsonObject>* GroupObject = nullptr;
			const bool bKnownGroup = Fields.ContainsByPredicate([&GroupPair](const FThemeField& Field)
				{ return Field.GroupKey.Equals(GroupPair.Key, ESearchCase::CaseSensitive); });
			if (!bKnownGroup)
			{
				LogUnknownKey(Layer, GroupPair.Key, TEXT("unknown group"));
				continue;
			}
			if (!GroupPair.Value.IsValid() || !GroupPair.Value->TryGetObject(GroupObject))
			{
				UE_LOG(LogAcUi, Warning, TEXT("Theme: %s group '%s' ignored: not an object"), *FileLabel,
					*GroupPair.Key);
				continue;
			}
			for (const TPair<FString, TSharedPtr<FJsonValue>>& FieldPair : (*GroupObject)->Values)
			{
				const FThemeField* Field = Fields.FindByPredicate([&GroupPair, &FieldPair](const FThemeField& Entry)
				{
					return Entry.GroupKey.Equals(GroupPair.Key, ESearchCase::CaseSensitive) &&
						Entry.FieldKey.Equals(FieldPair.Key, ESearchCase::CaseSensitive);
				});
				if (Field == nullptr)
				{
					LogUnknownKey(Layer, GroupPair.Key + TEXT(".") + FieldPair.Key, TEXT("unknown key"));
					continue;
				}
				ReadField(Layer, *Field, FieldPair.Value, Palette, Theme);
			}
		}
		return true;
	}

	FString ThemeDirectory()
	{
		return FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Mattekar/UI/Theme"));
	}

	FString ToSrgbHex(const FLinearColor& Color)
	{
		const FColor Srgb = Color.ToFColor(true);
		return FString::Printf(TEXT("#%02x%02x%02x%02x"), Srgb.R, Srgb.G, Srgb.B, Srgb.A);
	}

	/** The snapshot every widget paints from: GAppliedTheme with ac.Ui.PanelOpacity applied. */
	TSharedPtr<const FAcUiResolvedTheme> GCurrentTheme;
	/** The theme last loaded or applied, before the console override. */
	TSharedPtr<const FAcUiResolvedTheme> GAppliedTheme;
	/** Each live snapshot the override derived, with the theme it overrides. */
	TArray<TPair<TWeakPtr<const FAcUiResolvedTheme>, TSharedRef<const FAcUiResolvedTheme>>> GDerivedThemes;

	/** The theme a snapshot the override derived came from, or the snapshot itself. */
	TSharedRef<const FAcUiResolvedTheme> BaseOf(const TSharedRef<const FAcUiResolvedTheme>& Theme)
	{
		for (const TPair<TWeakPtr<const FAcUiResolvedTheme>, TSharedRef<const FAcUiResolvedTheme>>& Entry : GDerivedThemes)
		{
			if (Entry.Key.HasSameObject(&Theme.Get()))
			{
				return Entry.Value;
			}
		}
		return Theme;
	}

	void OnPanelOpacityChanged(IConsoleVariable* Variable)
	{
		(void)Variable;
		// Before the first theme load there is nothing painted; the load reads the value.
		if (GAppliedTheme.IsValid())
		{
			AcUiTheme::Apply(GAppliedTheme.ToSharedRef());
		}
	}

	TAutoConsoleVariable<float> CVarPanelOpacity(
		TEXT("ac.Ui.PanelOpacity"),
		-1.0f,
		TEXT("Alpha (0 to 1) of the framed panel fill (color.panel) in both contrast variants, repainted at once. "
			"Negative (the default): the theme's own alpha."),
		FConsoleVariableDelegate::CreateStatic(&OnPanelOpacityChanged),
		ECVF_Default);

	void OnStyleChanged(IConsoleVariable* Variable)
	{
		(void)Variable;
		if (GAppliedTheme.IsValid())
		{
			AcUiTheme::Reload();
		}
	}

	/** #7636: a developer's switch over the player's interface theme, for captures (AcUiPresentation::GetUiStyle). */
	TAutoConsoleVariable<int32> CVarUiStyle(
		TEXT("ac.Ui.Style"),
		-1,
		TEXT("Forces the interface theme over the player's setting, repainted at once: 0 Mattekar, 1 Colorful, "
			"2 Classic. Negative (the default): the player's own theme (Settings > Interface)."),
		FConsoleVariableDelegate::CreateStatic(&OnStyleChanged),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarUiThemes(
		TEXT("ac.Ui.Themes"),
		-1,
		TEXT("Offers the interface themes (the picker, the Settings row, any theme but Mattekar), repainted at once: "
			"0 off, 1 on. Negative (the default): on for development builds and the test channel, off for beta and stable."),
		FConsoleVariableDelegate::CreateStatic(&OnStyleChanged),
		ECVF_Default);

	/** The style's document key (theme.<key>.json), or null for the shipped look. */
	const TCHAR* StyleFileKey(EAcUiStyle Style)
	{
		switch (Style)
		{
		case EAcUiStyle::Colorful: return TEXT("colorful");
		case EAcUiStyle::Classic: return TEXT("classic");
		default: return nullptr;
		}
	}

	/** ac.Ui.PanelOpacity, read by name: negative (the theme's own alpha) while it is not registered. */
	float PanelOpacity()
	{
		// Not CVarPanelOpacity itself: a Live Coding patch that moves this file to another unity
		// blob gets its own copy of that object, never constructed (Live++ skips initializers the
		// original already ran), and a UMG CDO constructor reaches here while reinstancing (#2747).
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.PanelOpacity"));
		return Variable ? Variable->GetFloat() : -1.0f;
	}

	/** Theme with ac.Ui.PanelOpacity applied: itself while the variable is unset. */
	TSharedRef<const FAcUiResolvedTheme> WithPanelOpacity(const TSharedRef<const FAcUiResolvedTheme>& Theme)
	{
		const float Opacity = PanelOpacity();
		if (Opacity < 0.0f)
		{
			return Theme;
		}
		const TSharedRef<FAcUiResolvedTheme> Derived = MakeShared<FAcUiResolvedTheme>(*Theme);
		GDerivedThemes.RemoveAll([](const TPair<TWeakPtr<const FAcUiResolvedTheme>,
			TSharedRef<const FAcUiResolvedTheme>>& Entry) { return !Entry.Key.IsValid(); });
		GDerivedThemes.Emplace(TWeakPtr<const FAcUiResolvedTheme>(Derived), Theme);
		if (FAcUiResolvedColor* Panel = Derived->Colors.Find(TEXT("color.panel")))
		{
			Panel->Normal.A = FMath::Min(Opacity, 1.0f);
			Panel->HighContrast.A = Panel->Normal.A;
		}
		return Derived;
	}

	void EnsureTheme()
	{
		if (!GCurrentTheme.IsValid())
		{
			GAppliedTheme = AcUiTheme::LoadFromDisk();
			GCurrentTheme = WithPanelOpacity(GAppliedTheme.ToSharedRef());
		}
	}
}

const FLinearColor* FAcUiResolvedTheme::Find(FName Token, bool bHighContrast) const
{
	const FAcUiResolvedColor* Found = Colors.Find(Token);
	return Found == nullptr ? nullptr : (bHighContrast ? &Found->HighContrast : &Found->Normal);
}

FLinearColor FAcUiResolvedTheme::Get(FName Token, bool bHighContrast) const
{
	if (const FLinearColor* Found = Find(Token, bHighContrast))
	{
		return *Found;
	}
	ensureMsgf(false, TEXT("Theme: no token '%s'"), *Token.ToString());
	return FLinearColor(1.0f, 0.0f, 1.0f, 1.0f);
}

namespace AcUiTheme
{
	const TArray<FName>& GetTokens()
	{
		static const TArray<FName> Tokens = []()
		{
			TArray<FName> Result;
			for (const FThemeField& Field : GetFields())
			{
				Result.Add(Field.Token);
			}
			return Result;
		}();
		return Tokens;
	}

	bool ResolveReference(const FString& Reference, const TMap<FString, FColor>& Palette,
		FLinearColor& OutLinear, FString& OutReason)
	{
		OutReason.Reset();
		FString Base = Reference;
		FString AlphaText;
		const bool bHasAlpha = Reference.Split(TEXT("@"), &Base, &AlphaText);
		float Alpha = 1.0f;
		if (bHasAlpha && !ParseAlpha(AlphaText, Alpha))
		{
			OutReason = TEXT("the alpha after '@' must be a decimal from 0 to 1");
			return false;
		}
		FColor Srgb;
		if (Base.StartsWith(TEXT("#")))
		{
			if (!ParseHexColor(Base, Srgb))
			{
				OutReason = TEXT("malformed hex: expected #rrggbb or #rrggbbaa");
				return false;
			}
		}
		else if (!IsPaletteName(Base))
		{
			OutReason = TEXT("not a hex colour or a palette name");
			return false;
		}
		else if (const FColor* Named = Palette.Find(Base))
		{
			Srgb = *Named;
		}
		else
		{
			OutReason = FString::Printf(TEXT("unknown palette name '%s'"), *Base);
			return false;
		}
		// The one sRGB -> linear conversion: FLinearColor(FColor) reads the sRGB table.
		OutLinear = FLinearColor(Srgb);
		if (bHasAlpha)
		{
			OutLinear.A = Alpha;
		}
		return true;
	}

	bool ParsePalette(const FString& PaletteJson, TMap<FString, FColor>& OutPalette, FString& OutError)
	{
		OutPalette.Reset();
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(PaletteJson);
		FString Schema;
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() ||
			!Root->TryGetStringField(TEXT("schema"), Schema) || Schema != PaletteSchemaName)
		{
			OutError = FString::Printf(TEXT("not a '%s' document"), PaletteSchemaName);
			return false;
		}
		for (const TCHAR* ListName : {TEXT("colors"), TEXT("tints")})
		{
			const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
			if (!Root->TryGetArrayField(ListName, Entries))
			{
				continue;
			}
			for (const TSharedPtr<FJsonValue>& Entry : *Entries)
			{
				const TSharedPtr<FJsonObject>* Object = nullptr;
				FString Name;
				FString Hex;
				FColor Srgb;
				if (Entry.IsValid() && Entry->TryGetObject(Object) &&
					(*Object)->TryGetStringField(TEXT("name"), Name) &&
					(*Object)->TryGetStringField(TEXT("hex"), Hex) &&
					IsPaletteName(Name) && ParseHexColor(Hex, Srgb))
				{
					OutPalette.Add(Name, Srgb);
				}
			}
		}
		return true;
	}

	TSharedRef<const FAcUiResolvedTheme> Resolve(const FString& ThemeJson, const FString& PaletteJson,
		const FString& Source)
	{
		return Resolve(ThemeJson, PaletteJson, Source, TConstArrayView<const UAcUiThemeOverlay*>());
	}

	TSharedRef<const FAcUiResolvedTheme> Resolve(const FString& ThemeJson, const FString& PaletteJson,
		const FString& Source, TConstArrayView<const UAcUiThemeOverlay*> Overlays)
	{
		return Resolve(ThemeJson, PaletteJson, Source, Overlays, FString(), FString());
	}

	TSharedRef<const FAcUiResolvedTheme> Resolve(const FString& ThemeJson, const FString& PaletteJson,
		const FString& Source, TConstArrayView<const UAcUiThemeOverlay*> Overlays, const FString& StyleJson,
		const FString& StyleLabel)
	{
		const TSharedRef<FAcUiResolvedTheme> Theme = MakeShared<FAcUiResolvedTheme>();
		Theme->Source = Source;
		const FString FileLabel = FPaths::GetCleanFilename(Source);
		TMap<FString, FColor> Palette;
		FString PaletteError;
		if (!PaletteJson.IsEmpty() && !ParsePalette(PaletteJson, Palette, PaletteError))
		{
			UE_LOG(LogAcUi, Warning, TEXT("Theme: palette for %s ignored: %s"), *FileLabel, *PaletteError);
		}
		ResetSources(*Theme);
		if (!ThemeJson.IsEmpty())
		{
			Theme->bFileLoaded = ReadThemeDocument(ThemeJson, FileLabel, Palette, *Theme);
			if (!Theme->bFileLoaded)
			{
				Theme->Refs = FAcUiThemeSchema();
				Theme->Rejected.Reset();
				Theme->FileVersion = 0;
				ResetSources(*Theme);
			}
		}
		// #7636: the UI style's own document (theme.<style>.json) over the shipped file, under any
		// overlay, so a mod still wins. Only the tokens it names change.
		if (!StyleJson.IsEmpty())
		{
			const int32 FileVersion = Theme->FileVersion;
			ReadThemeDocument(StyleJson, StyleLabel, Palette, *Theme);
			Theme->FileVersion = FileVersion;
		}
		// Each overlay over the file (ADR 0046 Contracts), the last valid value winning per token and variant.
		for (const UAcUiThemeOverlay* Overlay : Overlays)
		{
			if (Overlay != nullptr)
			{
				ReadOverlay(*Overlay, Palette, *Theme);
			}
		}
		for (const FThemeField& Field : GetFields())
		{
			const FAcUiThemeColor& Refs = FieldValue(Theme->Refs, Field);
			FAcUiResolvedColor& Resolved = Theme->Colors.Add(Field.Token);
			FString Reason;
			const bool bNormal = ResolveReference(Refs.Normal, Palette, Resolved.Normal, Reason);
			const bool bHigh = ResolveReference(Refs.HighContrast, Palette, Resolved.HighContrast, Reason);
			// Only a C++ default can fail here (file values were checked on read).
			ensureMsgf(bNormal && bHigh, TEXT("Theme: built-in %s does not resolve: %s"),
				*Field.Token.ToString(), *Reason);
		}
		// A shortfall an overlay causes is a warning, never a rejection (ADR 0046 Contracts).
		if (Theme->Overlays.Num() > 0)
		{
			// The overlay a token's variant won from, or null when it did not come from one.
			const auto OverlaySource = [&Theme](FName Token, bool bHighContrast) -> const FString*
			{
				const FAcUiTokenSources* Sources = Theme->ColorSources.Find(Token);
				const FString* Winner = Sources == nullptr ? nullptr
					: (bHighContrast ? &Sources->HighContrast : &Sources->Normal);
				return Winner != nullptr && Theme->Overlays.Contains(*Winner) ? Winner : nullptr;
			};
			for (const AcUiThemeLegibility::FShortfall& Shortfall : AcUiThemeLegibility::Find(*Theme))
			{
				TArray<FString> Blamed;
				for (const FName Token : {Shortfall.Foreground, Shortfall.Ground, Shortfall.Base})
				{
					if (const FString* Overlay = Token.IsNone() ? nullptr : OverlaySource(Token, Shortfall.bHighContrast))
					{
						Blamed.AddUnique(*Overlay);
					}
				}
				if (Blamed.Num() == 0)
				{
					continue;
				}
				const FString Warning = FString::Printf(TEXT("%s [%s]"), *AcUiThemeLegibility::Describe(Shortfall),
					*FString::Join(Blamed, TEXT(", ")));
				UE_LOG(LogAcUi, Warning, TEXT("Theme: legibility: %s; kept (a warning, not a rejection)"), *Warning);
				Theme->Warnings.Add(Warning);
			}
		}
		return Theme;
	}

	TSharedRef<const FAcUiResolvedTheme> LoadFromDisk()
	{
		return LoadFromDisk(GetStyle());
	}

	TSharedRef<const FAcUiResolvedTheme> LoadFromDisk(EAcUiStyle Style)
	{
		// Read through the project-relative path, as the staged character catalog is
		// (AcCharacterDomain); the absolute form is only a label for logs and the dump.
		const FString Directory = ThemeDirectory();
		const FString ThemePath = FPaths::Combine(Directory, TEXT("theme.json"));
		const FString PalettePath = FPaths::Combine(Directory, TEXT("codex_palette.json"));
		const FString ThemeLabel = FPaths::ConvertRelativePathToFull(ThemePath);
		FString ThemeJson;
		FString PaletteJson;
		if (!FFileHelper::LoadFileToString(ThemeJson, *ThemePath))
		{
			UE_LOG(LogAcUi, Warning, TEXT("Theme: %s not found; using the built-in theme"), *ThemeLabel);
			ThemeJson.Reset();
		}
		if (!FFileHelper::LoadFileToString(PaletteJson, *PalettePath))
		{
			UE_LOG(LogAcUi, Warning, TEXT("Theme: %s not found; palette names will not resolve"),
				*FPaths::ConvertRelativePathToFull(PalettePath));
			PaletteJson.Reset();
		}
		// The overlays the last load point loaded: resolving never loads an asset.
		const TArray<const UAcUiThemeOverlay*> Overlays = AcUiThemeOverlays::Get();
		FString StyleJson;
		FString StyleLabel;
		if (const TCHAR* StyleName = StyleFileKey(Style))
		{
			StyleLabel = FString::Printf(TEXT("theme.%s.json"), StyleName);
			if (!FFileHelper::LoadFileToString(StyleJson, *FPaths::Combine(Directory, StyleLabel)))
			{
				UE_LOG(LogAcUi, Warning, TEXT("Theme: %s not found; the style keeps the shipped colours"), *StyleLabel);
				StyleJson.Reset();
			}
		}
		const TSharedRef<const FAcUiResolvedTheme> Theme = Resolve(ThemeJson, PaletteJson,
			ThemeJson.IsEmpty() ? FString(BuiltInSource) : ThemeLabel, Overlays, StyleJson, StyleLabel);
		if (AcUiThemeOverlays::GetLoadProblems().Num() > 0)
		{
			// Still private to this call: a listed overlay that did not load is tagged as a rejection.
			ConstCastSharedRef<FAcUiResolvedTheme>(Theme)->Rejected.Append(AcUiThemeOverlays::GetLoadProblems());
		}
		AcUiThemeFonts::PrepareFaces(Theme->Refs.Face, Theme->Source);
		return Theme;
	}

	TSharedRef<const FAcUiResolvedTheme> GetShared()
	{
		EnsureTheme();
		return GCurrentTheme.ToSharedRef();
	}

	const FAcUiResolvedTheme& Get()
	{
		EnsureTheme();
		return *GCurrentTheme;
	}

	void Apply(const TSharedRef<const FAcUiResolvedTheme>& Theme)
	{
		// Hold the previous snapshot: legacy text colours are matched against it.
		const TSharedRef<const FAcUiResolvedTheme> Previous = GetShared();
		// A snapshot the override derived (GetShared() while it is set) re-applies its base,
		// so clearing the variable later still restores the theme's own alpha.
		GAppliedTheme = BaseOf(Theme);
		GCurrentTheme = WithPanelOpacity(GAppliedTheme.ToSharedRef());
		const bool bHighContrast = AcUiPresentation::IsHighContrast();
		AcTextStyle::RefreshPresentation(Previous, bHighContrast);
	}

	void Reload()
	{
		// The explicit load point for overlays (ADR 0046 P3): they load here, never while painting.
		AcUiThemeOverlays::Load();
		Apply(LoadFromDisk());
	}

	TOptional<EAcUiStyle> GetForcedStyle()
	{
		// Read here, in the file that declares it, never through a handle kept elsewhere (#1976).
		const int32 Forced = CVarUiStyle.GetValueOnGameThread();
		if (Forced < 0)
		{
			return {};
		}
		return Forced == 1 ? EAcUiStyle::Colorful : Forced == 2 ? EAcUiStyle::Classic : EAcUiStyle::Mattekar;
	}

	bool AreThemesOnByDefault(bool bInstalled, const FString& Channel)
	{
		return !bInstalled || Channel.Equals(TEXT("test"), ESearchCase::CaseSensitive);
	}

	bool AreThemesEnabled()
	{
		const int32 Value = CVarUiThemes.GetValueOnGameThread();
		if (Value >= 0)
		{
			return Value != 0;
		}
		const TOptional<FAcInstallRelease>& Release = AcInstallRelease::Current();
		return AreThemesOnByDefault(Release.IsSet(), Release.IsSet() ? Release->Channel : FString());
	}

	EAcUiStyle GetStyle()
	{
		return AcUiPresentation::GetUiStyle();
	}

	void LoadAtStartup()
	{
		if (IsRunningCommandlet() || IsRunningDedicatedServer())
		{
			return;
		}
		Reload();
	}

	TSharedRef<FJsonObject> ToJson(const FAcUiResolvedTheme& Theme)
	{
		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("schema"), SchemaName);
		Json->SetNumberField(TEXT("schema_version"), SchemaVersion);
		Json->SetStringField(TEXT("source"), Theme.Source);
		Json->SetBoolField(TEXT("file_loaded"), Theme.bFileLoaded);
		Json->SetNumberField(TEXT("file_version"), Theme.FileVersion);
		TArray<TSharedPtr<FJsonValue>> Rejected;
		for (const FString& Entry : Theme.Rejected)
		{
			Rejected.Add(MakeShared<FJsonValueString>(Entry));
		}
		Json->SetArrayField(TEXT("rejected"), Rejected);
		const auto Strings = [](const TArray<FString>& Values)
		{
			TArray<TSharedPtr<FJsonValue>> Array;
			for (const FString& Value : Values)
			{
				Array.Add(MakeShared<FJsonValueString>(Value));
			}
			return Array;
		};
		Json->SetArrayField(TEXT("overlays"), Strings(Theme.Overlays));
		Json->SetArrayField(TEXT("warnings"), Strings(Theme.Warnings));
		Json->SetBoolField(TEXT("mods_enabled"), AcUiThemeOverlays::AreModsEnabled());
		const TSharedRef<FJsonObject> Tokens = MakeShared<FJsonObject>();
		for (const FThemeField& Field : GetFields())
		{
			const FAcUiThemeColor& Refs = FieldValue(Theme.Refs, Field);
			const FAcUiResolvedColor* Resolved = Theme.Colors.Find(Field.Token);
			if (Resolved == nullptr)
			{
				continue;
			}
			const FAcUiTokenSources* Sources = Theme.ColorSources.Find(Field.Token);
			auto Variant = [](const FString& Ref, const FLinearColor& Linear, const FString* Source)
			{
				const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("ref"), Ref);
				Entry->SetStringField(TEXT("srgb"), ToSrgbHex(Linear));
				// The layer the value won from: built-in, the theme file, or an overlay's path.
				Entry->SetStringField(TEXT("source"), Source != nullptr ? *Source : FString(BuiltInSource));
				return Entry;
			};
			const TSharedRef<FJsonObject> Token = MakeShared<FJsonObject>();
			Token->SetObjectField(NormalKey, Variant(Refs.Normal, Resolved->Normal,
				Sources != nullptr ? &Sources->Normal : nullptr));
			Token->SetObjectField(HighContrastKey, Variant(Refs.HighContrast, Resolved->HighContrast,
				Sources != nullptr ? &Sources->HighContrast : nullptr));
			Tokens->SetObjectField(Field.Token.ToString(), Token);
		}
		Json->SetObjectField(TEXT("tokens"), Tokens);
		// The `face` group: "<group>.<field>" -> its value, as the file writes it.
		const TSharedRef<FJsonObject> Faces = MakeShared<FJsonObject>();
		for (TFieldIterator<FProperty> It(FAcUiThemeFaces::StaticStruct()); It; ++It)
		{
			const FString Token = FString::Printf(TEXT("%s.%s"), FaceGroupKey, *JsonKey(**It));
			const void* Value = It->ContainerPtrToValuePtr<void>(&Theme.Refs.Face);
			if (const FStrProperty* String = CastField<FStrProperty>(*It))
			{
				Faces->SetStringField(Token, String->GetPropertyValue(Value));
			}
			else if (const FFloatProperty* Number = CastField<FFloatProperty>(*It))
			{
				Faces->SetNumberField(Token, Number->GetPropertyValue(Value));
			}
		}
		Json->SetObjectField(TEXT("faces"), Faces);
		const TSharedRef<FJsonObject> FaceSources = MakeShared<FJsonObject>();
		for (const TPair<FName, FString>& Pair : Theme.FaceSources)
		{
			FaceSources->SetStringField(Pair.Key.ToString(), Pair.Value);
		}
		Json->SetObjectField(TEXT("face_sources"), FaceSources);
		return Json;
	}
}
