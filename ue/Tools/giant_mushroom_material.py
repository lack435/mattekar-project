"""Approved fungal pigment, local bioluminescence and damp cortex over native weather."""
from pathlib import Path
import unreal
from autumn_birch_material import build as tree_material
from material_graph_edit import batch,quiet,surface_node

SOURCE=Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'


def build(material):
 with batch(material) as graph:
  tree_material(material)
  quiet(material,'shading_model',unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
  for node in unreal.MaterialEditingLibrary.get_material_expressions(material):
   if not isinstance(node,unreal.MaterialExpressionCustom):continue
   label=node.get_editor_property('description')
   if label=='Ivory bark with horizontal lenticels; autumn leaf veins':
    position=unreal.MaterialEditingLibrary.create_material_expression(material,unreal.MaterialExpressionWorldPosition)
    quiet(position,'world_position_shader_offset',unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
    local=unreal.MaterialEditingLibrary.create_material_expression(material,unreal.MaterialExpressionTransformPosition)
    quiet(local,'transform_source_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    quiet(local,'transform_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
    unreal.MaterialEditingLibrary.connect_material_expressions(position,'',local,'')
    inputs=list(node.get_editor_property('inputs'));pin=unreal.CustomInput();quiet(pin,'input_name','LocalPosition');inputs.append(pin);quiet(node,'inputs',inputs)
    unreal.MaterialEditingLibrary.connect_material_expressions(local,'',node,'LocalPosition')
    quiet(node,'code',(SOURCE/'giant-mushroom-surface.hlsl').read_text(encoding='ascii'))
    quiet(node,'description','Old fungal plate skin, dark radial gills and fibrous stems')
   elif label=='Fine bark relief follows pigment features':
    quiet(node,'code',node.get_editor_property('code').replace('*.7*step(1.5,UV.x)','*(UV.x<1.5 ? .6 : .10)'))
  # Add the V9 finish to the accepted V8 geometry/pigment and existing weather.
  editing=unreal.MaterialEditingLibrary
  vertex=editing.create_material_expression(material,unreal.MaterialExpressionVertexColor)
  uv=editing.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate)
  clock=editing.create_material_expression(material,unreal.MaterialExpressionTime)
  phase=editing.create_material_expression(material,unreal.MaterialExpressionPerInstanceRandom)
  finish=surface_node(material,(SOURCE/'giant-mushroom-finish.hlsl').read_text(encoding='ascii'),
      dict(LocalPosition=local,Color=vertex,UV=uv,Time=clock,InstancePhase=phase),
      [('Emission',3),('Roughness',1),('Specular',1)])
  quiet(finish['Emission'],'description','Orange fungal bioluminescence and localized damp cortex')
  # The foliage graph already uses both MPC slots for native weather and wind.
  # Keep emission physical and local instead of displacing either collection.
  if not editing.connect_material_property(finish['Emission'],'',unreal.MaterialProperty.MP_EMISSIVE_COLOR):
   raise RuntimeError('Cannot connect fungal emission')
  wet=next(expression for expression in editing.get_material_expressions(material)
      if isinstance(expression,unreal.MaterialExpressionCustom)
      and expression.get_editor_property('description')=='Vegetation moving water film')
  for name,prop in [('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),('Specular',unreal.MaterialProperty.MP_SPECULAR)]:
   gate=editing.get_material_property_input_node(material,prop)
   if not isinstance(gate,unreal.MaterialExpressionStaticSwitchParameter):
    raise RuntimeError('Missing weather tier gate for '+name)
   if not editing.connect_material_expressions(finish[name],'',wet,'Dry'+name):
    raise RuntimeError('Cannot connect fungal weather input '+name)
   if not editing.connect_material_expressions(finish[name],'',gate,'False'):
    raise RuntimeError('Cannot connect fungal dry tier input '+name)
 if graph.errors:raise RuntimeError('Mushroom material: '+str(graph.errors))
 return material

