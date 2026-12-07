#pragma once

#include "AcOlthoiWideRoomGeneratorPatch.h"
#include "AcOlthoiWideRoomRecipe.h"
#include "Dom/JsonObject.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"

/**
 * The shared state of the wide Olthoi room fitters (#4432): the owner records
 * audition_olthoi_room.fit_surfaces starts and every later fitter extends, the room frame of
 * olthoi_spine_fit.room_frame, and its XY ray index over fitted surfaces (Surfaces).
 * Python dicts keep insertion order and the fitters depend on it (piece order, tie breaks), so
 * every keyed collection here is an ordered array.
 */
namespace AcOlthoiWideRoomGenerator
{
	using FLevels = TArray<FMesh>;

	/** A Python dict of name -> four mesh levels, in insertion order. */
	struct FNamedLevels
	{
		TArray<TPair<FString, FLevels>> Items;
		FLevels* Find(const FString& Name);
		const FLevels* Find(const FString& Name) const;
		/** dict.setdefault(Name, four empty levels). */
		FLevels& FindOrAdd(const FString& Name);
		/** dict[Name] = Levels: an existing key keeps its place. */
		void Set(const FString& Name, FLevels Levels);
		void Remove(const FString& Name);
		bool Contains(const FString& Name) const { return Find(Name) != nullptr; }
		bool IsEmpty() const { return Items.IsEmpty(); }
	};

	/** olthoi_spine_fit's spine_lights entry. */
	struct FSpineLight
	{
		FVector Point{ForceInit};
		FVector Normal{ForceInit};
		FVector Colour{ForceInit};
		double Power = 0.0;
		double Reach = 0.0;
		double Scale = 0.0;
		double Falloff = 0.0;
		/** lights()' emitter_offset: how far along the normal the point light sits. */
		double EmitterOffset = 22.0;
	};

	/** seat_gill's gill_mount; Rotation is (x, y, z, w). */
	struct FGillMount
	{
		FVector Translation{ForceInit};
		FVector4 Rotation{ForceInit};
		double Scale = 1.0;
		FVector Emitter{ForceInit};
	};

	/** One fitted owner record: the cell's pose plus everything the fitters add to it. */
	struct FOwner
	{
		uint32 Cell = 0;
		uint32 Shape = 0;
		FVector Position{ForceInit};
		FPythonQuat Rotation;
		FVector Low{ForceInit};
		FVector High{ForceInit};
		FString ReuseGroup;
		bool bCentralRoof = false;
		FNamedLevels Groups;
		FNamedLevels Spines;
		FNamedLevels Growth;
		TArray<FSpineLight> SpineLights;
		TOptional<FGillMount> GillMount;
		/** spine_lods[name].swaps_cm. */
		TMap<FString, TArray<double>> SpineSwaps;
		/** fit_wall_spans: the authored skin's name ("back" / "entrance"), empty when the wall is fitted. */
		FString WallSkin;
		/** olthoi_gallery_floors' floor_fillet: one mesh per grid call, finest first. */
		TArray<FMesh> FloorFillet;
		/** The Sanctuary galleries' flags: the canopy spine finish and the pooled gel seat of a bank corner. */
		bool bSanctuaryCanopy = false;
		TOptional<FVector> BankGelSeat;
		/** olthoi_general_gallery's gallery_fallback: the record keeps its native shell and envelope swaps. */
		bool bGalleryFallback = false;
		/** fit_bridge's junction_emitter and junction_aim: the bridge gill's lights move there. */
		TOptional<FVector> JunctionEmitter;
		FVector JunctionAim{ForceInit};
	};

	/** The owners dict, cell -> record, in insertion order; records keep their addresses. */
	struct FOwners
	{
		TArray<TUniquePtr<FOwner>> Items;
		FOwner* Find(uint32 Cell);
		const FOwner* Find(uint32 Cell) const;
		/** owners[Cell] = a fresh record (an existing key keeps its place). */
		FOwner& Assign(uint32 Cell);
	};

	/** spine.record / ramp.record: a row's pose with no groups. */
	void ResetOwner(FOwner& Owner, const FRow& Row);

	// Tuple arithmetic, component by component exactly as the Python helpers do it.
	inline FVector AddPoints(const FVector& A, const FVector& B) { return FVector(A.X + B.X, A.Y + B.Y, A.Z + B.Z); }
	inline FVector SubtractPoints(const FVector& A, const FVector& B) { return FVector(A.X - B.X, A.Y - B.Y, A.Z - B.Z); }
	inline FVector ScalePoint(const FVector& A, double Scale) { return FVector(A.X * Scale, A.Y * Scale, A.Z * Scale); }
	/** spine.unit: false for a degenerate vector. */
	bool Unit(const FVector& Vector, FVector& OutUnit);
	/** spine.rotation: the record's quaternion reflected into UE handedness. */
	FPythonQuat SpineRotation(const FPythonQuat& Rotation);
	/** spine.world_point: a record-local UE point in landblock centimetres. */
	FVector WorldPoint(const FVector& Position, const FPythonQuat& Rotation, const FVector& Point);
	inline FVector WorldPoint(const FRow& Row, const FVector& Point) { return WorldPoint(Row.Position, Row.Rotation, Point); }
	inline FVector WorldPoint(const FOwner& Owner, const FVector& Point) { return WorldPoint(Owner.Position, Owner.Rotation, Point); }
	/** Python smoothstep t*t*(3-2*t). */
	inline double Smooth(double T) { return T * T * (3. - 2. * T); }
	/** max(0., min(1., Value)), with Python's first-argument tie rule. */
	inline double Clamp01(double Value)
	{
		const double Low = Value < 1. ? Value : 1.;
		return Low > 0. ? Low : 0.;
	}

	/** spine.Frame. */
	struct FFrame
	{
		FVector Origin{ForceInit};
		FVector X{ForceInit};
		FVector Y{ForceInit};
		double Half[2] = {1.0, 1.0};
		FVector Local(const FVector& Point) const;
		FVector World(const FVector& Point) const;
		FVector OwnerPoint(const FVector& Position, const FPythonQuat& Rotation, const FVector& Point) const;
		FVector OwnerPoint(const FOwner& Owner, const FVector& Point) const { return OwnerPoint(Owner.Position, Owner.Rotation, Point); }
		FVector OwnerNormal(const FOwner& Owner, const FVector& Normal) const;
		/** frame.local(world_point(Owner, Point)). */
		FVector LocalOf(const FOwner& Owner, const FVector& Point) const { return Local(WorldPoint(Owner, Point)); }
	};
	/** Frame(origin, axis, (1, 1)). */
	bool MakeFrame(const FVector& Origin, double AxisX, double AxisY, FFrame& OutFrame);
	/** spine.room_frame. */
	bool RoomFrame(TConstArrayView<FRow> Rows, FFrame& OutFrame, FString& OutError);

	/** The ray index kinds; minimum heights follow Surfaces' default minimum_z. */
	enum class EKind : uint8 { Floor, Crown, Underside, Wall };

	struct FHit
	{
		FVector Point{ForceInit};
		FVector Normal{ForceInit};
		uint32 Owner = 0;
	};

	/** spine.Surfaces: an XY ray index over fitted triangles, preserving their holes. */
	class FSurfaces final
	{
	public:
		explicit FSurfaces(const FSurfaces* InFallback = nullptr) : Fallback(InFallback) {}
		/** Surfaces(minimum_z={}): no kind has a minimum height. */
		static FSurfaces WithoutMinimum()
		{
			FSurfaces Result;
			Result.bMinimumHeights = false;
			return Result;
		}
		/** Append one mesh's triangles, its vertices mapped by Transform first. */
		void Append(uint32 Owner, EKind Kind, const FMesh& Mesh, TFunctionRef<FVector(const FVector&)> Transform);
		/** Append triangles given directly (positions already in the index frame). */
		void Append(uint32 Owner, EKind Kind, TConstArrayView<FVector> Vertices, TConstArrayView<int32> Triangles);
		/** The highest (crown: lowest) hit at (X, Y), cached by the rounded query as Python does. */
		TOptional<FHit> Sample(EKind Kind, double X, double Y) const;
		/** The (x, y) keys of the 50 cm bins holding any triangle of Kind, in no particular order. */
		TArray<TPair<int64, int64>> BinKeys(EKind Kind) const;

	private:
		struct FTriangle
		{
			FVector A{ForceInit};
			FVector B{ForceInit};
			FVector C{ForceInit};
			FVector Normal{ForceInit};
			uint32 Owner = 0;
			double Denominator = 0.0;
		};
		struct FBinKey
		{
			EKind Kind = EKind::Floor;
			int64 X = 0;
			int64 Y = 0;
			bool operator==(const FBinKey& Other) const { return Kind == Other.Kind && X == Other.X && Y == Other.Y; }
			friend uint32 GetTypeHash(const FBinKey& Key)
			{
				return HashCombine(HashCombine(::GetTypeHash(static_cast<uint8>(Key.Kind)), ::GetTypeHash(Key.X)), ::GetTypeHash(Key.Y));
			}
		};
		struct FCacheKey
		{
			EKind Kind = EKind::Floor;
			double X = 0.0;
			double Y = 0.0;
			bool operator==(const FCacheKey& Other) const { return Kind == Other.Kind && X == Other.X && Y == Other.Y; }
			friend uint32 GetTypeHash(const FCacheKey& Key)
			{
				return HashCombine(HashCombine(::GetTypeHash(static_cast<uint8>(Key.Kind)), ::GetTypeHash(Key.X)), ::GetTypeHash(Key.Y));
			}
		};
		const FSurfaces* Fallback = nullptr;
		bool bMinimumHeights = true;
		TMap<FBinKey, TArray<FTriangle>> Bins;
		mutable TMap<FCacheKey, TOptional<FHit>> Cache;
	};

	/** OlthoiWideRoomSpines/section.py. */
	namespace Section
	{
		/** curve: Catmull-Rom through the controls, t in [0, 1]. */
		FVector2D Curve(TConstArrayView<FVector2D> Controls, double T);
		/** curve over 3D controls. */
		FVector Curve3(TConstArrayView<FVector> Controls, double T);
		/** ramp_curve: one Bezier sweep over 3D controls. */
		FVector RampCurve(TConstArrayView<FVector> Controls, double T);
		/** section: lateral and outward offsets and the packed growth colour of one ring sample. */
		void Sample(double Radius, double Distance, double Angle, double Seed, double Fade, double& OutAcross, double& OutOutward,
			FVector4& OutColour);
	}

	/** The fit-wide inputs every fitter reads, parsed once from the recipe. */
	struct FFitInputs
	{
		const FAcOlthoiWideRoomRecipe* Recipe = nullptr;
		TSharedPtr<FJsonObject> Network;
		TSharedPtr<FJsonObject> Groups; // modules.json "groups"
		TSharedPtr<const FAcOlthoiWideRoomRecipe::FRelief> Reliefs[3]; // floor, crown, wall
		/** audition_olthoi_room.height_sampler. */
		double Relief(ERole Role, double U, double V) const;
		/** Read the network, the hive groups and the relief maps; false when the recipe lacks one. */
		bool Load(const FAcOlthoiWideRoomRecipe& InRecipe);
	};
	bool ReadJson(const FAcOlthoiWideRoomRecipe& Recipe, const FString& Name, TSharedPtr<FJsonObject>& OutObject);
	/** A recipe mesh level as an FMesh (absent channels stay empty). */
	FMesh RecipeMesh(const FAcOlthoiWideRoomRecipe::FLevel& Level);
	bool RecipeLevels(const FAcOlthoiWideRoomRecipe& Recipe, const FString& Name, TArray<FMesh>& OutLevels);
	/** A JSON number array as doubles. */
	TArray<double> Numbers(const FJsonObject& Object, const TCHAR* Field);
	FVector2D Point2(const TSharedPtr<FJsonValue>& Value);

	/** Reverse each face's winding: (a, b, c) -> (a, c, b). */
	TArray<int32> Reversed(TConstArrayView<int32> Triangles);
}
