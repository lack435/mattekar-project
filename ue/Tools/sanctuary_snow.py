"""Snow retention on the steep battered stone of the Sanctuary trial."""

import unreal as u


def snow_pockets(
    custom, node, connect, stone, grit, *, mortar=None, floor=None, carving=None
):
    """Veto a continuous film, preserving flat tops and exposed ledges.

    Use the unperturbed slope for the wall band. The weather graph still tests the
    relief normal, exposure and shelter at each surviving pocket. A carved seal has
    its own depth map instead of the wall joints behind it.
    """
    # Read a second octave from the same quarry grain. Unlike a world-space
    # sine field this follows the surface and cannot align into diagonal rows.
    patch = node("TextureSample")
    patch.set_editor_property("texture", grit.get_editor_property("texture"))
    patch.set_editor_property("sampler_type", u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    chart = node("TextureCoordinate")
    chart.set_editor_property("u_tiling", .61)
    chart.set_editor_property("v_tiling", .83)
    connect(chart, "", patch, "UVs")
    inputs = dict(
        Pocket=(patch, "RGB"),
        Rough=(stone, "A"),
        Up=(node("VertexNormalWS"), ""),
        Point=(node("WorldPosition"), ""),
        Rock=(stone, "RGB"),
        Grit=(grit, "RGB"),
    )
    edge = "smoothstep(.171, .246, Rock.r)"
    if mortar is not None:
        inputs["Bed"] = (mortar, "RGB")
        edge = "max(Bed.r, .64 * sqrt(saturate(Bed.g)))"
    if floor is not None:
        inputs["Floor"] = floor if isinstance(floor, tuple) else (floor, "G")
    relief = ""
    if carving is not None:
        vertex, cuts = carving
        inputs.update(Key=(vertex, "A"), Cut=(cuts, "B"))
        relief = """
        float seal = 1. - smoothstep(.01, .08, abs(Key - .5));
        float hollowSeal = 1. - smoothstep(.29, .68, Cut);
        edge = lerp(edge, hollowSeal, seal);
        hollow = lerp(hollow, .13 * hollowSeal - .075, seal);
        steep *= 1.-seal;
        skirt = lerp(skirt, 1. - smoothstep(.68, .90, Up.z), seal);
        """
    pockets = custom(
        """
        float edge = """
        + edge
        + """;
        float hollow = .131 - Rock.g;
        // A change across the height of the wall is a bed. A change
        // across its width is an upright joint. Use the surface gradient
        // in world space so that turning the camera cannot rotate the test.
        float3 dx=ddx(Point), dy=ddy(Point);
        float3 along = ddy(edge)*dx - ddx(edge)*dy;
        float rise = abs(along.z)*rsqrt(1.e-7 + dot(along,along));
        float ledge = 1.-smoothstep(.21,.63,rise);
        float steep = 1.-smoothstep(.28,.39,Up.z);
        float skirt = 1.-smoothstep(.71,.91,Up.z);
        """
        + relief
        + """
        float surface = .571 - Grit.b + .55 * (.5 - Grit.r);
        float catchment = surface + 1.76 * (.572 - Pocket.b) + .33 * (Rough - .74)
                         + .42 * hollow + .124 * edge;
        float shelf = surface + 1.76*(.572-Pocket.b) + .068*edge*ledge;
        float pocket = smoothstep(.043, .078, catchment);
        pocket = lerp(pocket, smoothstep(.093,.140,shelf)*(.07+.93*ledge), steep);
        return skirt * (1. - pocket)"""
        + (" * (1. - Floor);" if floor is not None else ";"),
        inputs,
    )
    # The shared-material factory returns a (node, pin) connection.
    if isinstance(pockets, tuple):
        pockets = pockets[0]
    pockets.set_editor_property("output_type", u.CustomMaterialOutputType.CMOT_FLOAT1)
    return pockets


def trim_pockets(custom, node, fine, coarse, relief):
    """Retain snow in carved lows and on the upward-facing lips only."""
    # The single-stone frame uses a world projection, the relief panels
    # have a separate UV atlas. Both already supply grain and height.
    weight = custom(
        """
        float grain=.57-Fine.b+.6*(.5-Fine.r)+1.3*(.57-Coarse.b);
        float catchment = grain + .086*(1.-saturate(Relief))
                              + .058*smoothstep(.11,.68,Up.z);
        float retained = smoothstep(.121,.165,catchment);
        return 1.-retained;
        """,
        dict(Fine=fine, Coarse=coarse, Relief=relief, Up=(node("VertexNormalWS"), "")),
    )
    if isinstance(weight, tuple):
        weight = weight[0]
    weight.set_editor_property("output_type", u.CustomMaterialOutputType.CMOT_FLOAT1)
    return weight
