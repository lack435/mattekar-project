# Decal world owner collection

`IWorld.get_ByOwner` takes an object IID and returns a separate world iterator.
Installed SSSort reaches this getter through Decal Adapter's
`WorldFilter.GetByOwner(int)`.

In stock Decal Filters 2.9.8.3, the getter at RVA `0x8A5C0` creates an iterator
and installs `ByOwner` at `0x8B950`. Its predicate at `0x6AB70` matches either
the item's effective parent or the effective parent of that parent, if the
immediate parent is present in the world object map. It stops after those two
comparisons. The shared effective-parent read at `0x8D220` reads the current
Container and Wielder long keys. A nonzero Container takes precedence. When
Container is absent or zero, Wielder follows the physics parent and the
latest Wielder update, including an explicit zero. The first comparison
accepts the requested IID even when the parent object is absent. Zero compares
as an ordinary IID. When nothing matches, the getter still returns a successful
empty iterator.

Native applies the predicate when acquiring the iterator from its current world
objects, using the same snapshot lifetime as its other `IWorld` getters.
