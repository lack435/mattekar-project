#include "AcParticleProgramLoader.h"
#include "Dom/JsonObject.h"

namespace AcParticleProgramLoaderPrivate
{
	constexpr int32 MaxEntries = 131072;
	constexpr int32 MaxOperations = 4096;
	constexpr int32 MaxEmitterParticles = 4096;
	constexpr int32 MaxSetupParts = 4096;

	bool Number(const FJsonObject& Object, const TCHAR* Key, double& Out)
	{
		return Object.TryGetNumberField(Key, Out) && FMath::IsFinite(Out);
	}
	bool Number(const FJsonObject& Object, const TCHAR* Key, float& Out)
	{
		double Value = 0.0;
		if (!Number(Object, Key, Value) || FMath::Abs(Value) > MAX_flt) { return false; }
		Out = static_cast<float>(Value);
		return true;
	}
	bool Number(const FJsonObject& Object, const TCHAR* Key, int32& Out)
	{
		double Value = 0.0;
		if (!Number(Object, Key, Value) || Value < MIN_int32 || Value > MAX_int32 ||
			FMath::FloorToDouble(Value) != Value) { return false; }
		Out = static_cast<int32>(Value);
		return true;
	}
	bool Number(const FJsonObject& Object, const TCHAR* Key, uint32& Out)
	{
		double Value = 0.0;
		if (!Number(Object, Key, Value) || Value < 0 || Value > MAX_uint32 ||
			FMath::FloorToDouble(Value) != Value) { return false; }
		Out = static_cast<uint32>(Value);
		return true;
	}
	bool Did(FString Text, uint32& Out)
	{
		Text.RemoveFromStart(TEXT("0x"));
		if (Text.Len() != 8) { return false; }
		for (TCHAR Character : Text) { if (!FChar::IsHexDigit(Character)) { return false; } }
		Out = FParse::HexNumber(*Text);
		return true;
	}
	bool Did(const FJsonObject& Object, const TCHAR* Key, uint32& Out)
	{
		FString Text;
		return Object.TryGetStringField(Key, Text) && Did(Text, Out);
	}
	bool Values(const TArray<TSharedPtr<FJsonValue>>& Array, int32 Count, double* Out)
	{
		if (Array.Num() != Count) { return false; }
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (!Array[Index] || !Array[Index]->TryGetNumber(Out[Index]) ||
				!FMath::IsFinite(Out[Index]) || FMath::Abs(Out[Index]) > MAX_flt) { return false; }
		}
		return true;
	}
	bool Vector(const FJsonObject& Object, const TCHAR* Key, FVector& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		double V[3] = {};
		if (!Object.TryGetArrayField(Key, Array) || !Values(*Array, 3, V)) { return false; }
		Out = FVector(V[0], V[1], V[2]);
		return true;
	}
	bool Frame(const TArray<TSharedPtr<FJsonValue>>& Array, FVector& Origin, FQuat& Rotation)
	{
		double V[7] = {};
		if (!Values(Array, 7, V)) { return false; }
		Origin = FVector(V[0], V[1], V[2]);
		Rotation = FQuat(V[4], V[5], V[6], V[3]);
		if (Rotation.SizeSquared() < SMALL_NUMBER) { return false; }
		Rotation.Normalize();
		return true;
	}
	bool Emitter(const FJsonObject& Object, FAcEmitterSpec& Spec)
	{
		// SetInfo uses hw_gfxobj_id exclusively. Zero stays zero and fails creation,
		// rather than silently substituting the software-only resource.
		int32 ParentLocal = 0;
		if (!Did(Object, TEXT("hw_gfx_id"), Spec.GfxId) ||
			!Number(Object, TEXT("is_parent_local"), ParentLocal)) { return false; }
		Spec.bParentLocal = ParentLocal != 0;
		struct FInt { const TCHAR* Key; int32 FAcEmitterSpec::* Member; };
		for (const FInt& Field : {
			FInt{TEXT("emitter_type"), &FAcEmitterSpec::EmitterType},
			FInt{TEXT("particle_type"), &FAcEmitterSpec::ParticleType},
			FInt{TEXT("max_particles"), &FAcEmitterSpec::MaxParticles},
			FInt{TEXT("initial_particles"), &FAcEmitterSpec::InitialParticles},
			FInt{TEXT("total_particles"), &FAcEmitterSpec::TotalParticles}})
		{
			if (!Number(Object, Field.Key, Spec.*Field.Member)) { return false; }
		}
		if (Spec.MaxParticles > MaxEmitterParticles) { return false; }
		struct FDouble { const TCHAR* Key; double FAcEmitterSpec::* Member; };
		for (const FDouble& Field : {
			FDouble{TEXT("birthrate"), &FAcEmitterSpec::Birthrate},
			FDouble{TEXT("total_seconds"), &FAcEmitterSpec::TotalSeconds},
			FDouble{TEXT("lifespan"), &FAcEmitterSpec::Lifespan},
			FDouble{TEXT("lifespan_rand"), &FAcEmitterSpec::LifespanRand}})
		{
			if (!Number(Object, Field.Key, Spec.*Field.Member)) { return false; }
		}
		struct FFloat { const TCHAR* Key; float FAcEmitterSpec::* Member; };
		for (const FFloat& Field : {
			FFloat{TEXT("min_offset"), &FAcEmitterSpec::MinOffset}, FFloat{TEXT("max_offset"), &FAcEmitterSpec::MaxOffset},
			FFloat{TEXT("min_a"), &FAcEmitterSpec::MinA}, FFloat{TEXT("max_a"), &FAcEmitterSpec::MaxA},
			FFloat{TEXT("min_b"), &FAcEmitterSpec::MinB}, FFloat{TEXT("max_b"), &FAcEmitterSpec::MaxB},
			FFloat{TEXT("min_c"), &FAcEmitterSpec::MinC}, FFloat{TEXT("max_c"), &FAcEmitterSpec::MaxC},
			FFloat{TEXT("start_scale"), &FAcEmitterSpec::StartScale}, FFloat{TEXT("final_scale"), &FAcEmitterSpec::FinalScale},
			FFloat{TEXT("scale_rand"), &FAcEmitterSpec::ScaleRand}, FFloat{TEXT("start_trans"), &FAcEmitterSpec::StartTrans},
			FFloat{TEXT("final_trans"), &FAcEmitterSpec::FinalTrans}, FFloat{TEXT("trans_rand"), &FAcEmitterSpec::TransRand}})
		{
			if (!Number(Object, Field.Key, Spec.*Field.Member)) { return false; }
		}
		return Vector(Object, TEXT("offset_dir"), Spec.OffsetDir) && Vector(Object, TEXT("a"), Spec.A) &&
			Vector(Object, TEXT("b"), Spec.B) && Vector(Object, TEXT("c"), Spec.C);
	}
	bool Script(const FJsonObject& Object, FAcParticleScript& Script)
	{
		int32 SourceCount = 0;
		const TArray<TSharedPtr<FJsonValue>>* Operations = nullptr;
		if (!Number(Object, TEXT("duration"), Script.Duration) || Script.Duration < 0 ||
			!Number(Object, TEXT("source_count"), SourceCount) || SourceCount < 0 || SourceCount > MaxOperations ||
			!Object.TryGetArrayField(TEXT("operations"), Operations) || Operations->Num() > SourceCount) { return false; }
		TSet<uint32> Indices;
		for (const auto& Value : *Operations)
		{
			const TSharedPtr<FJsonObject>* Op = nullptr;
			FAcParticleOperation Result;
			FString Kind;
			if (!Value || !Value->TryGetObject(Op) || !(*Op)->TryGetStringField(TEXT("op"), Kind) ||
				!Number(**Op, TEXT("source_index"), Result.SourceIndex) || Result.SourceIndex >= uint32(SourceCount) ||
				Indices.Contains(Result.SourceIndex) || !Number(**Op, TEXT("start_time"), Result.StartTime) ||
				Result.StartTime < 0 || Result.StartTime > Script.Duration) { return false; }
			Indices.Add(Result.SourceIndex);
			if (Kind == TEXT("create") || Kind == TEXT("create_blocking"))
			{
				Result.Kind = Kind == TEXT("create") ? EAcParticleOperation::Create : EAcParticleOperation::CreateBlocking;
				const TArray<TSharedPtr<FJsonValue>>* Offset = nullptr;
				if (!Did(**Op, TEXT("emitter_info"), Result.EmitterInfo) ||
					!Number(**Op, TEXT("emitter_id"), Result.EmitterId) || !Number(**Op, TEXT("part_index"), Result.PartIndex) ||
					!(*Op)->TryGetArrayField(TEXT("part_offset"), Offset) || !Frame(*Offset, Result.Offset, Result.Orientation)) { return false; }
			}
			else if (Kind == TEXT("stop") || Kind == TEXT("destroy"))
			{
				Result.Kind = Kind == TEXT("stop") ? EAcParticleOperation::Stop : EAcParticleOperation::Destroy;
				if (!Number(**Op, TEXT("emitter_id"), Result.EmitterId)) { return false; }
			}
			else if (Kind == TEXT("call_pes"))
			{
				Result.Kind = EAcParticleOperation::CallPES;
				if (!Did(**Op, TEXT("script"), Result.ScriptId) || !Number(**Op, TEXT("pause"), Result.Pause)) { return false; }
			}
			else { return false; } // Do not flatten or invent semantics for an unknown instruction.
			Script.Operations.Add(Result);
		}
		Script.Operations.StableSort([](const FAcParticleOperation& A, const FAcParticleOperation& B)
		{
			return A.StartTime == B.StartTime ? A.SourceIndex < B.SourceIndex : A.StartTime < B.StartTime;
		});
		return true;
	}
	bool Setup(const FJsonObject& Object, FAcParticleSetupProgram& Setup)
	{
		const TArray<TSharedPtr<FJsonValue>>* Frames = nullptr;
		if (!Did(Object, TEXT("default_script"), Setup.DefaultScript) ||
			!Number(Object, TEXT("part_count"), Setup.PartCount) || Setup.PartCount < 0 || Setup.PartCount > MaxSetupParts ||
			!Object.TryGetBoolField(TEXT("part_frames_present"), Setup.bFramesPresent) ||
			!Object.TryGetArrayField(TEXT("part_frames"), Frames) ||
			Frames->Num() != (Setup.bFramesPresent ? Setup.PartCount : 0)) { return false; }
		for (const auto& Value : *Frames)
		{
			const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
			FVector Origin = FVector::ZeroVector;
			FQuat Rotation = FQuat::Identity;
			if (!Value || !Value->TryGetArray(Array) || !Frame(*Array, Origin, Rotation)) { return false; }
			Setup.PartFramesUe.Emplace(FQuat(-Rotation.X, Rotation.Y, -Rotation.Z, Rotation.W),
				FVector(Origin.X, -Origin.Y, Origin.Z) * 100.0);
		}
		return true;
	}
}

bool AcAssetLibraryPrivate::ParseParticleProgramLibrary(const TSharedPtr<FJsonObject>& Root,
	FAcParticleProgramLibrary& Out, FString& Error)
{
	using namespace AcParticleProgramLoaderPrivate;
	Out = {};
	FAcParticleProgramLibrary Parsed;
	FString Schema;
	if (!Root || !Root->TryGetStringField(TEXT("schema"), Schema) || Schema != TEXT("mattekar.particle-programs.v1"))
	{
		Error = TEXT("invalid particle program schema");
		return false;
	}
	auto ReadMap = [&](const TCHAR* Name, uint32 Type, auto& Map, auto Parse)
	{
		const TSharedPtr<FJsonObject>* Entries = nullptr;
		if (!Root->TryGetObjectField(Name, Entries) || (*Entries)->Values.Num() > MaxEntries) { Error = Name; return false; }
		for (const auto& Entry : (*Entries)->Values)
		{
			const FString Key(Entry.Key);
			uint32 Id = 0;
			const TSharedPtr<FJsonObject>* Object = nullptr;
			typename std::remove_reference_t<decltype(Map)>::ValueType Record;
			if (!Did(Key, Id) || Id >> 24 != Type || !Entry.Value || !Entry.Value->TryGetObject(Object) ||
				!Parse(**Object, Record)) { Error = FString::Printf(TEXT("%s/%s"), Name, *Key); return false; }
			Map.Add(Id, MoveTemp(Record));
		}
		return true;
	};
	if (!ReadMap(TEXT("emitter_infos"), 0x32, Parsed.EmitterInfos, AcParticleProgramLoaderPrivate::Emitter) ||
		!ReadMap(TEXT("scripts"), 0x33, Parsed.Scripts, AcParticleProgramLoaderPrivate::Script) ||
		!ReadMap(TEXT("setups"), 0x02, Parsed.Setups, AcParticleProgramLoaderPrivate::Setup)) { return false; }
	Out = MoveTemp(Parsed);
	Error.Reset();
	return true;
}
