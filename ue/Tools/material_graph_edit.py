"""Build a material graph without recompiling it half-built (#2522, #2547).

set_editor_property notifies by default, and a notified expression edit runs its
material's PostEditChange: a shader recompile of whatever graph exists so far (with
missing-input errors for pins not yet connected) plus a render-state rebuild of every
component in every world, a live PIE scene included.

batch() is the general answer: inside it every edit keeps its notify, so each
expression still derives its own state (a texture's sampler type, a collection
parameter's id), but the material's recompile waits for the outermost batch to end
and then runs once. quiet() skips the notify entirely, for edits whose own
PostEditChange does nothing the compile needs; an edit to the material itself (its
flags) is compiled even inside a batch, so a batched builder sets those quietly.
"""
from contextlib import contextmanager

import unreal


class GraphBuild:
    """What `with batch(material) as build` yields: after the block, `errors` holds the
    compiler errors of the compile the batch ran (empty for a nested batch, which does not
    compile). A caller that must not keep a broken material checks it."""

    def __init__(self, material):
        self.material = material
        self.errors = []


@contextmanager
def batch(material):
    """Defer the material's recompile until the outermost batch on it ends, then compile once.

    Nested batches on the same material compile only at the outermost exit. A build that
    raises restores the material's previous state without compiling the broken graph.
    Anything other than a Material (a material function) passes straight through."""
    build = GraphBuild(material)
    if not isinstance(material, unreal.Material):
        yield build
        return
    library = unreal.AcMaterialGraphBuild
    previous = library.set_defers_graph_recompile(material, True)
    try:
        yield build
    except BaseException:
        library.set_defers_graph_recompile(material, previous)
        raise
    library.set_defers_graph_recompile(material, previous)
    if not previous:
        build.errors = list(unreal.MaterialEditingLibrary.recompile_material(material) or [])


def clear_expressions(material):
    """Delete every expression of `material` (a Material or a MaterialFunction), so a rebuild
    starts from an empty graph.

    The engine's delete_all_material_expressions (and its _in_function twin) deletes while
    iterating the live expression array, so it removes only about every other node: each
    in-place rebuild kept the previous graph's survivors as dead, uncompiled copies in the
    saved asset (#2673, #3634). Deleting from a snapshot removes them all."""
    editing = unreal.MaterialEditingLibrary
    if isinstance(material, unreal.MaterialFunction):
        for expression in list(editing.get_material_function_expressions(material)):
            editing.delete_material_expression_in_function(material, expression)
        return
    for expression in list(editing.get_material_expressions(material)):
        editing.delete_material_expression(material, expression)


class FunctionInterface:
    """The input and output nodes of a material function rebuilt in place (#3984).

    A caller's function-call node binds each pin to the Id of the function's input or output
    node, not to its name. Recreating those nodes, or deleting and recreating the function, gives
    them new Ids, and every caller that is not rebuilt too loses its connections and stops
    compiling. Opening an interface deletes the implementation nodes and keeps the saved pins;
    input() and output() return the saved node of that name (a new one only for a new pin), and
    finish() deletes the pins the builder no longer declares."""

    def __init__(self, function):
        editing = unreal.MaterialEditingLibrary
        self._function = function
        self._inputs, self._outputs, self._unclaimed = {}, {}, []
        for expression in list(editing.get_material_function_expressions(function)):
            if isinstance(expression, unreal.MaterialExpressionFunctionInput):
                self._inputs.setdefault(str(expression.get_editor_property("input_name")), expression)
                self._unclaimed.append(expression)
            elif isinstance(expression, unreal.MaterialExpressionFunctionOutput):
                self._outputs.setdefault(str(expression.get_editor_property("output_name")), expression)
                self._unclaimed.append(expression)
            else:
                editing.delete_material_expression_in_function(function, expression)

    def _claim(self, saved, name, cls, x, y):
        node = saved.pop(name, None)
        if node is None:
            node = unreal.MaterialEditingLibrary.create_material_expression_in_function(
                self._function, cls, x, y)
        else:
            self._unclaimed.remove(node)
        return node

    def input(self, name, input_type, x, y):
        """The function input `name` of `input_type`, with no preview default unless the builder
        sets one (a kept node is reset, so a rebuild matches a fresh build)."""
        node = self._claim(self._inputs, name, unreal.MaterialExpressionFunctionInput, x, y)
        node.set_editor_property("input_name", name)
        node.set_editor_property("input_type", input_type)
        node.set_editor_property("use_preview_value_as_default", False)
        return node

    def output(self, name, x, y):
        node = self._claim(self._outputs, name, unreal.MaterialExpressionFunctionOutput, x, y)
        node.set_editor_property("output_name", name)
        return node

    def finish(self):
        """Delete the saved pins this build did not declare (and any duplicate of a name)."""
        for node in self._unclaimed:
            unreal.MaterialEditingLibrary.delete_material_expression_in_function(self._function, node)
        self._unclaimed = []


def surface_tail(outputs):
    """The last line of a surface node's code: copy each additional output, return the first."""
    return ''.join('MkOut' + name + '=' + name + ';' for name, _ in outputs[1:]) + \
        'return ' + outputs[0][0] + ';'


def surface_node(material, code, bindings, outputs):
    """Evaluate a surface shader body once, for every material property it feeds (#2542).

    One Custom node returns the first of `outputs` and carries the rest as additional
    outputs; a node per output copied the whole body, which the compiler only partly
    merged. `outputs` is an ordered sequence of (local name, width 1 or 3) that `code`
    declares, and `bindings` maps each input name to an expression or to an
    (expression, output pin) pair. Returns {output name: node}: the Custom node for
    the first output, and for each other a component mask of its own, so a composer
    that reads a property's input node and links its default output keeps working."""
    editing = unreal.MaterialEditingLibrary
    widths = {1: unreal.CustomMaterialOutputType.CMOT_FLOAT1,
              3: unreal.CustomMaterialOutputType.CMOT_FLOAT3}
    custom = editing.create_material_expression(material, unreal.MaterialExpressionCustom)
    inputs = []
    for name in bindings:
        item = unreal.CustomInput()
        item.set_editor_property('input_name', name)
        inputs.append(item)
    quiet(custom, 'inputs', inputs)
    quiet(custom, 'output_type', widths[outputs[0][1]])
    additional = []
    for name, width in outputs[1:]:
        item = unreal.CustomOutput()
        item.set_editor_property('output_name', 'MkOut' + name)
        item.set_editor_property('output_type', widths[width])
        additional.append(item)
    # Notified: the node builds its output pins on this change. A batch still defers
    # the material's recompile.
    custom.set_editor_property('additional_outputs', additional)
    quiet(custom, 'code', code + '\n' + surface_tail(outputs))
    for name, binding in bindings.items():
        source, pin = binding if isinstance(binding, tuple) else (binding, '')
        if not editing.connect_material_expressions(source, pin, custom, name):
            raise RuntimeError('Cannot connect surface input ' + name)
    nodes = {outputs[0][0]: custom}
    for name, width in outputs[1:]:
        mask = editing.create_material_expression(material, unreal.MaterialExpressionComponentMask)
        # Every channel set: a new mask defaults to R and G, a float2 that only a
        # property input would truncate.
        for channel, enabled in (('r', True), ('g', width == 3), ('b', width == 3), ('a', False)):
            quiet(mask, channel, enabled)
        if not editing.connect_material_expressions(custom, 'MkOut' + name, mask, ''):
            raise RuntimeError('Cannot connect surface output ' + name)
        nodes[name] = mask
    return nodes


def quiet(obj, name, value):
    """Set an editor property without the pre/post edit notifications."""
    obj.set_editor_property(name, value, unreal.PropertyAccessChangeNotifyMode.NEVER)


def mesh_position(material, world):
    """`world` (a WorldPosition node) in the placed mesh's own frame (#2531).

    Local space is the primitive's frame: on an instanced (ISM/HISM) component every
    instance shares the component origin and rotation, so a mesh-anchored pattern slides
    across the instances. Instance space is each placed instance's own frame, and for a
    single static mesh component it is the same as Local space."""
    editing = unreal.MaterialEditingLibrary
    model = editing.create_material_expression(material, unreal.MaterialExpressionTransformPosition)
    # Neither space is periodic or first-person, so the flags this node's
    # PostEditChange derives keep their defaults and quiet is equivalent.
    quiet(model, 'transform_source_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    quiet(model, 'transform_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
    if not editing.connect_material_expressions(world, '', model, ''):
        raise RuntimeError('Cannot connect the mesh position')
    return model


def interpolated(material, position):
    """`position` evaluated per vertex and interpolated, for a surface node that differentiates it.

    The pixel shader rebuilds world position from depth, so ddx/ddy of it carry per-pixel noise.
    A face normal or tangent frame derived from those derivatives and then dotted with a position
    (planar shingle, plank and plaster projections) multiplies that noise by the distance from the
    origin, and the pattern smears and shimmers under temporal AA. An interpolated position is
    exact on a flat face, so its derivatives give a steady frame. It is the rest (pre world
    position offset) position, and pixel-shader only: never feed the result to a vertex input."""
    editing = unreal.MaterialEditingLibrary
    node = editing.create_material_expression(material, unreal.MaterialExpressionVertexInterpolator)
    if not editing.connect_material_expressions(position, '', node, ''):
        raise RuntimeError('Cannot interpolate the surface position')
    return node


def model_normal(material):
    """Give the surface node whose code reads `ModelNormal` the vertex normal in the mesh's own
    frame, the frame mesh_position samples in (#2759).

    Projections sampled at mesh_position coordinates must be blended by a normal in that frame;
    blending them by the world normal picks an edge-on projection once a placement is rotated
    and stretches the texture into bands. The pre-skinned normal is the mesh vertex normal
    itself, so unlike a world normal transformed back it stays exact under non-uniform scale.
    It is vertex-shader only, so it reaches the pixel through an interpolator."""
    editing = unreal.MaterialEditingLibrary
    surface = next(expression for expression in editing.get_material_expressions(material)
                   if isinstance(expression, unreal.MaterialExpressionCustom)
                   and 'ModelNormal' in expression.get_editor_property('code'))
    normal = editing.create_material_expression(material, unreal.MaterialExpressionPreSkinnedNormal)
    interpolated = editing.create_material_expression(material, unreal.MaterialExpressionVertexInterpolator)
    pin = unreal.CustomInput()
    quiet(pin, 'input_name', 'ModelNormal')
    quiet(surface, 'inputs', [*surface.get_editor_property('inputs'), pin])
    if not (editing.connect_material_expressions(normal, '', interpolated, '') and
            editing.connect_material_expressions(interpolated, '', surface, 'ModelNormal')):
        raise RuntimeError('Cannot connect the model normal')
    return surface


def require_no_play_session(action):
    """Refuse a material rebuild while PIE renders: prepare it before Play."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError(action + ' would rebuild materials inside a running PIE scene; '
                           'build them before Play (#2522)')
