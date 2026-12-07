#include "AcOlthoiWideRoomGeneratorPack.h"

#include "AcOlthoiWideRoomGeneratorLod.h"
#include "AcOlthoiWideRoomGeneratorMath.h"
#include "Dom/JsonValue.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Sum;
using AcOlthoiGeneratorMath::Max;

static const FString DungeonRoot(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/"));
static const FString Wide = DungeonRoot + TEXT("OlthoiWideRoomSpines/");

static TSharedPtr<FJsonValue> NumberArray(TConstArrayView<double> Values)
{
	TArray<TSharedPtr<FJsonValue>> Items;
	for (const double Value : Values) { Items.Add(MakeShared<FJsonValueNumber>(Value)); }
	return MakeShared<FJsonValueArray>(Items);
}

static TSharedPtr<FJsonValue> VectorValue(const FVector& Value)
{
	const double Items[3] = {Value.X, Value.Y, Value.Z};
	return NumberArray(Items);
}

TSharedPtr<FJsonObject> CopyObject(const FJsonObject& Source)
{
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	for (const TPair<UE::FSharedString, TSharedPtr<FJsonValue>>& Field : Source.Values)
	{
		Result->SetField(Field.Key.ToView(), Field.Value);
	}
	return Result;
}

// dict(piece, ...): a shallow copy whose nested parameters may then be updated without touching the manifest.
static TSharedPtr<FJsonObject> CopyPiece(const FJsonObject& Piece)
{
	const TSharedPtr<FJsonObject> Result = CopyObject(Piece);
	const TSharedPtr<FJsonObject>* Parameters = nullptr;
	if (Piece.TryGetObjectField(TEXT("parameters"), Parameters))
	{
		Result->SetObjectField(TEXT("parameters"), CopyObject(**Parameters));
	}
	return Result;
}

namespace
{
	/** saved_pieces' result dict: name -> piece, in insertion order. */
	struct FPieces
	{
		TArray<TPair<FString, TSharedPtr<FJsonObject>>> Items;
		TSharedPtr<FJsonObject> Find(const FString& Name) const
		{
			for (const TPair<FString, TSharedPtr<FJsonObject>>& Item : Items) { if (Item.Key == Name) { return Item.Value; } }
			return nullptr;
		}
		void Set(const FString& Name, const TSharedPtr<FJsonObject>& Piece)
		{
			for (TPair<FString, TSharedPtr<FJsonObject>>& Item : Items) { if (Item.Key == Name) { Item.Value = Piece; return; } }
			Items.Emplace(Name, Piece);
		}
	};
}

static TSharedPtr<FJsonObject> AssetPiece(const FString& Asset)
{
	const TSharedPtr<FJsonObject> Piece = MakeShared<FJsonObject>();
	Piece->SetStringField(TEXT("asset"), Asset);
	return Piece;
}

static bool SavedPieces(const FOwner& Owner, const FFitInputs& Inputs, TArray<TSharedPtr<FJsonValue>>& OutPieces, FString& OutError)
{
	FPieces Result;
	const FString& Group = Owner.ReuseGroup;
	const TSharedPtr<FJsonObject>* Manifest = nullptr;
	if (!Group.IsEmpty())
	{
		if (!Inputs.Groups->TryGetObjectField(Group, Manifest)) { OutError = TEXT("unknown hive group"); return false; }
		for (const TSharedPtr<FJsonValue>& Value : (*Manifest)->GetArrayField(TEXT("pieces")))
		{
			const FJsonObject& Piece = *Value->AsObject();
			const FString Finish = Piece.GetStringField(TEXT("finish"));
			if (Finish == TEXT("ground") || Finish == TEXT("crown")) { continue; }
			const FString Name = Piece.GetStringField(TEXT("name"));
			const TSharedPtr<FJsonObject> Copy = CopyPiece(Piece);
			Copy->SetStringField(TEXT("asset"), DungeonRoot + TEXT("OlthoiHive/SM_") + Name);
			Result.Set(Name, Copy);
			if (Owner.BankGelSeat && Finish == TEXT("gel") && (Name.EndsWith(TEXT("Bridge")) || Name.EndsWith(TEXT("ContactGel"))))
			{
				// The film shares its base piece's parameters dict, so the hive glow below reaches both.
				const TSharedPtr<FJsonObject>* Parameters = nullptr;
				if (!Copy->TryGetObjectField(TEXT("parameters"), Parameters)) { OutError = TEXT("gel piece without parameters"); return false; }
				const TSharedPtr<FJsonObject> Film = AssetPiece(DungeonRoot + TEXT("OlthoiHive/SM_") + Name);
				Film->SetStringField(TEXT("material"), Wide + TEXT("M_wall_gel_film"));
				Film->SetObjectField(TEXT("parameters"), *Parameters);
				Film->SetBoolField(TEXT("gel_film"), true);
				Film->SetBoolField(TEXT("no_shadow"), true);
				Result.Set(Name + TEXT("_film"), Film);
			}
			if (Finish == TEXT("wall") || Finish == TEXT("join") || Finish == TEXT("lower"))
			{
				Copy->SetStringField(TEXT("material"), Wide + TEXT("M_") + Group + TEXT("_") + Finish);
			}
		}
		if (Group.StartsWith(TEXT("Corner")) && !Group.EndsWith(TEXT("Roof")))
		{
			const FString Name = Group == TEXT("CornerB") ? FString(TEXT("bank_roots")) : TEXT("bank_roots_") + Group;
			const TSharedPtr<FJsonObject> Piece = AssetPiece(DungeonRoot + TEXT("OlthoiGallery/SM_") + Name);
			Piece->SetBoolField(TEXT("motion"), true);
			if (Owner.BankGelSeat) { Piece->SetStringField(TEXT("material"), Wide + TEXT("M_bank_gel")); }
			Result.Set(Name, Piece);
		}
		if ((Group == TEXT("CornerARoof") || Group == TEXT("CornerCRoof")) && Owner.Spines.IsEmpty())
		{
			const FString Name = TEXT("spine_") + Group.LeftChop(4);
			Result.Set(Name, AssetPiece(DungeonRoot + TEXT("OlthoiCeiling/SM_") + Name));
		}
	}
	if (Owner.bCentralRoof || Owner.GillMount)
	{
		for (const TCHAR* Name : {TEXT("Gills2_shell"), TEXT("Gills2_membrane")})
		{
			const TSharedPtr<FJsonObject> Piece = MakeShared<FJsonObject>();
			if (Owner.GillMount)
			{
				const FGillMount& Mount = *Owner.GillMount;
				Piece->SetField(TEXT("translation"), VectorValue(Mount.Translation));
				const double Rotation[4] = {Mount.Rotation.X, Mount.Rotation.Y, Mount.Rotation.Z, Mount.Rotation.W};
				Piece->SetField(TEXT("rotation"), NumberArray(Rotation));
				Piece->SetNumberField(TEXT("scale"), Mount.Scale);
			}
			Piece->SetStringField(TEXT("asset"), DungeonRoot + TEXT("OlthoiCeiling/SM_") + Name);
			Piece->SetBoolField(TEXT("motion"), FString(Name).EndsWith(TEXT("membrane")));
			if (Owner.bSanctuaryCanopy && Owner.GillMount && FString(Name) == TEXT("Gills2_shell"))
			{
				Piece->SetStringField(TEXT("material"), Wide + TEXT("M_canopy_spine"));
			}
			Result.Set(Name, Piece);
		}
	}
	for (int32 Index = 0; Index < Owner.SpineLights.Num(); ++Index)
	{
		const FSpineLight& Spec = Owner.SpineLights[Index];
		const FVector& N = Spec.Normal;
		const double Rotation[4] = {N.Z > -.99999 ? -N.Y : 1., N.Z > -.99999 ? N.X : 0., 0., N.Z > -.99999 ? 1. + N.Z : 0.};
		const double Squares[4] = {Rotation[0] * Rotation[0], Rotation[1] * Rotation[1], Rotation[2] * Rotation[2], Rotation[3] * Rotation[3]};
		const double Length = std::sqrt(Sum(Squares));
		const double Unit[4] = {Rotation[0] / Length, Rotation[1] / Length, Rotation[2] / Length, Rotation[3] / Length};
		for (const TCHAR* Name : {TEXT("root"), TEXT("membrane")})
		{
			const TSharedPtr<FJsonObject> Piece = AssetPiece(DungeonRoot + TEXT("OlthoiLightOrgan/SM_") + Name);
			Piece->SetField(TEXT("translation"), VectorValue(Spec.Point));
			Piece->SetField(TEXT("rotation"), NumberArray(Unit));
			Piece->SetNumberField(TEXT("scale"), Spec.Scale);
			if (FString(Name) == TEXT("membrane"))
			{
				Piece->SetBoolField(TEXT("no_shadow"), true);
				const TSharedPtr<FJsonObject> Parameters = MakeShared<FJsonObject>();
				Parameters->SetNumberField(TEXT("VeinGlow"), .65);
				const double Brightest = Max(Max(Spec.Colour.X, Spec.Colour.Y), Spec.Colour.Z);
				const double Tint[3] = {Spec.Colour.X / Brightest, Spec.Colour.Y / Brightest, Spec.Colour.Z / Brightest};
				Parameters->SetField(TEXT("VeinTint"), NumberArray(Tint));
				Piece->SetObjectField(TEXT("parameters"), Parameters);
			}
			Result.Set(FString::Printf(TEXT("SpineOrgan%d_%s"), Index, Name), Piece);
		}
	}
	if (Manifest)
	{
		for (const TSharedPtr<FJsonValue>& Value : (*Manifest)->GetArrayField(TEXT("lights")))
		{
			const FJsonObject& Light = *Value->AsObject();
			if (const TSharedPtr<FJsonObject> Piece = Result.Find(Light.GetStringField(TEXT("piece"))))
			{
				const TSharedPtr<FJsonObject>* Existing = nullptr;
				const TSharedPtr<FJsonObject> Parameters = Piece->TryGetObjectField(TEXT("parameters"), Existing) ? *Existing : MakeShared<FJsonObject>();
				Parameters->SetField(TEXT("HiveColour"), Light.TryGetField(TEXT("colour")));
				Parameters->SetNumberField(TEXT("HiveGlow"), 263.9 * Light.GetNumberField(TEXT("glow")));
				Piece->SetObjectField(TEXT("parameters"), Parameters);
			}
		}
	}
	for (const TPair<FString, TSharedPtr<FJsonObject>>& Item : Result.Items)
	{
		Item.Value->SetStringField(TEXT("name"), Item.Key);
		OutPieces.Add(MakeShared<FJsonValueObject>(Item.Value));
	}
	return true;
}

static TSharedPtr<FJsonObject> GelLight(const FVector& Position, const FVector& Colour, double Power, double Radius, double Source,
	double Specular)
{
	const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
	Entry->SetField(TEXT("position"), VectorValue(Position));
	Entry->SetField(TEXT("colour"), VectorValue(Colour));
	Entry->SetNumberField(TEXT("power"), Power);
	Entry->SetNumberField(TEXT("radius"), Radius);
	Entry->SetNumberField(TEXT("source"), Source);
	Entry->SetNumberField(TEXT("specular"), Specular);
	Entry->SetNumberField(TEXT("indirect"), 0.);
	return Entry;
}

// olthoi_room_kit.WALL_GEL_SEATS: local seats on the pooled gel, in the authored corner meshes' coordinates.
static const TPair<const TCHAR*, FVector> WallGelSeats[] = {
	{TEXT("CornerA_LowerBridge"), FVector(291.4, -437.4, 428.0)},
	{TEXT("CornerB_LowerBridge"), FVector(307.9, -431.1, 465.6)},
	{TEXT("CornerB_ContactGel"), FVector(-373.4, 122.9, 550.2)},
	{TEXT("CornerC_LowerBridge"), FVector(291.8, -437.2, 457.1)},
	{TEXT("CornerD_LowerBridge"), FVector(268.5, -434.1, 445.2)},
};

static TArray<TSharedPtr<FJsonValue>> Lights(const FOwner& Owner, const FFitInputs& Inputs)
{
	TArray<TSharedPtr<FJsonValue>> Result;
	const TSharedPtr<FJsonObject>* Manifest = nullptr;
	if (!Owner.ReuseGroup.IsEmpty() && Inputs.Groups->TryGetObjectField(Owner.ReuseGroup, Manifest))
	{
		for (const TSharedPtr<FJsonValue>& Value : (*Manifest)->GetArrayField(TEXT("lights")))
		{
			const FJsonObject& Light = *Value->AsObject();
			const TSharedPtr<FJsonValue> Target = Light.TryGetField(TEXT("target"));
			if (!(Light.GetNumberField(TEXT("strength")) > 0) || (Target && Target->Type != EJson::Null)) { continue; }
			const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetField(TEXT("position"), Light.TryGetField(TEXT("position")));
			Entry->SetField(TEXT("colour"), Light.TryGetField(TEXT("colour")));
			Entry->SetNumberField(TEXT("power"), 263.9 * Light.GetNumberField(TEXT("strength")));
			Entry->SetField(TEXT("radius"), Light.TryGetField(TEXT("radius")));
			Result.Add(MakeShared<FJsonValueObject>(Entry));
		}
		if (Owner.BankGelSeat)
		{
			Result.Add(MakeShared<FJsonValueObject>(GelLight(*Owner.BankGelSeat, FVector(.30, .40, .74), 180., 235., 16., .15)));
			for (const TSharedPtr<FJsonValue>& Value : (*Manifest)->GetArrayField(TEXT("pieces")))
			{
				const FString Name = Value->AsObject()->GetStringField(TEXT("name"));
				for (const TPair<const TCHAR*, FVector>& Seat : WallGelSeats)
				{
					if (Name == Seat.Key)
					{
						Result.Add(MakeShared<FJsonValueObject>(GelLight(Seat.Value, FVector(.29, .39, .70), 65., 155., 13., .14)));
					}
				}
			}
		}
	}
	if (Owner.bCentralRoof || Owner.GillMount)
	{
		const FVector Emitter = Owner.GillMount ? Owner.GillMount->Emitter : FVector(-51.7630534712, -108.121091334, 213.731533983);
		const double Scale = Owner.GillMount ? Owner.GillMount->Scale : 1.;
		const double Power = 315.9 * AcOlthoiGeneratorMath::Power(Scale, 2);
		const double Colour[3] = {.62, .53, .67};
		const TSharedPtr<FJsonObject> Spot = MakeShared<FJsonObject>();
		Spot->SetField(TEXT("position"), VectorValue(Emitter));
		Spot->SetField(TEXT("colour"), NumberArray(Colour));
		Spot->SetNumberField(TEXT("power"), Power);
		Spot->SetNumberField(TEXT("radius"), 1150.);
		Spot->SetBoolField(TEXT("spot"), true);
		const double Rotation[3] = {-90, 0, 0};
		Spot->SetField(TEXT("rotation"), NumberArray(Rotation));
		Spot->SetNumberField(TEXT("falloff"), 1.6);
		Spot->SetNumberField(TEXT("source"), 32. * Scale);
		Spot->SetNumberField(TEXT("length"), 160. * Scale);
		Spot->SetNumberField(TEXT("inner"), 45.);
		Spot->SetNumberField(TEXT("outer"), 75.);
		Result.Add(MakeShared<FJsonValueObject>(Spot));
		const TSharedPtr<FJsonObject> Fill = MakeShared<FJsonObject>();
		Fill->SetField(TEXT("position"), VectorValue(Emitter));
		Fill->SetField(TEXT("colour"), NumberArray(Colour));
		Fill->SetNumberField(TEXT("power"), Power * .8);
		Fill->SetNumberField(TEXT("radius"), 260. * Scale);
		Fill->SetBoolField(TEXT("shadow"), false);
		Fill->SetNumberField(TEXT("indirect"), 0.);
		Result.Add(MakeShared<FJsonValueObject>(Fill));
	}
	for (const FSpineLight& Spec : Owner.SpineLights)
	{
		const double Offset = Spec.EmitterOffset;
		const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetField(TEXT("position"), VectorValue(AddPoints(Spec.Point, ScalePoint(Spec.Normal, Offset))));
		Entry->SetField(TEXT("colour"), VectorValue(Spec.Colour));
		Entry->SetNumberField(TEXT("power"), Spec.Power);
		Entry->SetNumberField(TEXT("radius"), Spec.Reach);
		Entry->SetNumberField(TEXT("falloff"), Spec.Falloff);
		Entry->SetNumberField(TEXT("source"), 12.);
		Result.Add(MakeShared<FJsonValueObject>(Entry));
	}
	return Result;
}

bool PackRecord(const FOwner& Owner, const FFitInputs& Inputs, FPackedRecord& OutPacked, FString& OutError)
{
	OutPacked = FPackedRecord();
	TArray<TSharedPtr<FJsonValue>> Pieces;
	if (!SavedPieces(Owner, Inputs, Pieces, OutError)) { return false; }
	TArray<TPair<FString, const FLevels*>> Generated;
	for (const TPair<FString, FLevels>& Item : Owner.Groups.Items) { Generated.Emplace(Item.Key, &Item.Value); }
	for (const TPair<FString, FLevels>& Item : Owner.Spines.Items) { Generated.Emplace(TEXT("spine_") + Item.Key, &Item.Value); }
	if (!Owner.FloorFillet.IsEmpty()) { Generated.Emplace(TEXT("floor_fillet"), &Owner.FloorFillet); }
	for (const TPair<FString, FLevels>& Item : Owner.Growth.Items) { Generated.Emplace(Item.Key, &Item.Value); }
	for (const TPair<FString, const FLevels*>& Item : Generated)
	{
		const FString& Name = Item.Key;
		if (Name == TEXT("wall") && !Owner.ReuseGroup.IsEmpty()) { continue; }
		TArray<uint8> Raw;
		if (!EncodeLevels(*Item.Value, Raw)) { OutError = TEXT("Invalid wide-room mesh ") + Name; return false; }
		// Authored meshes placed rigidly keep the swap distances the recipe measured once.
		FString Authored;
		if (Name == TEXT("wall") && !Owner.WallSkin.IsEmpty()) { Authored = TEXT("swaps/wall_") + Owner.WallSkin; }
		else if (Name == TEXT("spine_jambs")) { Authored = TEXT("swaps/gallery/jambs"); }
		else if (Name == TEXT("spine_throat")) { Authored = TEXT("swaps/gallery/throat"); }
		TArray<double> Swaps;
		if (!Authored.IsEmpty())
		{
			const TSharedPtr<const TArray<double>> Known = Inputs.Recipe->FindDoubles(Authored);
			if (!Known) { OutError = TEXT("recipe swaps missing: ") + Authored; return false; }
			Swaps = *Known;
		}
		else if (Owner.bGalleryFallback)
		{
			// All LODs cover the same clipped planes. Their maximum normal
			// separation is bounded by the fitter's full relief envelope.
			const double Envelope = Name == TEXT("floor") ? 12. : Name == TEXT("wall") ? 10.5 : Name == TEXT("crown") ? 30. : -1.;
			if (Envelope < 0) { OutError = TEXT("gallery fallback piece without an envelope: ") + Name; return false; }
			const double Moves[3] = {Envelope, Envelope, Envelope};
			Swaps = SwapDistances(Moves);
		}
		else if (!LodPlan(*Item.Value, Swaps)) { OutError = TEXT("LOD plan failed for ") + Name; return false; }
		const bool bSpine = Name.StartsWith(TEXT("spine_"));
		FString Material = Name == TEXT("spine_ramp_mucus") ? Wide + TEXT("M_mucus")
			: Name.StartsWith(TEXT("spine_ramp_")) ? Wide + TEXT("M_chitin")
			: bSpine ? DungeonRoot + TEXT("OlthoiTunnel/M_floor") : Wide + TEXT("M_") + Name;
		const TSharedPtr<FJsonObject> Piece = MakeShared<FJsonObject>();
		Piece->SetStringField(TEXT("name"), Name);
		Piece->SetField(TEXT("swaps_cm"), NumberArray(Swaps));
		Piece->SetBoolField(TEXT("structure"), !bSpine);
		if (Name == TEXT("wall") && Owner.WallSkin == TEXT("back"))
		{
			const double Half = std::sqrt(.5);
			Material = Wide + TEXT("M_CornerB_wall");
			const double Translation[3] = {0, 1000, 0};
			const double Rotation[4] = {0, 0, -Half, Half};
			Piece->SetField(TEXT("translation"), NumberArray(Translation));
			Piece->SetField(TEXT("rotation"), NumberArray(Rotation));
		}
		if (Name == TEXT("floor_fillet"))
		{
			Material = Wide + TEXT("M_floor");
			Piece->SetBoolField(TEXT("structure"), false);
		}
		if (Owner.bSanctuaryCanopy && (Name == TEXT("spine_crown") || Name == TEXT("spine_throat") || Name == TEXT("spine_jambs")))
		{
			Material = Wide + TEXT("M_canopy_spine");
			if (Name == TEXT("spine_jambs"))
			{
				const TSharedPtr<FJsonObject> Parameters = MakeShared<FJsonObject>();
				Parameters->SetNumberField(TEXT("JambRise"), 1.);
				Piece->SetObjectField(TEXT("parameters"), Parameters);
			}
		}
		if (Owner.Growth.Contains(Name))
		{
			const FString Finish = Name == TEXT("growth_chitin") ? TEXT("chitin") : Name == TEXT("growth_film") ? TEXT("floor_film") : TEXT("floor_light");
			Material = Wide + TEXT("M_") + Finish;
			Piece->SetBoolField(TEXT("structure"), false);
			Piece->SetBoolField(TEXT("no_shadow"), Name != TEXT("growth_chitin"));
		}
		Piece->SetStringField(TEXT("material"), Material);
		OutPacked.Levels.Add(Piece.Get(), MakeShared<const TArray<uint8>, ESPMode::ThreadSafe>(MoveTemp(Raw)));
		Pieces.Add(MakeShared<FJsonValueObject>(Piece));
	}
	OutPacked.Record = MakeShared<FJsonObject>();
	OutPacked.Record->SetArrayField(TEXT("pieces"), Pieces);
	OutPacked.Record->SetArrayField(TEXT("lights"), Lights(Owner, Inputs));
	OutPacked.Record->SetBoolField(TEXT("replace_source"), !Owner.ReuseGroup.IsEmpty());
	OutPacked.Record->SetBoolField(TEXT("whole_room"), !Owner.Groups.IsEmpty() && !Owner.bGalleryFallback);
	if (Owner.bGalleryFallback) { OutPacked.Record->SetBoolField(TEXT("gallery_fallback"), true); }
	return true;
}

bool PackRouteRecord(const FOwner& Owner, const FFitInputs& Inputs, FPackedRecord& OutPacked, FString& OutError)
{
	OutPacked = FPackedRecord();
	TArray<TSharedPtr<FJsonValue>> Pieces;
	if (!SavedPieces(Owner, Inputs, Pieces, OutError)) { return false; }
	for (const TPair<FString, FLevels>& Item : Owner.Spines.Items)
	{
		const FString& Name = Item.Key;
		TArray<uint8> Raw;
		if (!EncodeLevels(Item.Value, Raw)) { OutError = TEXT("Invalid route mesh ") + Name; return false; }
		TArray<double> Swaps;
		if (Name == TEXT("jambs") || Name == TEXT("throat"))
		{
			// The donor's own plan: lod_plan of the unplaced risers and canopy, measured once by the recipe.
			const TSharedPtr<const TArray<double>> Known = Inputs.Recipe->FindDoubles(TEXT("swaps/gallery/") + Name);
			if (!Known) { OutError = TEXT("recipe swaps missing: gallery ") + Name; return false; }
			Swaps = *Known;
		}
		else if (const TArray<double>* Planned = Owner.SpineSwaps.Find(Name)) { Swaps = *Planned; }
		else { OutError = TEXT("route spine without a LOD plan: ") + Name; return false; }
		const bool bCanopy = Name == TEXT("crown") || Name == TEXT("rise") || Name == TEXT("throat");
		const TSharedPtr<FJsonObject> Piece = MakeShared<FJsonObject>();
		Piece->SetStringField(TEXT("name"), TEXT("spine_") + Name);
		Piece->SetStringField(TEXT("material"), bCanopy ? Wide + TEXT("M_canopy_spine") : DungeonRoot + TEXT("OlthoiTunnel/M_floor"));
		Piece->SetField(TEXT("swaps_cm"), NumberArray(Swaps));
		Piece->SetBoolField(TEXT("structure"), false);
		OutPacked.Levels.Add(Piece.Get(), MakeShared<const TArray<uint8>, ESPMode::ThreadSafe>(MoveTemp(Raw)));
		Pieces.Add(MakeShared<FJsonValueObject>(Piece));
	}
	OutPacked.Record = MakeShared<FJsonObject>();
	OutPacked.Record->SetArrayField(TEXT("pieces"), Pieces);
	OutPacked.Record->SetArrayField(TEXT("lights"), Lights(Owner, Inputs));
	OutPacked.Record->SetBoolField(TEXT("whole_room"), false);
	OutPacked.Record->SetBoolField(TEXT("replace_source"), false);
	return true;
}

// olthoi_bridge_hall.MATERIALS.
static bool BridgeMaterial(const FString& Name, FString& OutMaterial)
{
	static const TPair<const TCHAR*, const TCHAR*> Materials[] = {
		{TEXT("floor"), TEXT("OlthoiWideRoomSpines/M_floor")},
		{TEXT("platform_chitin"), TEXT("OlthoiWideRoomSpines/M_chitin")},
		{TEXT("platform_stripe"), TEXT("OlthoiWideRoomSpines/M_floor_light")},
		{TEXT("wall"), TEXT("OlthoiWideRoomSpines/M_wall")},
		{TEXT("spine_ramp_wall_scutes"), TEXT("OlthoiWideRoomSpines/M_wall")},
		{TEXT("spine_ramp_underlip"), TEXT("OlthoiWideRoomSpines/M_chitin")},
		{TEXT("spine_ramp_return"), TEXT("OlthoiWideRoomSpines/M_chitin")},
		{TEXT("spine_junction_feeder"), TEXT("OlthoiWideRoomSpines/M_canopy_spine")},
		{TEXT("spine_hall_spine"), TEXT("OlthoiWideRoomSpines/M_canopy_spine")},
		{TEXT("spine_hall_rim"), TEXT("OlthoiWideRoomSpines/M_chitin")},
		{TEXT("spine_ramp_mantle"), TEXT("OlthoiAcidBasin/M_chitin")},
		{TEXT("spine_ramp_hood"), TEXT("IncunabulaBridge/M_GillBack")},
		{TEXT("spine_ramp_lamella"), TEXT("IncunabulaBridge/M_GillFace")},
		{TEXT("spine_crown"), TEXT("OlthoiWideRoomSpines/M_canopy_spine")},
	};
	for (const TPair<const TCHAR*, const TCHAR*>& Material : Materials)
	{
		if (Name == Material.Key)
		{
			OutMaterial = DungeonRoot + Material.Value;
			return true;
		}
	}
	return false;
}

bool PackBridgeRecord(const FOwner& Owner, const FFitInputs& Inputs, FPackedRecord& OutPacked, FString& OutError)
{
	OutPacked = FPackedRecord();
	TArray<TSharedPtr<FJsonValue>> Pieces;
	if (!SavedPieces(Owner, Inputs, Pieces, OutError)) { return false; }
	TArray<TSharedPtr<FJsonValue>> LightValues = Lights(Owner, Inputs);
	if (Owner.JunctionEmitter)
	{
		Pieces.RemoveAll([](const TSharedPtr<FJsonValue>& Piece)
		{
			const FString Name = Piece->AsObject()->GetStringField(TEXT("name"));
			return Name == TEXT("Gills2_shell") || Name == TEXT("Gills2_membrane");
		});
		const FVector& Emitter = *Owner.JunctionEmitter;
		const FVector Aim = SubtractPoints(Owner.JunctionAim, Emitter);
		const double Flat[2] = {Aim.X, Aim.Y};
		// math.degrees: x * (180 / pi).
		const double Degrees = 180.0 / AcOlthoiGeneratorMath::Pi;
		const double Pitch = AcOlthoiGeneratorMath::Atan2(Aim.Z, AcOlthoiGeneratorMath::Hypot(Flat)) * Degrees;
		const double Yaw = AcOlthoiGeneratorMath::Atan2(Aim.Y, Aim.X) * Degrees;
		const double Colour[3] = {0.77, 0.43, 0.52};
		for (int32 Index = 0; Index < FMath::Min(2, LightValues.Num()); ++Index)
		{
			FJsonObject& Lamp = *LightValues[Index]->AsObject();
			Lamp.SetField(TEXT("position"), VectorValue(Emitter));
			Lamp.SetField(TEXT("colour"), NumberArray(Colour));
			bool bSpot = false;
			if (Lamp.TryGetBoolField(TEXT("spot"), bSpot) && bSpot)
			{
				const double Rotation[3] = {Max(-90.0, Pitch - 7.0), Yaw, 0};
				Lamp.SetField(TEXT("rotation"), NumberArray(Rotation));
				Lamp.SetNumberField(TEXT("power"), 310.0);
				Lamp.SetNumberField(TEXT("radius"), 1040.0);
				Lamp.SetNumberField(TEXT("inner"), 28.0);
				Lamp.SetNumberField(TEXT("outer"), 56.0);
				Lamp.SetNumberField(TEXT("length"), 92.0);
				Lamp.SetNumberField(TEXT("source"), 27.0);
				Lamp.SetNumberField(TEXT("indirect"), 0.65);
			}
			else
			{
				Lamp.SetNumberField(TEXT("power"), 154.0);
				Lamp.SetNumberField(TEXT("radius"), 370.0);
				Lamp.SetNumberField(TEXT("source"), 31.0);
				Lamp.SetNumberField(TEXT("specular"), 0.8);
			}
		}
	}
	TArray<TPair<FString, const FLevels*>> Geometry;
	for (const TPair<FString, FLevels>& Item : Owner.Groups.Items) { Geometry.Emplace(Item.Key, &Item.Value); }
	for (const TPair<FString, FLevels>& Item : Owner.Spines.Items) { Geometry.Emplace(TEXT("spine_") + Item.Key, &Item.Value); }
	for (const TPair<FString, const FLevels*>& Item : Geometry)
	{
		const FString& Name = Item.Key;
		TArray<uint8> Raw;
		if (!EncodeLevels(*Item.Value, Raw)) { OutError = TEXT("Invalid bridge-hall mesh ") + Name; return false; }
		TArray<double> Swaps;
		if (const TArray<double>* Planned = Owner.SpineSwaps.Find(Name.StartsWith(TEXT("spine_")) ? Name.RightChop(6) : Name)) { Swaps = *Planned; }
		else if (Name == TEXT("spine_ramp_mantle") || Name == TEXT("spine_ramp_hood") || Name == TEXT("spine_ramp_lamella")
			|| Name == TEXT("platform_chitin") || Name == TEXT("platform_stripe"))
		{
			if (!LodPlan(*Item.Value, Swaps)) { OutError = TEXT("LOD plan failed for ") + Name; return false; }
		}
		else
		{
			// All levels cover the same plane, bounded by the sculpted relief.
			const double Envelope = Name.Contains(TEXT("scutes")) ? 40.0 : 12.0;
			const double Moves[3] = {Envelope, Envelope, Envelope};
			Swaps = SwapDistances(Moves);
		}
		FString Material;
		if (!BridgeMaterial(Name, Material)) { OutError = TEXT("bridge-hall piece without a material: ") + Name; return false; }
		const TSharedPtr<FJsonObject> Piece = MakeShared<FJsonObject>();
		Piece->SetStringField(TEXT("name"), Name);
		Piece->SetStringField(TEXT("material"), Material);
		Piece->SetField(TEXT("swaps_cm"), NumberArray(Swaps));
		Piece->SetBoolField(TEXT("structure"), Name == TEXT("wall") || Name == TEXT("floor"));
		if (Name == TEXT("spine_ramp_lamella"))
		{
			const TSharedPtr<FJsonObject> Parameters = MakeShared<FJsonObject>();
			Parameters->SetNumberField(TEXT("VeinGlow"), 1.15);
			const double Tint[3] = {1.0, 0.51, 0.59};
			Parameters->SetField(TEXT("VeinTint"), NumberArray(Tint));
			Piece->SetObjectField(TEXT("parameters"), Parameters);
		}
		if (Name == TEXT("platform_stripe")) { Piece->SetBoolField(TEXT("no_shadow"), true); }
		OutPacked.Levels.Add(Piece.Get(), MakeShared<const TArray<uint8>, ESPMode::ThreadSafe>(MoveTemp(Raw)));
		Pieces.Add(MakeShared<FJsonValueObject>(Piece));
	}
	OutPacked.Record = MakeShared<FJsonObject>();
	OutPacked.Record->SetArrayField(TEXT("pieces"), Pieces);
	OutPacked.Record->SetArrayField(TEXT("lights"), LightValues);
	OutPacked.Record->SetBoolField(TEXT("whole_room"), false);
	OutPacked.Record->SetBoolField(TEXT("replace_source"), false);
	return true;
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
