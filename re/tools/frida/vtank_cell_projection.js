// Passive retail geometry data at the VTank-facing client call boundaries.
// No plugin implementation, instruction bytes, calls or replacements are used.
const client = Process.getModuleByName('acclient.exe');
const samples = new Map();

function floats(address, count) {
    const result = [];
    for (let index = 0; index < count; ++index) {
        result.push(address.add(index * 4).readFloat());
    }
    return result;
}

function polygon(address) {
    if (address.isNull()) {
        return null;
    }
    const count = address.add(0x0E).readU8();
    const vertices = address.readPointer();
    const points = [];
    if (!vertices.isNull()) {
        for (let index = 0; index < Math.min(count, 8); ++index) {
            points.push(floats(vertices.add(index * 4).readPointer(), 3));
        }
    }
    return {address: address.toString(), id: address.add(0x0C).readU16(), count: count,
        sides: address.add(0x10).readU32(), plane: floats(address.add(0x20), 4), vertices: points};
}

function capture(kind, id, address) {
    const key = kind + ':' + id;
    const previous = samples.get(key);
    if ((previous && previous.count >= 8) || (!previous && samples.size >= 16)) {
        return;
    }
    try {
        const result = {kind: kind, requested: id.toString(16), address: address.toString()};
        if (!address.isNull()) {
            result.id = address.add(0x28).readU32().toString(16);
            result.frame = floats(address.add(0x5C), 16);
            result.seen_outside = address.add(0xE8).readU32();
            result.visible_count = address.add(0xE0).readU32();
            const visible = address.add(0xE4).readPointer();
            result.visible = [];
            if (!visible.isNull() && result.visible_count <= 1024) {
                for (let index = 0; index < Math.min(result.visible_count, 32); ++index) {
                    result.visible.push(visible.add(index * 4).readU32().toString(16));
                }
            }
            const geometry = address.add(0x100).readPointer();
            if (kind === 'outdoor') {
                result.polygons = [polygon(geometry.readPointer()), polygon(geometry.add(4).readPointer())];
            } else {
                result.environment = address.add(0x104).readPointer().toString();
                result.portal_count = address.add(0x108).readU32();
                const portals = address.add(0x10C).readPointer();
                result.portals = [];
                if (!portals.isNull() && result.portal_count <= 256) {
                    for (let index = 0; index < Math.min(result.portal_count, 12); ++index) {
                        const portal = portals.add(index * 24);
                        result.portals.push({other_id: portal.readU32().toString(16),
                            other_pointer: portal.add(4).readPointer().toString(),
                            polygon: polygon(portal.add(8).readPointer()),
                            side: portal.add(12).readU32(), other_portal: portal.add(16).readS32(),
                            exact_match: portal.add(20).readU32()});
                    }
                }
                if (!geometry.isNull()) {
                    result.structure_portal_count = geometry.add(0x2C).readU32();
                    result.structure_portals = geometry.add(0x30).readPointer().toString();
                    result.cell_bsp = geometry.add(0x54).readPointer().toString();
                }
            }
        }
        const signature = JSON.stringify(result);
        if (!previous || previous.signature !== signature) {
            samples.set(key, {signature: signature, count: previous ? previous.count + 1 : 1});
            send(result);
        }
    } catch (error) {
        samples.set(key, {signature: 'error', count: 8});
        send({kind: 'read_error', boundary: kind, requested: id.toString(16), error: String(error)});
    }
}

for (const boundary of [{kind: 'outdoor', rva: 0x133AF0}, {kind: 'interior', rva: 0x12E870}]) {
    Interceptor.attach(client.base.add(boundary.rva), {
        onEnter(args) {
            this.observe = this.returnAddress.compare(client.base) < 0
                || this.returnAddress.compare(client.base.add(client.size)) >= 0;
            this.id = args[0].toUInt32();
        },
        onLeave(result) {
            if (this.observe) {
                capture(boundary.kind, this.id, result);
            }
        }
    });
}
send({kind: 'ready', client_base: client.base.toString(), boundaries: 2});
