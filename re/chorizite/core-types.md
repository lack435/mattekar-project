# Core Primitive Types

Fundamental shared types: Position, Frame, Vector3, Quaternion, Plane, BBox, CSphere, property-value types, and other primitives every other struct builds on.

Source: `Chorizite.NativeClientBootstrapper/AcClient/_AcClient.cs`, `_Todo.cs`, `DB.cs`, `Physics.cs`

---

## Structs

### Vector3 (AcClient namespace)

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | x | Single | |
| 2 | y | Single | |
| 3 | z | Single | |

Offsets: 0, 4, 8 (all 4-byte floats).

#### Vector3 Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| operator_plus | 0x0043D8B0 | 0x03D8B0 | thiscall | `Vector3* Vector3::operator+(Vector3* result, Vector3* _rhs)` |
| operator_minus | 0x0043D8E0 | 0x03D8E0 | thiscall | `Vector3* Vector3::operator-(Vector3* result, Vector3* _rhs)` |
| operator_equals_divide | 0x00451AE0 | 0x051AE0 | thiscall | `void Vector3::operator/=(float _rhs)` |
| Normalize | 0x0043E880 | 0x03E880 | thiscall | `void Vector3::Normalize()` |
| operator_divide | 0x00455F00 | 0x055F00 | thiscall | `Vector3* Vector3::operator/(Vector3* result, float _rhs)` |
| operator_not_equal | 0x0045FAD0 | 0x05FAD0 | thiscall | `bool Vector3::operator!=(Vector3* _rhs)` |
| ToFileNode | (unverified) | -- | thiscall | `bool Vector3::ToFileNode(PFileNode* _pNode)` -- candidates: .text:0065B6E0 |
| FromFileNode | (unverified) | -- | thiscall | `bool Vector3::FromFileNode(PFileNode* _pNode)` -- candidates: .text:0065B750 |

---

### AC1Legacy::Vector3

Wraps `AcClient::Vector3` with additional methods. Layout identical (same single `a0` field = embedded `AcClient::Vector3`).

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | a0 | AcClient.Vector3 | embedded base |

#### AC1Legacy::Vector3 Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| operator_is_equal | 0x0050A9E0 | 0x10A9E0 | thiscall | `bool Vector3::operator==(Vector3* v)` |
| operator_minus | 0x00452500 | 0x052500 | thiscall | `Vector3* Vector3::operator-(Vector3* result, Vector3* b)` |
| UnPack | 0x00517040 | 0x117040 | thiscall | `int Vector3::UnPack(void** addr, unsigned int size)` |
| get_heading | 0x004576F0 | 0x0576F0 | thiscall | `float Vector3::get_heading()` |
| get_pitch | 0x00457750 | 0x057750 | thiscall | `float Vector3::get_pitch()` |
| is_zero | 0x0050F280 | 0x10F280 | thiscall | `int Vector3::is_zero()` |
| magnitude | 0x00452410 | 0x052410 | thiscall | `float Vector3::magnitude()` |
| normalize | 0x00452440 | 0x052440 | thiscall | `Vector3* Vector3::normalize(Vector3* result)` |
| normalize_check_small | 0x004524A0 | 0x0524A0 | thiscall | `int Vector3::normalize_check_small()` |

---

### Vector4

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | x | Single | |
| 2 | y | Single | |
| 3 | z | Single | |
| 4 | w | Single | |

Offsets: 0, 4, 8, 12.

---

### Plane

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | N | Vector3 | normal |
| 2 | d | Single | distance |

Offsets: 0, 12 (N expands to 12 bytes inline).

---

### CSphere

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | center | Vector3 | |
| 2 | radius | Single | |

Offsets: 0, 12.

---

### BBox

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | m_vMin | Vector3 | |
| 2 | m_vMax | Vector3 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

### CCylSphere

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | low_pt | Vector3 | base center |
| 2 | height | Single | |
| 3 | radius | Single | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

### Frame

Contains quaternion + cached 3x3 rotation matrix + origin.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | qw | Single | quaternion w |
| 2 | qx | Single | quaternion x |
| 3 | qy | Single | quaternion y |
| 4 | qz | Single | quaternion z |
| 5 | m_fl2gv[9] | fixed Single[9] | cached rotation matrix (3x3) |
| 6 | m_fOrigin | Vector3 | translation |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline. Fixed array `m_fl2gv` is 36 bytes.

#### Frame Enum

```
FrameInitializationEnum : UInt32
  FRAME_NO_INITIALIZATION = 0x0
```

#### Frame Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| set_rotate | 0x00535DC0 | 0x135DC0 | thiscall | `void Frame::set_rotate(float qw, float qx, float qy, float qz)` |
| is_equal | 0x00424E90 | 0x024E90 | thiscall | `int Frame::is_equal(Frame* rhs)` |
| globaltolocal | 0x004526C0 | 0x0526C0 | thiscall | `Vector3* Frame::globaltolocal(Vector3* result, Vector3* in)` |
| Pack | 0x00535E70 | 0x135E70 | thiscall | `unsigned int Frame::Pack(void** addr, unsigned int size)` |
| rotate | 0x004525F0 | 0x0525F0 | thiscall | `void Frame::rotate(Vector3* w)` |
| combine (f1+AFrame+scale) | 0x00519B00 | 0x119B00 | thiscall | `void Frame::combine(Frame* _f1, AFrame* _f2, Vector3* scale)` |
| grotate | 0x005364E0 | 0x1364E0 | thiscall | `void Frame::grotate(Vector3* w)` |
| euler_set_rotate | 0x00536930 | 0x136930 | thiscall | `void Frame::euler_set_rotate(float x, float y, float z, int _order)` |
| set_heading | 0x00536B80 | 0x136B80 | thiscall | `void Frame::set_heading(float degrees)` |
| globaltolocalvec | (unverified) | -- | thiscall | `Vector3* Frame::globaltolocalvec(Vector3* result, Vector3* in)` -- candidates: .text:00452550 |
| combine (f1+AFrame) | 0x00525D80 | 0x125D80 | thiscall | `void Frame::combine(Frame* _f1, AFrame* _f2)` |
| IsValid | 0x00535C10 | 0x135C10 | thiscall | `int Frame::IsValid()` |
| get_vector_heading | 0x00536460 | 0x136460 | thiscall | `Vector3* Frame::get_vector_heading(Vector3* result)` |
| is_quaternion_equal | 0x00424ED0 | 0x024ED0 | thiscall | `int Frame::is_quaternion_equal(Frame* rhs)` |
| close_rotation | 0x00455E90 | 0x055E90 | cdecl | `int Frame::close_rotation(Frame* f1, Frame* f2, float epsilon)` |
| interpolate_origin | 0x00536030 | 0x136030 | thiscall | `void Frame::interpolate_origin(Frame* from, Frame* to, float t)` |
| subtract2 | 0x00536390 | 0x136390 | thiscall | `void Frame::subtract2(Frame* _f1, Frame* _f2)` |
| localtoglobal | 0x00452660 | 0x052660 | thiscall | `Vector3* Frame::localtoglobal(Vector3* result, Vector3* in)` |
| combine (f1+f2) | 0x00512DE0 | 0x112DE0 | thiscall | `void Frame::combine(Frame* _f1, Frame* _f2)` |
| interpolate_rotation | 0x005360D0 | 0x1360D0 | thiscall | `void Frame::interpolate_rotation(Frame* from, Frame* to, float t)` |
| set_vector_heading | 0x00536AF0 | 0x136AF0 | thiscall | `void Frame::set_vector_heading(Vector3* heading)` |
| UnPack | 0x00535EE0 | 0x135EE0 | thiscall | `int Frame::UnPack(void** addr, unsigned int size)` |
| Serialize | 0x00535F70 | 0x135F70 | thiscall | `void Frame::Serialize(Archive* io_archive)` |
| subtract1 | 0x00536260 | 0x136260 | thiscall | `void Frame::subtract1(Frame* _f1, AFrame* _f2)` |
| cache_quaternion | 0x00536610 | 0x136610 | thiscall | `void Frame::cache_quaternion()` |
| __Ctor | 0x00424CE0 | 0x024CE0 | thiscall | `Frame::Frame()` |
| operator_equals | 0x00425F10 | 0x025F10 | thiscall | `Frame& Frame::operator=(Frame const&)` |
| cache | 0x00535B30 | 0x135B30 | thiscall | `void Frame::cache()` |
| IsValidExceptForHeading | 0x00535D20 | 0x135D20 | thiscall | `int Frame::IsValidExceptForHeading()` |
| localtoglobalvec | 0x00452530 | 0x052530 | thiscall | `Vector3* Frame::localtoglobalvec(Vector3* result, Vector3* in)` |
| get_heading | 0x005364A0 | 0x1364A0 | thiscall | `float Frame::get_heading()` |
| rotate_around_axis_to_vector | 0x00536780 | 0x136780 | thiscall | `void Frame::rotate_around_axis_to_vector(int axis_num, Vector3* dir)` |

---

### AFrame

Compact frame: origin + quaternion, no cached matrix. Used in animation pose data.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | m_fOrigin | Vector3 | translation |
| 2 | qw | Single | |
| 3 | qx | Single | |
| 4 | qy | Single | |
| 5 | qz | Single | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

### Position

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | packObj | PackObj | vtable ptr base |
| 2 | objcell_id | UInt32 | landblock cell (high 16 = landblock x/y, low 16 = cell) |
| 3 | frame | Frame | local-frame within cell |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

### PackObj

Base for all pack-serializable objects.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | vfptr | PackObj.Vtbl* | vtable |

#### PackObj Vtbl

| name | C++ signature |
|---|---|
| __vecDelDtor | `void* __thiscall(PackObj* this, unsigned int)` |

#### PackObj Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| ALIGN_PTR (size out) | 0x00500610 | 0x100610 | cdecl | `int PackObj::ALIGN_PTR(void** ptr, unsigned int* size)` |
| ALIGN_PTR (ret uint) | 0x004FD1B0 | 0x0FD1B0 | cdecl | `unsigned int PackObj::ALIGN_PTR(void** ptr)` |
| GET_SIZE_LEFT | 0x00526D90 | 0x126D90 | cdecl | `unsigned int PackObj::GET_SIZE_LEFT(void* addr, void* start, unsigned int size)` |
| GetPackSize | 0x00401090 | 0x001090 | thiscall | `unsigned int PackObj::GetPackSize()` |
| UNPACK_TYPE | 0x004FD180 | 0x0FD180 | cdecl | `int PackObj::UNPACK_TYPE(int* data_r, void** buffer_vpr, unsigned int* size_r)` |
| VERIFY_ADDR | 0x00526DB0 | 0x126DB0 | cdecl | `int PackObj::VERIFY_ADDR(void* addr, void* start, unsigned int size)` |

---

### Turbine_RefCount

Base ref-counted object.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | vfptr | _Vtbl* | vtable (shared _Vtbl) |
| 2 | m_cRef | UInt32 | reference count |

#### Turbine_RefCount Globals

| name | VA | RVA | type |
|---|---|---|---|
| __scaDelDtor (fn ptr) | 0x00401C30 | 0x001C30 | `void* __thiscall(Turbine_RefCount*, UInt32)` |

---

### Matrix4

4x4 row-major float matrix.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | _11 | Single | row 0 col 0 |
| 2 | _12 | Single | |
| 3 | _13 | Single | |
| 4 | _14 | Single | |
| 5 | _21 | Single | row 1 col 0 |
| 6 | _22 | Single | |
| 7 | _23 | Single | |
| 8 | _24 | Single | |
| 9 | _31 | Single | row 2 col 0 |
| 10 | _32 | Single | |
| 11 | _33 | Single | |
| 12 | _34 | Single | |
| 13 | _41 | Single | row 3 col 0 |
| 14 | _42 | Single | |
| 15 | _43 | Single | |
| 16 | _44 | Single | |

Offsets: 0-60 (4 bytes each).

#### Matrix4 Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Multiply_C | 0x0043D9C0 | 0x03D9C0 | thiscall | `void Matrix4::Multiply_C(Matrix4* a, Matrix4* b)` |
| TransformVector_C | 0x0043D940 | 0x03D940 | thiscall | `void Matrix4::TransformVector_C(Vector3* src, Vector3* dst)` |
| Adjoint | (unverified) | -- | thiscall | `void Matrix4::Adjoint(Matrix4* src)` -- candidates: .text:0065D210 |
| AreEqual | (unverified) | -- | cdecl | `bool Matrix4::AreEqual(Matrix4* _mA, Matrix4* _mB)` -- candidates: .text:0065D5A0 |
| CalcDeterminant | (unverified) | -- | thiscall | `float Matrix4::CalcDeterminant()` -- candidates: .text:0065CE70 |
| Inverse | (unverified) | -- | thiscall | `float Matrix4::Inverse(Matrix4* src)` -- candidates: .text:0065D760 |
| RotateX | (unverified) | -- | thiscall | `void Matrix4::RotateX(float radians)` -- candidates: .text:0065D0D0 |
| RotateY | (unverified) | -- | thiscall | `void Matrix4::RotateY(float radians)` -- candidates: .text:0065D120 |
| RotateZ | (unverified) | -- | thiscall | `void Matrix4::RotateZ(float radians)` -- candidates: .text:0065D170 |
| Scale | (unverified) | -- | thiscall | `void Matrix4::Scale(float x, float y, float z)` -- candidates: .text:0065D1C0 |
| Translate3 | (unverified) | -- | thiscall | `void Matrix4::Translate3(float x, float y)` -- candidates: .text:0065D080 |
| Translate | (unverified) | -- | thiscall | `void Matrix4::Translate(float x, float y, float z)` -- candidates: .text:0065D030 |
| NULL_MATRIX4 (global) | (unverified) | -- | -- | `Matrix4 Matrix4::NULL_MATRIX4` -- candidates: .data:008F7650 |

---

### Box2D

2D integer AABB (screen space).

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | m_x0 | Int32 | |
| 2 | m_y0 | Int32 | |
| 3 | m_x1 | Int32 | |
| 4 | m_y1 | Int32 | |

Offsets: 0, 4, 8, 12.

---

### Vec2D

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | x | Single | |
| 2 | y | Single | |

Offsets: 0, 4.

---

### CVec2Duv

UV texture coordinate.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | u | Single | |
| 2 | v | Single | |

Offsets: 0, 4.

---

### Vec2Dscreen

Homogeneous screen-space vertex.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | vertex_w | AC1Legacy.Vector3 | perspective-divided position |
| 2 | w | Single | homogeneous w |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

### CVertex

Render vertex with 5 reserved DWORDs (likely UV sets / normals, not yet mapped).

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | x | Single | |
| 2 | y | Single | |
| 3 | z | Single | |
| 4 | reserve4 | UInt32 | unknown |
| 5 | reserve5 | UInt32 | unknown |
| 6 | reserve6 | UInt32 | unknown |
| 7 | reserve7 | UInt32 | unknown |
| 8 | reserve8 | UInt32 | unknown |

Offsets: 0, 4, 8, 12, 16, 20, 24, 28.

---

### CVertexArray

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | vertex_memory | void* | raw allocation |
| 2 | bbox | BBox | axis-aligned bounding box |
| 3 | vertex_type | VertexType | enum (type unknown, 4 bytes assumed) |
| 4 | num_vertices | UInt32 | |
| 5 | vertices | CVertex* | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

### CTriangleStrip

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | num_indices | UInt32 | |
| 2 | indices | UInt16* | |

Offsets: 0, 4.

---

### CPolygon

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | vertices | CVertex** | |
| 2 | vertex_ids | UInt16* | |
| 3 | screen | Vec2Dscreen** | |
| 4 | poly_id | Int16 | |
| 5 | num_pts | byte | |
| 6 | stippling | byte | |
| 7 | sides_type | Int32 | |
| 8 | pos_uv_indices | byte* | |
| 9 | neg_uv_indices | byte* | |
| 10 | pos_surface | UInt16 | |
| 11 | neg_surface | UInt16 | |
| 12 | plane | Plane | embedded Plane |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

### RGBColor

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | r | Single | |
| 2 | g | Single | |
| 3 | b | Single | |

Offsets: 0, 4, 8.

---

### RGBAColor

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | r | Single | |
| 2 | g | Single | |
| 3 | b | Single | |
| 4 | a | Single | |

Offsets: 0, 4, 8, 12.

---

### _D3DCOLORVALUE

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | r | Single | |
| 2 | g | Single | |
| 3 | b | Single | |
| 4 | a | Single | |

Offsets: 0, 4, 8, 12.

---

### _D3DMATERIAL9

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | Diffuse | _D3DCOLORVALUE | 16 bytes |
| 2 | Ambient | _D3DCOLORVALUE | |
| 3 | Specular | _D3DCOLORVALUE | |
| 4 | Emissive | _D3DCOLORVALUE | |
| 5 | Power | Single | specular power |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

### QualifiedDataID

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | Type | UInt32 | DAT file type category |
| 2 | ID | UInt32 | `IDClass<_tagDataID,32,0>` |

Offsets: 0, 4.

---

### TResult

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | m_val | UInt32 | HRESULT-like result code |

---

### _GUID

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | Data1 | UInt32 | |
| 2 | Data2 | UInt16 | |
| 3 | Data3 | UInt16 | |
| 4 | Data4[8] | fixed Byte[8] | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

### Turbine_GUID

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | m_data1 | UInt32 | |
| 2 | m_data2 | UInt16 | |
| 3 | m_data3 | UInt16 | |
| 4 | m_data4[8] | fixed Char[8] | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

### CTimestamp\<T\>

Generic timestamp wrapper.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | m_timestamp | T | instantiated with various numeric types |

---

### PTR\<A\>

Thin pointer wrapper.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | ptr | A* | |

---

### tagRECT (Win32 mirror)

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | left | UInt32 | |
| 2 | top | UInt32 | |
| 3 | right | UInt32 | |
| 4 | bottom | UInt32 | |

Offsets: 0, 4, 8, 12.

---

### tagPOINT (Win32 mirror)

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | x | Int32 | |
| 2 | y | Int32 | |

Offsets: 0, 4.

---

### _iobuf (CRT FILE mirror)

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | _ptr | Char* | |
| 2 | _cnt | Int32 | |
| 3 | _base | Char* | |
| 4 | _flag | Int32 | |
| 5 | _file | Int32 | |
| 6 | _Charbuf | Int32 | |
| 7 | _bufsiz | Int32 | |
| 8 | _tmpfname | Char* | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

## Property Value Types

All property value types embed `BasePropertyValue` as first field (which embeds `Turbine_RefCount` vtable + m_cRef).

### BasePropertyValue

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | _ref | Turbine_RefCount | vtable + ref count |

#### BasePropertyValue Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| GetValueAsString | 0x0042B860 | 0x02B860 | thiscall | `byte GetValueAsString(BasePropertyDesc* desc, PStringBase<byte>* name, byte format)` |

---

### EnumPropertyValue

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | basePropertyValue | BasePropertyValue | |
| 2 | m_value | UInt32 | enum ordinal |

#### EnumPropertyValue Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| GetValueAsString | 0x0042B860 | 0x02B860 | thiscall | `byte GetValueAsString(BasePropertyDesc* desc, PStringBase<byte>* name, byte format)` |

---

### BoolPropertyValue

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | basePropertyValue | BasePropertyValue | |
| 2 | m_value | bool | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

#### BoolPropertyValue Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| InqBool | 0x00423AF0 | 0x023AF0 | thiscall | `byte InqBool(byte* val)` |

---

### IntegerPropertyValue

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | basePropertyValue | BasePropertyValue | |
| 2 | m_value | Int32 | |

---

### LongIntegerPropertyValue

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | basePropertyValue | BasePropertyValue | |
| 2 | m_value | Int64 | 8-byte long |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

---

### DataFilePropertyValue

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | basePropertyValue | BasePropertyValue | |
| 2 | m_value | UInt32 | data file ID |

---

### ArrayPropertyValue

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | basePropertyValue | BasePropertyValue | |
| 2 | m_value | SmartArray\<BaseProperty\> | |

---

### StringInfoPropertyValue

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | basePropertyValue | BasePropertyValue | |
| 2 | m_value | StringInfo | |

---

### BaseProperty

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | m_pcPropertyDesc | BasePropertyDesc* | |
| 2 | m_pcPropertyValue | BasePropertyValue* | |

#### BaseProperty Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| GetGroupName | 0x00429A10 | 0x029A10 | thiscall | `PStringBase<byte>* GetGroupName()` |
| GetPropertyName | 0x00429A00 | 0x029A00 | thiscall | `PStringBase<byte>* GetPropertyName(BaseProperty* This)` |
| InqPropertyName | 0x00429A20 | 0x029A20 | thiscall | `byte InqPropertyName(PStringBase<byte>* name)` |
| InqEnum | 0x00429940 | 0x029940 | thiscall | `byte InqEnum(int* val)` |

---

### BasePropertyDesc

| # | field | C# type | notes |
|---|-------|---------|-------|
| 1 | _ref | Turbine_RefCount | vtable + ref count |
| 2 | m_propertyName | UInt32 | |
| 3 | m_propertyType | UInt32 | |
| 4 | m_propertyGroup | UInt32 | |
| 5 | m_propertyProvider | UInt32 | |
| 6 | m_data | UInt32 | |
| 7 | m_ePatchFlags | UInt32 | |
| 8 | m_defaultValue | BasePropertyValue* | |
| 9 | m_minValue | BasePropertyValue* | |
| 10 | m_maxValue | BasePropertyValue* | |
| 11 | m_availableProperties | AvailablePropertySet | embedded |
| 12 | m_inheritanceType | PropertyInheritanceType.Type | UInt32 enum |
| 13 | m_datFileType | PropertyDatFileType.Type | UInt32 enum |
| 14 | m_propagationType | PropertyPropagationType.Type | UInt32 enum |
| 15 | m_cachingType | PropertyCachingType.Type | UInt32 enum |
| 16 | m_bRequired | Byte | |
| 17 | m_bReadOnly | Byte | |
| 18 | m_bPropagateToChildren | Byte | |
| 19 | m_bNoCheckpoInt32 | Byte | |
| 20 | m_bAbsoluteTimeStamp | Byte | |
| 21 | m_bGroupable | Byte | |
| 22 | m_bAllAvailable | Byte | |
| 23 | m_bDoNotReplay | Byte | |
| 24 | m_bRecorded | Byte | |
| 25 | m_bToolOnly | Byte | |
| 26 | m_nMinElements | UInt32 | |
| 27 | m_nMaxElements | UInt32 | |
| 28 | m_strHelp | PStringBase\<Char\> | embedded string |
| 29 | m_fPredictionTimeout | Single | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

#### BasePropertyDesc Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| BasePropertyDesc_InqEnum | 0x0042A500 | 0x02A500 | thiscall | `byte BasePropertyDesc_InqEnum(int* val, PStringBase<byte>* name)` |

---

## Timer

No fields (static-only class).

### Timer Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| GetTimerInstance | 0x0040FCA0 | 0x00FCA0 | cdecl | `PreciseTimerInstance* Timer::GetTimerInstance()` |
| Init | 0x0040FCD0 | 0x00FCD0 | cdecl | `void Timer::Init()` |
| compute_local_time | 0x0040FAD0 | 0x00FAD0 | cdecl | `long double Timer::compute_local_time()` |
| compute_time | 0x0040FAA0 | 0x00FAA0 | cdecl | `long double Timer::compute_time()` |
| get_real_time | 0x0040FA90 | 0x00FA90 | cdecl | `int Timer::get_real_time()` |
| set_time | 0x0040FB00 | 0x00FB00 | cdecl | `void Timer::set_time(const long double* now)` |
| update_time | 0x0040FBD0 | 0x00FBD0 | cdecl | `void Timer::update_time()` |

### Timer Globals

| name | VA | RVA | type |
|---|---|---|---|
| s_pcTimerInstance | 0x008379A0 | 0x4379A0 | `PreciseTimerInstance**` (pointer-to-pointer, dereference to get instance) |
| cur_time | 0x008379A8 | 0x4379A8 | `double*` |
| local_time | 0x008379B0 | 0x4379B0 | `long double*` |
| initialized_ | 0x008379B8 | 0x4379B8 | `bool*` |

---

## Enums

### Command (uint) -- animation/movement command IDs

Large enum (~200+ entries). Key entries for movement and camera:

```
Invalid          = 0x80000000
HoldRun          = 0x85000001
HoldSidestep     = 0x85000002
Ready            = 0x41000003
Stop             = 0x40000004
WalkForward      = 0x45000005
WalkBackwards    = 0x45000006
RunForward       = 0x44000007
TurnRight        = 0x6500000D
TurnLeft         = 0x6500000E
SideStepRight    = 0x6500000F
SideStepLeft     = 0x65000010
Jump             = 0x2500003B
CameraLeftRotate = 0x0D0000BA
CameraRightRotate= 0x0D0000BB
CameraRaise      = 0x0D0000BC
CameraLower      = 0x0D0000BD
CameraCloser     = 0x0D0000BE
CameraFarther    = 0x0D0000BF
MouseLook        = 0x0C0000C1
ShiftView        = 0x0D0000C5
FirstPersonView  = 0x090000D5
ResetView        = 0x090000B9
LogOut           = 0x1000011B
CastSpell        = 0x400000D3
ToggleCombat     = 0x090000B1
```

Full set spans `0x80000000` to `0x10000197` (281 entries defined).

---

### UIMode (int)

```
None                    = 0
IntroUI                 = 0x10000001
DisconnectedUI          = 0x10000002
DataPatchUI             = 0x10000003
CreditsUI               = 0x10000005
GamePlayUI              = 0x10000008
EpilogueUI              = 0x10000009
CharacterManagementUI   = 0x1000000A
CharGenMainUI           = 0x1000000B
```

---

### LandDefs Enums

#### LandDefs.Rotation : UInt32
```
ROT_0   = 0x0
ROT_90  = 0x1
ROT_180 = 0x2
ROT_270 = 0x3
FORCE_Rotation_32_BIT = 0x7FFFFFFF
```

#### LandDefs.PalType : UInt32
```
SWTerrain = 0x0
SETerrain = 0x1
NETerrain = 0x2
NWTerrain = 0x3
Road      = 0x4
FORCE_PalType_32_BIT = 0x7FFFFFFF
```

#### LandDefs.WaterType : UInt32
```
NOT_WATER      = 0x0
PARTIALLY_WATER= 0x1
ENTIRELY_WATER = 0x2
FORCE_WaterType_32_BIT = 0x7FFFFFFF
```

#### LandDefs.TerrainType : UInt32
```
BarrenRock          = 0x0
Grassland           = 0x1
Ice                 = 0x2
LushGrass           = 0x3
MarshSparseSwamp    = 0x4
MudRichDirt         = 0x5
ObsidianPlain       = 0x6
PackedDirt          = 0x7
PatchyDirt          = 0x8
PatchyGrassland     = 0x9
SandYellow          = 0xA
SandGrey            = 0xB
SandRockStrewn      = 0xC
SedimentaryRock     = 0xD
SemiBarrenRock      = 0xE
Snow                = 0xF
WaterRunning        = 0x10
WaterStandingFresh  = 0x11
WaterShallowSea     = 0x12
WaterShallowStillSea= 0x13
WaterDeepSea        = 0x14
Reserved21-31       = 0x15-0x1F
RoadType            = 0x20
FORCE_TerrainType_32_BIT = 0x7FFFFFFF
```

#### LandDefs.Direction : UInt32
```
IN_VIEWER_BLOCK      = 0x0
NORTH_OF_VIEWER      = 0x1
SOUTH_OF_VIEWER      = 0x2
EAST_OF_VIEWER       = 0x3
WEST_OF_VIEWER       = 0x4
NORTHWEST_OF_VIEWER  = 0x5
SOUTHWEST_OF_VIEWER  = 0x6
NORTHEAST_OF_VIEWER  = 0x7
SOUTHEAST_OF_VIEWER  = 0x8
UNKNOWN              = 0x9
FORCE_Direction_32_BIT = 0x7FFFFFFF
```

---

### PropertyInheritanceType.Type : UInt32
```
ClassOnly    = 0x0
InstanceOnly = 0x1
Either       = 0x2
```

### PropertyDatFileType.Type : UInt32
```
ClientOnlyData = 0x0
ServerOnlyData = 0x1
SharedData     = 0x2
```

### PropertyPropagationType.Type : UInt32
```
NetPredictedSharedVisually          = 0x0
NetPredictedSharedPrivately         = 0x1
NetSharedVisually                   = 0x2
NetSharedPrivately                  = 0x3
NetNotShared                        = 0x4
WorldSharedWithServers              = 0x5
WorldSharedWithServersAndClients    = 0x6
```

### PropertyCachingType.Type : UInt32
```
Global   = 0x0
Internal = 0x1
```

---

### LIGHTINFO.LightType : UInt32
```
INVALID_LIGHT_TYPE  = 0xFFFFFFFF
POINT_LIGHT         = 0x0
DISTANT_LIGHT       = 0x1
SPOT_LIGHT          = 0x2
FORCE_LightType_32_BIT = 0x7FFFFFFF
```

---

## Interface/Class Type GUID Globals

These are pointer-to-`Turbine_GUID` globals used for QueryInterface-style dispatch.

### InterfaceType VAs

| name | VA | RVA |
|---|---|---|
| InArchiveVersionStack | 0x00795418 | 0x395418 |
| INVALID | 0x00799D04 | 0x399D04 |
| Interface | 0x00793650 | 0x393650 |
| IObjectFactory | 0x00793660 | 0x393660 |
| CLCache | 0x00793670 | 0x393670 |
| IQueuedUIEventDeliverer | 0x007936A8 | 0x3936A8 |
| ClientSystem | 0x00793730 | 0x393730 |
| PlayerDesc | 0x00793740 | 0x393740 |
| CPlayerModule | 0x00793750 | 0x393750 |
| CObjectMaint | 0x00793760 | 0x393760 |
| ClientObjMaintSystem | 0x00793770 | 0x393770 |
| ClientUISystem | 0x00793780 | 0x393780 |
| ClientAdminSystem | 0x00793790 | 0x393790 |
| ClientAllegianceSystem | 0x007937A0 | 0x3937A0 |
| ClientCombatSystem | 0x007937B0 | 0x3937B0 |
| ClientCommunicationSystem | 0x007937C0 | 0x3937C0 |
| ClientFellowshipSystem | 0x007937D0 | 0x3937D0 |
| ClientMagicSystem | 0x007937F0 | 0x3937F0 |
| ClientMiniGameSystem | 0x00793800 | 0x393800 |
| CPlayerSystem | 0x00793810 | 0x393810 |
| ClientTradeSystem | 0x00793820 | 0x393820 |
| UIQueueManager | 0x00793830 | 0x393830 |

### ClassType VAs

| name | VA | RVA |
|---|---|---|
| INVALID | 0x00799D04 | 0x399D04 |
| GlobalRegistryCommands | 0x00793B10 | 0x393B10 |
| Client | 0x007936B8 | 0x3936B8 |
| UIFlow | 0x00793B00 | 0x393B00 |
| CObjectMaint_Factory | 0x0079C5F8 | 0x39C5F8 |
| CPlayerModule | 0x007A27F4 | 0x3A27F4 |
| PlayerDesc | 0x007A4948 | 0x3A4948 |
| ClientObjMaintSystem | 0x007B5E50 | 0x3B5E50 |
| CObjectMaint | 0x007BE748 | 0x3BE748 |

---

## Notes / Gotchas

- **Two Vector3 types**: `AcClient::Vector3` (plain x/y/z) and `AC1Legacy::Vector3` (wraps `AcClient::Vector3` as field `a0`). They are layout-identical but `AC1Legacy::Vector3` has additional methods (get_heading, get_pitch, normalize, is_zero, magnitude). `Frame::localtoglobal` / `globaltolocal` take `AC1Legacy::Vector3*` not `AcClient::Vector3*`.
- **Frame layout**: `m_fl2gv[9]` is a 36-byte cached rotation matrix sitting between the quaternion fields and `m_fOrigin`. Total frame size = 4+4+4+4 + 36 + 12 = 64 bytes.
- **AFrame vs Frame**: `AFrame` has origin first then quaternion (no cached matrix). `Frame` has quaternion first then matrix then origin. They are NOT interchangeable in memory.
- **Timer globals**: The assigned VAs for `cur_time` / `local_time` / `initialized_` are data-section pointers (0x8379xx range), **not** already dereferenced -- they are addresses of the variables. `s_pcTimerInstance` is a pointer-to-pointer; dereference once to get the `PreciseTimerInstance*`.
- **Command enum upper 2 bytes** encode animation flags/categories. The lower 3 bytes are the ordinal. Camera commands (0x0D0000BA-BF) require `Command` input to the camera handler (useful for Phase 6 input write-back).
- **InterfaceType::ClientHousingSystem VA 0x00008927** looks anomalously low (likely a bug/placeholder in Chorizite; all other interface GUIDs are in 0x0079xxxx range).
- **_Vtbl** (top-level struct) declares a static `__vecDelDtor` function pointer for `PackObj*`; this is the shared vtable slot 0 pattern across all ref-counted objects.
