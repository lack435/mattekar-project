using System.IO;
using System.Collections.Generic;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildTool;

public class AcBridge : ModuleRules
{
	private static string Sha256Hex(byte[] Bytes)
	{
		using (System.Security.Cryptography.SHA256 Sha = System.Security.Cryptography.SHA256.Create())
		{
			return System.BitConverter.ToString(Sha.ComputeHash(Bytes)).Replace("-", "").ToLowerInvariant();
		}
	}

	/// <summary>
	/// The payload's mesh.bin is a current bake this source reads (ADR 0057): its header carries the format and reader
	/// versions in AcCreaturePilotMeshBin.h, and meshes.json pins its bytes and exactly the bake inputs present now
	/// (Inputs, as tools/payload_meshes.py inputs lists them) by SHA-256. A game build ships it alone only then.
	/// </summary>
	private bool IsMeshBakeCurrent(string PayloadDirectory, IEnumerable<string> Inputs)
	{
		string Header = Path.Combine(ModuleDirectory, "Private", "AcCreaturePilotMeshBin.h");
		ExternalDependencies.Add(Header);
		string Source = System.IO.File.ReadAllText(Header);
		Match Format = Regex.Match(Source, "constexpr uint32 FormatVersion = (\\d+);");
		Match Reader = Regex.Match(Source, "constexpr uint32 ReaderVersion = (\\d+);");
		if (!Format.Success || !Reader.Success)
			throw new BuildException("AcCreaturePilotMeshBin.h names no FormatVersion or ReaderVersion");
		string Manifest = Path.Combine(PayloadDirectory, "meshes.json");
		if (!System.IO.File.Exists(Manifest))
			return false;
		byte[] Bytes = System.IO.File.ReadAllBytes(Path.Combine(PayloadDirectory, "mesh.bin"));
		if (Bytes.Length < 12 || Bytes[0] != 'A' || Bytes[1] != 'C' || Bytes[2] != 'P' || Bytes[3] != 'M' ||
			System.BitConverter.ToUInt32(Bytes, 4) != uint.Parse(Format.Groups[1].Value) ||
			System.BitConverter.ToUInt32(Bytes, 8) != uint.Parse(Reader.Groups[1].Value))
			return false;
		JsonObject Pins = JsonObject.Read(new FileReference(Manifest));
		string Pinned;
		JsonObject PinnedInputs;
		if (!Pins.TryGetStringField("mesh_bin_sha256", out Pinned) || Sha256Hex(Bytes) != Pinned ||
			!Pins.TryGetObjectField("inputs", out PinnedInputs))
			return false;
		HashSet<string> Expected = new HashSet<string>(Inputs);
		if (!Expected.SetEquals(PinnedInputs.KeyNames))
			return false;
		foreach (string Input in Expected)
		{
			string InputPin;
			if (!PinnedInputs.TryGetStringField(Input, out InputPin) ||
				Sha256Hex(System.IO.File.ReadAllBytes(Path.Combine(PayloadDirectory, Input))) != InputPin)
				return false;
		}
		return true;
	}

	public AcBridge(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateIncludePaths.Add(Path.Combine(PluginDirectory, "Shaders", "Private"));

		// Zero-warnings gate for our code. Scoped to THIS module so it never forces /WX
		// onto recompiled engine modules (a source/fork build), which would break them.
		// Hosted CI can't build against the engine fork, so this enforces the gate on
		// local/nightly/self-hosted UBT builds. Mirrors the C++/C# projects' settings.
		bWarningsAsErrors = true;
		// bWarningsAsErrors emits a translation-unit-wide /WX, so C4996 deprecations emitted
		// by the ENGINE headers we #include (e.g. Chaos/Sphere.h's own GetRadius->GetRadiusf,
		// attributed to our TU via template instantiation) would fail our build -- that's
		// engine code, not ours. On MSVC the only way to exempt one warning from /WX is to
		// disable it (/wd4996); the "Warning" level emits no flag, so /WX still promotes it
		// (see UBT CppCompileWarnings.cs DeprecationWarningLevel: Off=/wd4996, Warning=null).
		// Trade-off: this also silences deprecation warnings on our own calls (unavoidable --
		// /WX can't tell our deprecation from an engine header's, and Off maps to
		// -Wno-deprecated-declarations on Clang too); every other warning category in our
		// code is still gated. This project builds MSVC-only in practice.
		CppCompileWarningSettings.DeprecationWarningLevel = WarningLevel.Off;

		// DeveloperSettings: UAcBridgeSettings, the Project Settings front-end for the ac.* CVars.
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "DeveloperSettings", "UMG", "Niagara", "MattekarSettingsBootstrap" });
		// Copied-out character appearance snapshots expose the core's ObjDesc texture rows.
		PublicDependencyModuleNames.Add("AcClientCore");

		// Enhanced Input: the UE side captures WASD/etc. and writes AcInput into the
		// shared region for the bridge to apply (reader->client input write-back).
		PrivateDependencyModuleNames.AddRange(new string[] { "InputCore", "EnhancedInput", "ApplicationCore", "RHI", "Projects", "MattekarRendition", "MattekarContentBootstrap", "MeshDescription", "StaticMeshDescription" });
		// Issue #1009 prototype: runtime, cooker-less distance-field generation for DAT-derived
		// static corpus meshes (UAcRuntimeContentCacheDomain prepare/commit). Default off.
		PrivateDependencyModuleNames.Add("MattekarMeshRepresentation");
		PublicDependencyModuleNames.Add("AcClientNative");
		PrivateDependencyModuleNames.Add("AcOriginalViewRender");
		PrivateDependencyModuleNames.AddRange(new string[] { "Networking", "Sockets" });
		// The dungeon recipes are found by class under their root (UAcDungeonDressing::FindRecipes).
		PrivateDependencyModuleNames.Add("AssetRegistry");
		AddEngineThirdPartyPrivateStaticDependencies(Target, "zlib");
		// Runtime SHA-256 pins the frozen ADR 0025 P4 ambience manifest. Unreal's generic
		// FPlatformMisc::GetSHA256Signature is an asserting stub on Win64, so use the
		// engine-pinned OpenSSL implementation directly.
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
		PrivateDependencyModuleNames.Add("ImageCore");
		PrivateDependencyModuleNames.Add("ImageWrapper");
		// Independent creature bytes stage as UFS, never as a bound USkeletalMesh.
		// Both editor and packaged builds obtain them from this checkout's SourceArt.
		string CreatureSource = Path.GetFullPath(Path.Combine(ModuleDirectory,
			"..", "..", "..", "..", "SourceArt", "Mattekar", "Creatures"));
		RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/CreaturePayloads/registrations.json",
			Path.Combine(CreatureSource, "registrations.json"), StagedFileType.UFS);
		string CreatureCatalog = Path.Combine(CreatureSource, "registrations.json");
		ExternalDependencies.Add(CreatureCatalog);
		JsonObject Catalog = JsonObject.Read(new FileReference(CreatureCatalog));
		int CatalogVersion = Catalog.GetIntegerField("version");
		if (CatalogVersion < 1 || CatalogVersion > 5 ||
			!new HashSet<string> { "version", "replacements" }.SetEquals(Catalog.KeyNames))
			throw new BuildException("Unsupported creature catalog version or fields");
		HashSet<string> CreatureDirectories = new HashSet<string>();
		// Version 5 setup groups mirror the runtime reader: one setup row per setup, and a Local
		// exception only beside one. A catalog the runtime refuses must not stage.
		HashSet<string> SetupRows = new HashSet<string>();
		HashSet<string> LocalSetups = new HashSet<string>();
		HashSet<string> ExactSelectors = new HashSet<string>();
		Dictionary<string, List<KeyValuePair<double, string>>> CorpseScales = new Dictionary<string, List<KeyValuePair<double, string>>>();
		foreach (JsonObject Registration in Catalog.GetObjectArrayField("replacements"))
		{
			string Setup = Registration.GetStringField("setup_id").ToLowerInvariant();
			bool bSetupRow = CatalogVersion == 1 || (CatalogVersion == 5 && !Registration.ContainsField("weenie_class_id"));
			if (bSetupRow && CatalogVersion == 5 && !SetupRows.Add(Setup))
				throw new BuildException("Two creature setup rows for " + Setup);
			// Exact field sets per version and row kind, as the runtime and Python readers require.
			HashSet<string> Fields = new HashSet<string> { "setup_id", "directory" };
			if (!bSetupRow)
			{
				Fields.Add("weenie_class_id");
				if (CatalogVersion >= 3) Fields.Add("corpse_appearance");
				if (CatalogVersion >= 4 && Registration.ContainsField("corpse_scale")) Fields.Add("corpse_scale");
			}
			if (!Fields.SetEquals(Registration.KeyNames))
				throw new BuildException("Creature registration fields do not match catalog version " + CatalogVersion + ": " + Setup);
			if (!bSetupRow)
			{
				string Selector = Setup + "/" + Registration.GetIntegerField("weenie_class_id");
				if (!ExactSelectors.Add(Selector))
					throw new BuildException("Duplicate creature registration " + Selector);
				string Appearance;
				if (Registration.TryGetStringField("corpse_appearance", out Appearance))
				{
					// An unqualified appearance overlaps every scale; qualified ones must differ. Templates in
					// one retail look share an appearance, which is only ambiguous across payloads.
					double Scale;
					string Key = Setup + "/" + Appearance;
					bool bScaled = Registration.TryGetDoubleField("corpse_scale", out Scale);
					double RowScale = bScaled ? Scale : double.NaN;
					string Payload;
					if (!Registration.TryGetStringField("directory", out Payload)) Payload = null;
					List<KeyValuePair<double, string>> Scales;
					if (!CorpseScales.TryGetValue(Key, out Scales))
					{
						Scales = new List<KeyValuePair<double, string>>();
						CorpseScales.Add(Key, Scales);
					}
					if (Scales.Exists(Existing =>
						(!bScaled || double.IsNaN(Existing.Key) || (float)Existing.Key == (float)Scale) &&
						// Rows that all stay Local (no directory) draw the same thing, none, at any scale.
						!(Payload == null && Existing.Value == null) &&
						!(Payload != null && Payload == Existing.Value &&
						  (double.IsNaN(RowScale) ? double.IsNaN(Existing.Key) : (float)Existing.Key == (float)RowScale))))
						throw new BuildException("Two creature templates share a corpse appearance but not a payload on " + Setup);
					Scales.Add(new KeyValuePair<double, string>(RowScale, Payload));
				}
			}
			string Directory;
			if (!Registration.TryGetStringField("directory", out Directory))
			{
				// A version 5 exception with a JSON null directory stays on Local presentation:
				// nothing to stage. JsonObject has no null getter, so read the row's serialized raw
				// value: the top-level key must be the only "directory" key and must hold null (a
				// nested value carrying its own "directory" key is not a null directory).
				string Row = Registration.ToJsonString();
				bool bNull = Regex.Matches(Row, "(?<!\\\\)\"directory\"\\s*:").Count == 1 &&
					Regex.IsMatch(Row, "(?<!\\\\)\"directory\"\\s*:\\s*null\\b");
				if (CatalogVersion != 5 || bSetupRow || !bNull)
					throw new BuildException("Creature registration needs a directory string");
				LocalSetups.Add(Setup);
				continue;
			}
			if (!Regex.IsMatch(Directory, "\\A[a-z0-9]+(?:-[a-z0-9]+)*\\z"))
				throw new BuildException("Invalid creature payload directory: " + Directory);
			if (!CreatureDirectories.Add(Directory))
				continue;
			// Exact runtime allowlist: never stage provenance, concepts or authoring files.
			List<string> CreatureFiles = new List<string> { "mesh.json", "base-color.png" };
			int MaterialMaps = 0;
			foreach (string Map in new string[] { "normal.png", "roughness.png", "metallic.png" })
			{
				if (File.Exists(Path.Combine(CreatureSource, Directory, Map)))
				{ CreatureFiles.Add(Map); ++MaterialMaps; }
			}
			if (MaterialMaps != 0 && MaterialMaps != 3)
				throw new BuildException("Incomplete creature material maps: " + Directory);
			// Optional authored grip/arm constants, the variant tint reference, the region masks and the
			// polish (glow map, fx.json), owned part swaps (parts.json) and the retail looks' faces (faces.json, faces.png,
			// faces-glow.png) and the baked occlusion (ao.png, #8962) mirror tools/creature_pilot/workflow.py
			// OPTIONAL_RUNTIME_FILES.
			// Missing constants use runtime defaults; only explicitly authored files are staged.
			foreach (string Optional in new string[] { "grips.json", "fit.json", "palette.json", "bones.json", "regions-skin-cloth-metal.png", "emissive.png", "mail.png", "wet.png", "ao.png", "fx.json", "lods.json", "parts.json", "faces.json", "faces.png", "faces-glow.png" })
			{
				if (System.IO.File.Exists(Path.Combine(CreatureSource, Directory, Optional)))
					CreatureFiles.Add(Optional);
			}
			// Coarser levels of detail (#4527), lod1/mesh.json onward without a gap, as workflow.py lod_files reads them.
			// The first missing level is tracked too, so staging is re-decided when one is added.
			// The baked mesh (ADR 0057) replaces the JSON meshes and lods.json in a game build: MeshJsonFiles.
			HashSet<string> MeshJsonFiles = new HashSet<string> { "mesh.json", "lods.json" };
			int Level = 1;
			for (; System.IO.File.Exists(Path.Combine(CreatureSource, Directory, "lod" + Level, "mesh.json")); ++Level)
			{
				CreatureFiles.Add("lod" + Level + "/mesh.json");
				MeshJsonFiles.Add("lod" + Level + "/mesh.json");
				ExternalDependencies.Add(Path.Combine(CreatureSource, Directory, "lod" + Level, "mesh.json"));
			}
			ExternalDependencies.Add(Path.Combine(CreatureSource, Directory, "lod" + Level, "mesh.json"));
			// Baking writes textures.json, so staging is re-decided when the .dds files appear or change. Tracked
			// even before the first bake: UBT re-reads this file while it is missing, until the payload is baked.
			ExternalDependencies.Add(Path.Combine(CreatureSource, Directory, "textures.json"));
			// bake-mesh writes meshes.json beside mesh.bin, tracked the same way.
			ExternalDependencies.Add(Path.Combine(CreatureSource, Directory, "meshes.json"));
			HashSet<string> Staged = new HashSet<string>(System.StringComparer.OrdinalIgnoreCase);
			// A baked mesh (ADR 0057) ships as mesh.bin, which the runtime reads without parsing JSON. Game builds stage
			// it in place of mesh.json, lod<N>/mesh.json and lods.json when it is a current bake this build reads;
			// otherwise they ship the JSON meshes alone, never a stale bin the runtime would prefer. The editor stages
			// both, and reads mesh.json for a payload whose bin it cannot read.
			bool bMeshBaked = System.IO.File.Exists(Path.Combine(CreatureSource, Directory, "mesh.bin"));
			bool bMeshBakeOnly = false;
			if (bMeshBaked)
			{
				if (Target.Type != TargetType.Editor)
				{
					// What the bake read: the JSON meshes and lods.json present, then bones.json when present.
					List<string> BakeInputs = new List<string>();
					foreach (string Input in MeshJsonFiles)
					{
						if (System.IO.File.Exists(Path.Combine(CreatureSource, Directory, Input)))
							BakeInputs.Add(Input);
					}
					if (System.IO.File.Exists(Path.Combine(CreatureSource, Directory, "bones.json")))
						BakeInputs.Add("bones.json");
					// Staging is re-decided when an input or the bin changes, or an optional input appears.
					foreach (string Input in BakeInputs)
						ExternalDependencies.Add(Path.Combine(CreatureSource, Directory, Input));
					ExternalDependencies.Add(Path.Combine(CreatureSource, Directory, "lods.json"));
					ExternalDependencies.Add(Path.Combine(CreatureSource, Directory, "bones.json"));
					ExternalDependencies.Add(Path.Combine(CreatureSource, Directory, "mesh.bin"));
					bMeshBakeOnly = IsMeshBakeCurrent(Path.Combine(CreatureSource, Directory), BakeInputs);
					if (!bMeshBakeOnly)
						Logger.LogWarning("Creature payload {Directory}: mesh.bin is not a current bake (run workflow bake-mesh); " +
							"staging its JSON meshes instead", Directory);
				}
				if (bMeshBakeOnly || Target.Type == TargetType.Editor)
				{
					RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/CreaturePayloads/" + Directory + "/mesh.bin",
						Path.Combine(CreatureSource, Directory, "mesh.bin"), StagedFileType.UFS);
					Staged.Add("mesh.bin");
				}
			}
			foreach (string File in CreatureFiles)
			{
				if (bMeshBakeOnly && MeshJsonFiles.Contains(File))
				{
					continue;
				}
				// A baked map (#4394) ships as its block-compressed <map>.dds: the runtime uploads it as it is.
				// Game builds stage only the .dds; the editor keeps the PNG too, which review and validation read
				// as pixels. tools/payload_textures.py checks the pair against textures.json.
				string Baked = File.EndsWith(".png") ? File.Substring(0, File.Length - 4) + ".dds" : null;
				bool bBaked = Baked != null && System.IO.File.Exists(Path.Combine(CreatureSource, Directory, Baked));
				if (bBaked)
				{
					RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/CreaturePayloads/" + Directory + "/" + Baked,
						Path.Combine(CreatureSource, Directory, Baked), StagedFileType.UFS);
					Staged.Add(Baked);
				}
				if (!bBaked || Target.Type == TargetType.Editor)
				{
					RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/CreaturePayloads/" + Directory + "/" + File,
						Path.Combine(CreatureSource, Directory, File), StagedFileType.UFS);
					Staged.Add(File);
				}
			}
			// UBT copies runtime dependencies but never removes a file it no longer stages, and the editor reads
			// this staged copy directly: a payload directory reused by a new creature kept the old one's grips.json.
			// Remove what this payload no longer stages, so the staged copy is exactly its allowlist. Only for the
			// editor: it stages a superset (a baked map's PNG beside its .dds) into the same directory, and a game
			// build packages only the files its receipt lists, so an extra file here never reaches it.
			string StagedDirectory = Path.Combine(ModuleDirectory, "..", "..", "..", "..", "Content", "Mattekar",
				"CreaturePayloads", Directory);
			if (Target.Type == TargetType.Editor && System.IO.Directory.Exists(StagedDirectory))
			{
				foreach (string Stale in System.IO.Directory.GetFiles(StagedDirectory, "*", SearchOption.AllDirectories))
				{
					string Relative = Path.GetRelativePath(StagedDirectory, Stale).Replace('\\', '/');
					if (!Staged.Contains(Relative))
						System.IO.File.Delete(Stale);
				}
			}
		}
		foreach (string Setup in LocalSetups)
		{
			if (!SetupRows.Contains(Setup))
				throw new BuildException("A Local creature exception needs a setup row on " + Setup);
		}
		// Remastered portable items (ADR 0045) stage the same way: an exact allowlist per registered
		// directory, read by AcItemReplacement from Content/Mattekar/ItemPayloads.
		string ItemSource = Path.GetFullPath(Path.Combine(ModuleDirectory,
			"..", "..", "..", "..", "SourceArt", "Mattekar", "Items"));
		string ItemCatalog = Path.Combine(ItemSource, "registrations.json");
		if (File.Exists(ItemCatalog))
		{
			ExternalDependencies.Add(ItemCatalog);
			RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/ItemPayloads/registrations.json",
				ItemCatalog, StagedFileType.UFS);
			JsonObject Items = JsonObject.Read(new FileReference(ItemCatalog));
			if (Items.GetIntegerField("version") != 1)
				throw new BuildException("Unsupported item catalog version");
			HashSet<string> ItemDirectories = new HashSet<string>();
			// A row's own payload, and for a Setup with materials (#4293) one per texture set.
			List<string> RowDirectories = new List<string>();
			foreach (JsonObject Item in Items.GetObjectArrayField("items"))
			{
				RowDirectories.Add(Item.GetStringField("directory"));
				JsonObject[] Materials;
				if (Item.TryGetObjectArrayField("materials", out Materials))
				{
					foreach (JsonObject Material in Materials)
					{
						RowDirectories.Add(Material.GetStringField("directory"));
					}
				}
				// And a weenie variant's own payload; a retail variant has none.
				JsonObject[] Weenies;
				if (Item.TryGetObjectArrayField("weenies", out Weenies))
				{
					foreach (JsonObject Weenie in Weenies)
					{
						string VariantDirectory;
						if (Weenie.TryGetStringField("directory", out VariantDirectory))
						{
							RowDirectories.Add(VariantDirectory);
						}
					}
				}
			}
			foreach (string Directory in RowDirectories)
			{
				if (Directory.Length > 64 || !Regex.IsMatch(Directory, "\\A[a-z0-9]+(?:-[a-z0-9]+)*\\z"))
					throw new BuildException("Invalid item payload directory: " + Directory);
				if (!ItemDirectories.Add(Directory))
					continue;
				// A two-LOD payload keeps its budget LOD's maps in lod1/. Each level's maps ship as their baked
				// <map>.dds (#4394, tools/items/payload_store.py): game builds stage only the .dds, which the
				// material uploads as it is and recolour decodes; the editor keeps the PNG too.
				ExternalDependencies.Add(Path.Combine(ItemSource, Directory, "textures.json"));
				if (System.IO.Directory.Exists(Path.Combine(ItemSource, Directory, "lod1")))
					ExternalDependencies.Add(Path.Combine(ItemSource, Directory, "lod1", "textures.json"));
				foreach (string File in new string[] { "mesh.json", "palette.json", "base-color.png", "normal.png", "roughness.png", "metallic.png",
					"regions-skin-cloth-metal.png", "mail.png", "ao.png", "lod1/base-color.png", "lod1/normal.png", "lod1/roughness.png", "lod1/metallic.png",
					"lod1/regions-skin-cloth-metal.png", "lod1/mail.png", "lod1/ao.png" })
				{
					string Source = Path.Combine(ItemSource, Directory, File);
					string Baked = File.EndsWith(".png") ? File.Substring(0, File.Length - 4) + ".dds" : null;
					bool bBaked = Baked != null && System.IO.File.Exists(Path.Combine(ItemSource, Directory, Baked));
					if (bBaked)
					{
						RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/ItemPayloads/" + Directory + "/" + Baked,
							Path.Combine(ItemSource, Directory, Baked), StagedFileType.UFS);
					}
					if (System.IO.File.Exists(Source) && (!bBaked || Target.Type == TargetType.Editor))
					{
						RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/ItemPayloads/" + Directory + "/" + File,
							Source, StagedFileType.UFS);
					}
				}
			}
		}
		// Promoted worn garments and pieces (ADR 0056 section 7) stage the same way, from their home in
		// SourceArt/Mattekar/Worn (fetched by tools/garments/fetch_payloads.py, ADR 0052) into
		// Content/Mattekar/WornPayloads, which UAcWornGarments reads. The allowlist mirrors
		// tools/garments/payload_store.py FILES: a garment's meshes, palette.json, widths.json, hinges.json, mail.json, male.json, broad.json and
		// maps (with the region mask), a piece's maps per level.
		string WornSource = Path.GetFullPath(Path.Combine(ModuleDirectory,
			"..", "..", "..", "..", "SourceArt", "Mattekar", "Worn"));
		string WornCatalog = Path.Combine(WornSource, "registrations.json");
		if (File.Exists(WornCatalog))
		{
			ExternalDependencies.Add(WornCatalog);
			RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/WornPayloads/registrations.json",
				WornCatalog, StagedFileType.UFS);
			JsonObject Worn = JsonObject.Read(new FileReference(WornCatalog));
			if (Worn.GetIntegerField("version") != 1)
				throw new BuildException("Unsupported worn catalog version");
			List<string> WornRows = new List<string>();
			foreach (JsonObject Garment in Worn.GetObjectArrayField("garments"))
			{
				WornRows.Add(Garment.GetStringField("directory"));
			}
			JsonObject[] Pieces;
			if (Worn.TryGetObjectArrayField("pieces", out Pieces))
			{
				foreach (JsonObject Piece in Pieces)
				{
					WornRows.Add(Piece.GetStringField("directory"));
				}
			}
			string[] WornMaps = new string[] { "base-color.png", "normal.png", "roughness.png", "metallic.png",
				"regions-skin-cloth-metal.png", "mail.png", "ao.png" };
			HashSet<string> WornDirectories = new HashSet<string>();
			foreach (string Directory in WornRows)
			{
				if (Directory.Length > 64 || !Regex.IsMatch(Directory, "\\A[a-z0-9]+(?:-[a-z0-9]+)*\\z"))
					throw new BuildException("Invalid worn payload directory: " + Directory);
				if (!WornDirectories.Add(Directory))
					continue;
				List<string> WornFiles = new List<string> { "mesh.json", "palette.json", "widths.json", "hinges.json", "mail.json", "male.json", "broad.json",
					"lod1/mesh.json", "lod2/mesh.json", "lod3/mesh.json" };
				foreach (string Level in new string[] { "", "lod1/" })
				{
					if (System.IO.File.Exists(Path.Combine(WornSource, Directory, Level + "textures.json")))
						ExternalDependencies.Add(Path.Combine(WornSource, Directory, Level + "textures.json"));
					foreach (string Map in WornMaps)
						WornFiles.Add(Level + Map);
				}
				HashSet<string> Staged = new HashSet<string>();
				foreach (string File in WornFiles)
				{
					string Source = Path.Combine(WornSource, Directory, File);
					string Baked = File.EndsWith(".png") ? File.Substring(0, File.Length - 4) + ".dds" : null;
					bool bBaked = Baked != null && System.IO.File.Exists(Path.Combine(WornSource, Directory, Baked));
					if (bBaked)
					{
						RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/WornPayloads/" + Directory + "/" + Baked,
							Path.Combine(WornSource, Directory, Baked), StagedFileType.UFS);
						Staged.Add(Baked);
					}
					if (System.IO.File.Exists(Source) && (!bBaked || Target.Type == TargetType.Editor))
					{
						RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/WornPayloads/" + Directory + "/" + File,
							Source, StagedFileType.UFS);
						Staged.Add(File);
					}
				}
				// As the creature payloads: UBT never removes a file it no longer stages, and the runtime draws a map whenever
				// its file exists, so a map a re-release dropped would stay drawn. Editor only (see there).
				string StagedDirectory = Path.Combine(ModuleDirectory, "..", "..", "..", "..", "Content", "Mattekar",
					"WornPayloads", Directory);
				if (Target.Type == TargetType.Editor && System.IO.Directory.Exists(StagedDirectory))
				{
					foreach (string Stale in System.IO.Directory.GetFiles(StagedDirectory, "*", SearchOption.AllDirectories))
					{
						string Relative = Path.GetRelativePath(StagedDirectory, Stale).Replace('\\', '/');
						if (!Staged.Contains(Relative))
							System.IO.File.Delete(Stale);
					}
				}
			}
		}
		// The wide Olthoi room generator's authored recipe (#4432, tools/world_art/olthoi_recipe_payload.py)
		// stages like the item payloads: read from SourceArt in development, from Content when packaged.
		string OlthoiRecipe = Path.GetFullPath(Path.Combine(ModuleDirectory, "..", "..", "..", "..", "SourceArt",
			"Mattekar", "Rendition", "WorldArt", "Dungeons", "OlthoiWideRooms", "recipe_payload.bin"));
		// A clone without the LFS object holds a pointer file instead: stage only a real ACOR payload.
		if (IsOlthoiRecipePayload(OlthoiRecipe))
		{
			RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/OlthoiWideRooms/recipe_payload.bin",
				OlthoiRecipe, StagedFileType.UFS);
		}
		// Every runtime table under Resources/ (POIs, titles, music, lighting, weapon elements) is
		// read from the plugin directory at run time, so stage them all by pattern: a hand list
		// silently dropped new tables from packaged builds (#3290).
		RuntimeDependencies.Add(Path.Combine(PluginDirectory, "Resources") + "/.../*.json",
			StagedFileType.NonUFS);

		// Recorded instruments ship with the product. The manifest is tracked; the recordings
		// are fetched from the art-lab LFS store by its hashes (ADR 0048,
		// py -m tools.music.fetch_bank). A checkout that has not fetched them still builds and
		// runs without music; the release bundler refuses an incomplete bank.
		string MusicSource = Path.GetFullPath(Path.Combine(ModuleDirectory,
			"..", "..", "..", "..", "SourceArt", "Mattekar", "Audio", "Music"));
		string MusicManifest = Path.Combine(MusicSource, "manifest.json");
		ExternalDependencies.Add(MusicManifest);
		RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/Audio/Music/manifest.json",
			MusicManifest, StagedFileType.UFS);
		JsonObject MusicCatalog = JsonObject.Read(new FileReference(MusicManifest));
		int MissingMusic = 0;
		foreach (JsonObject Sample in MusicCatalog.GetObjectArrayField("samples"))
		{
			string File = Sample.GetStringField("file");
			if (!Regex.IsMatch(File, "\\A[A-Za-z0-9_-]+\\.wav\\z"))
				throw new BuildException("Invalid music sample filename: " + File);
			string Recording = Path.Combine(MusicSource, File);
			if (!System.IO.File.Exists(Recording))
			{
				++MissingMusic;
				continue;
			}
			RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/Audio/Music/" + File,
				Recording, StagedFileType.UFS);
		}
		if (MissingMusic > 0 && Target.Type != TargetType.Editor)
		{
			Logger.LogWarning("{Missing} music recordings are not fetched; this build has no music. " +
				"Run py -m tools.music.fetch_bank (ADR 0048).", MissingMusic);
		}

		// Prepared weather, bell and surf recordings are small
		// files tracked beside their manifest, so every checkout has them; a packaged build reads the
		// staged copy (AcPreparedSounds).
		foreach (string Folder in new[] { "Weather", "ShoGateBells", "Surf", "Wading", "Winter", "Spring", "Freshwater", "Autumn" })
		{
			string SoundSource = Path.GetFullPath(Path.Combine(ModuleDirectory,
				"..", "..", "..", "..", "SourceArt", "Mattekar", "Audio", Folder));
			string SoundManifest = Path.Combine(SoundSource, "manifest.json");
			ExternalDependencies.Add(SoundManifest);
			RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/Audio/" + Folder + "/manifest.json",
				SoundManifest, StagedFileType.UFS);
			JsonObject SoundCatalog = JsonObject.Read(new FileReference(SoundManifest));
			foreach (JsonObject Sound in SoundCatalog.GetObjectArrayField("sounds"))
			{
				string File = Sound.GetStringField("file");
				if (!Regex.IsMatch(File, "\\A[A-Za-z0-9_-]+\\.wav\\z"))
					throw new BuildException("Invalid " + Folder + " sound filename: " + File);
				RuntimeDependencies.Add("$(ProjectDir)/Content/Mattekar/Audio/" + Folder + "/" + File,
					Path.Combine(SoundSource, File), StagedFileType.UFS);
			}
		}

		// P0 Original View audio-route proof checks that every explicit route owns
		// a live mixer instance before accepting its BaseDefault/Master parent path.
		PublicDependencyModuleNames.Add("AudioMixer");
		// UAcRuntimeSoundWave subclasses USoundWaveProcedural, whose IAudioProxyDataFactory
		// implementation (CreateNewProxyData) lives in AudioExtensions; a subclass emits a vtable
		// that references it, so the module must link it (a plain NewObject<> use does not).
		PrivateDependencyModuleNames.Add("AudioExtensions");
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicSystemLibraries.Add("imm32.lib");
			// ADR 0054: the lobby's account passwords live in the Credential Manager (CredWriteW and friends).
			PublicSystemLibraries.Add("advapi32.lib");
			// #4679: the video memory meter reads the budget and usage Windows gives the process (QueryVideoMemoryInfo).
			PublicSystemLibraries.Add("dxgi.lib");
			// #8743: Find Target's Choose Sound opens the system file dialog (GetOpenFileNameW).
			PublicSystemLibraries.Add("comdlg32.lib");
			PublicSystemLibraries.Add("ole32.lib");
		}

		// ADR 0054: the lobby fetches the community server directory (HTTP) and parses it (XmlParser).
		PrivateDependencyModuleNames.AddRange(new string[] { "HTTP", "XmlParser" });

		// Slate input preprocessor: hides the cursor on raw RMB-down BEFORE the game
		// viewport acquires mouse capture, so capture takes the clean high-precision
		// raw-input path (no cursor-pin SetCursorPos that cancels look deltas).
		PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore" });

		// Runtime-generated landblock terrain (ADR 0003): a UProceduralMeshComponent heightmesh built
		// from the streamed terrain blob, so the full world has ground without per-landblock UE assets.
		PrivateDependencyModuleNames.Add("ProceduralMeshComponent");
		// A cooked mesh's triangle geometry is ray cast directly (AcWallReliefDepth).
		PrivateDependencyModuleNames.Add("Chaos");

		// FlushRenderingCommands (drain a texture's in-flight UpdateTextureRegions before the
		// Decal-overlay texture is recreated on a size change -- see UpdateOverlay, ADR 0008 B1a).
		PrivateDependencyModuleNames.Add("RenderCore");
		PrivateDependencyModuleNames.Add("Renderer");

		// IUpscalerModularFeature: stand a vendor upscaler aside for a debug view (AcUpscalerDebugViewGuard.h).
		PrivateDependencyModuleNames.Add("VirtualProduction");

		// Editor-only: face particle billboards at the ejected editor-viewport camera (F8 in PIE)
		// so effects read correctly while inspecting from other angles. UnrealEd gives GEditor +
		// GCurrentLevelEditingViewportClient; compiled out of packaged builds (no eject there).
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("UnrealEd");
			// The weather exemption audit's test reads the PIE page of the Message Log (#4596).
			PrivateDependencyModuleNames.Add("MessageLog");
			// The host's adapter addresses, allowed as Pixel Streaming origins (AcPixelStreamingOrigins.cpp).
			if (Target.Platform == UnrealTargetPlatform.Win64)
			{
				PublicSystemLibraries.Add("iphlpapi.lib");
			}

			// The opt-in -game MCP server (AcMcpServer.h). Gated on bBuildEditor, not on a -game
			// check: `-game` runs the EDITOR target's binary, so this covers it, while keeping the
			// NoRedist ModelContextProtocol plugin out of any packaged game build entirely.
			// These modules are Type:Runtime, so unlike ToolsetRegistry they load with GIsEditor false.
			// Also gated on the sources being present: the public mirror does not export them.
			if (File.Exists(Path.Combine(ModuleDirectory, "Private", "AcMcpServer.cpp")))
			{
				PrivateDependencyModuleNames.AddRange(new string[]
				{
					"ModelContextProtocol",       // IModelContextProtocolModule/Tool: server + tool registration
					"ModelContextProtocolEngine", // ShouldAutoStartServer / GetServerUrlPath: the engine's own flags
					"JsonUtilities",              // FJsonObjectWrapper, the base of FModelContextProtocolToolResult
				});
				// Private: its only consumers are this module's own Private/AcMcpServer.* and
				// Private/AcBridgeModule.cpp, so it has no business in dependent modules' command lines.
				PrivateDefinitions.Add("AC_WITH_MCP_SERVER=1");
			}
			else
			{
				PrivateDefinitions.Add("AC_WITH_MCP_SERVER=0");
			}
		}
		else
		{
			PrivateDefinitions.Add("AC_WITH_MCP_SERVER=0");
		}

		// The IPC contract shared with the x86 bridge DLL and the MCP server.
		// Module dir: <root>/ue/Plugins/AcBridge/Source/AcBridge -> contract at <root>/shared/include.
		PublicIncludePaths.Add(Path.GetFullPath(
			Path.Combine(ModuleDirectory, "..", "..", "..", "..", "..", "shared", "include")));
	}

	private static bool IsOlthoiRecipePayload(string FilePath)
	{
		if (!File.Exists(FilePath))
		{
			return false;
		}
		byte[] Magic = new byte[4];
		using (FileStream Stream = File.OpenRead(FilePath))
		{
			if (Stream.Read(Magic, 0, Magic.Length) != Magic.Length)
			{
				return false;
			}
		}
		return Magic[0] == (byte)'A' && Magic[1] == (byte)'C' && Magic[2] == (byte)'O' && Magic[3] == (byte)'R';
	}
}
