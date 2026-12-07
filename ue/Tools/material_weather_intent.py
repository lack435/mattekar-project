"""Declare a world material's weather intent before saving it (issue #2770).

Every lit opaque/masked Material under /Game/Mattekar/Rendition or /Game/Mattekar/RuntimeContent
either composes the object weather stage with its tier gates (surface_weather_graph.compose_wet_only,
or UAcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather for foliage), or carries a declared
exemption on the asset: MattekarWeather=Exempt:<reason>. PromoteHoltburgMaterial refuses a material
that has neither, the editor's data validation flags one on save, and the
Mattekar.SurfaceResponse.WorldMaterialWeather automation sweep fails on any that slips through.

Reasons are lowercase words joined by '-'. In use: interior, sheltered, emissive, glass, liquid,
particle, marker, character, water, snow-shell, and pending-backfill for exteriors that predate the
rule and still need their weather stage composed.
"""
import unreal

_LIBRARY = unreal.AcWorldMaterialWeatherLibrary


def exempt(material, reason):
    """Tag material as deliberately dry. Call before promoting or saving it.

    'interior' only for an env cell's own room geometry, and 'sheltered' only for faces the finish's own
    model covers wherever it stands (a bridge's soffit) (issues #4591, #4596). A finish a
    placed Setup or model wears -- a door, wall, sign, fixture or prop, indoors or out -- can stand
    anywhere, as another static placement or the same Setup spawned by the server, so it composes the
    weather stage instead (exterior()), whose coverage keeps its sheltered placements dry. A finish that
    takes no weather wherever it stands says why: emissive, liquid, hidden. The editor logs a placed
    object wearing an interior master (FAcWeatherExemptionAudit)."""
    if not _LIBRARY.set_weather_exemption(material, reason):
        raise ValueError(f"invalid weather exemption {reason!r} for {material}: "
                         "use lowercase words joined by '-'")
    return material


def exterior(material, response):
    """Compose material's gated exterior weather stage instead of declaring it dry, and drop any old
    exemption. The stage stays off until its owner binds the slot to a placement's weather
    (UAcWorldStreamer::BindAuthoredExteriorWeather, or a mirrored object's own pass), and that weather's
    coverage keeps a roofed or indoor placement dry, so a finish any placement can wear composes it
    (#4596). response: authored_roof_weather.STONE, OAK, IRON or PLASTER."""
    import authored_roof_weather
    clear(material)
    authored_roof_weather.compose_exterior(material, {'response': response})
    unreal.MaterialEditingLibrary.recompile_material(material)
    return material


def clear(material):
    """Drop a declared exemption, once the material composes the weather stage."""
    return _LIBRARY.clear_weather_exemption(material)


def exemption(material):
    """The raw MattekarWeather value ('Exempt:<reason>'), or ''."""
    return str(_LIBRARY.get_weather_exemption(material))


def require(material, asset_path):
    """Raise unless material, saved at asset_path, satisfies the world-material weather rule."""
    problem = str(_LIBRARY.check_world_material_weather(material, asset_path))
    if problem:
        raise RuntimeError(problem)
    return material
