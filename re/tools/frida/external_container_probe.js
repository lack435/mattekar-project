// external_container_probe.js -- live-discover the retail external-container seam.
//
// Select a corpse, chest, or storage object before loading this probe. It invokes
// ItemHolder::UseObject on the client main thread, observes CPlayerSystem's
// mOpenContainerID, records the retail external-container UI notices, and dumps
// the selected object's ordered item/container lists. Read-only apart from the
// single ordinary Use action needed to open the selected object.
'use strict';

const client = Process.getModuleByName('acclient.exe');
const base = client.base;
const SELECTED_IID = base.add(0x471e54);
const PLAYER_SYSTEM = base.add(0x47119c);
const OPEN_CONTAINER_OFFSET = 0x2c8;
const WEENIE_OBJECT_INVENTORY = 0x50;
const WEENIE_WCID = 0xa4;
const WEENIE_ITEM_CAPACITY = 0xc8;
const WEENIE_CONTAINER_CAPACITY = 0xcc;
const INVENTORY_ITEMS_HEAD = 0x10;
const INVENTORY_ITEMS_COUNT = 0x1c;
const INVENTORY_CONTAINERS_HEAD = 0x28;
const INVENTORY_CONTAINERS_COUNT = 0x34;
const ID_NODE_IID = 0;
const ID_NODE_NEXT = 8;

const fUseObject = new NativeFunction(base.add(0x1898b0),
  'void', ['uint32', 'uint32', 'uint32'], 'mscdecl');
const fGetWeenie = new NativeFunction(base.add(0x1583f0),
  'pointer', ['uint32'], 'mscdecl');

function hex(value) {
  return '0x' + (value >>> 0).toString(16);
}

function readU32(address) {
  try {
    return address.readU32();
  } catch (_) {
    return 0;
  }
}

function playerSystem() {
  try {
    return PLAYER_SYSTEM.readPointer();
  } catch (_) {
    return ptr(0);
  }
}

function containedContainerId() {
  const system = playerSystem();
  return system.isNull() ? 0 : readU32(system.add(OPEN_CONTAINER_OFFSET));
}

function iidPattern(iid) {
  const bytes = [];
  for (let shift = 0; shift < 32; shift += 8) {
    bytes.push(('0' + ((iid >>> shift) & 0xff).toString(16)).slice(-2));
  }
  return bytes.join(' ');
}

function walkIdList(head, declaredCount) {
  const ids = [];
  let node = head;
  while (!node.isNull() && ids.length < 512) {
    ids.push(hex(readU32(node.add(ID_NODE_IID))));
    try {
      node = node.add(ID_NODE_NEXT).readPointer();
    } catch (_) {
      node = ptr(0);
    }
  }
  return {
    declared: declaredCount,
    walked: ids.length,
    truncated: !node.isNull(),
    ids: ids
  };
}

function dumpSelectedGraph(target) {
  let weenie = ptr(0);
  try {
    weenie = fGetWeenie(target >>> 0);
  } catch (error) {
    return { target: hex(target), error: String(error) };
  }
  if (weenie.isNull()) {
    return { target: hex(target), weenie: null };
  }
  let inventory = ptr(0);
  try {
    inventory = weenie.add(WEENIE_OBJECT_INVENTORY).readPointer();
  } catch (_) {
    inventory = ptr(0);
  }
  const result = {
    target: hex(target),
    weenie: weenie.toString(),
    wcid: hex(readU32(weenie.add(WEENIE_WCID))),
    itemCapacity: readU32(weenie.add(WEENIE_ITEM_CAPACITY)),
    containerCapacity: readU32(weenie.add(WEENIE_CONTAINER_CAPACITY)),
    inventory: inventory.isNull() ? null : inventory.toString()
  };
  if (!inventory.isNull()) {
    let itemHead = ptr(0);
    let containerHead = ptr(0);
    try {
      itemHead = inventory.add(INVENTORY_ITEMS_HEAD).readPointer();
      containerHead = inventory.add(INVENTORY_CONTAINERS_HEAD).readPointer();
    } catch (_) {
      itemHead = ptr(0);
      containerHead = ptr(0);
    }
    result.items = walkIdList(itemHead,
      readU32(inventory.add(INVENTORY_ITEMS_COUNT)));
    result.containers = walkIdList(containerHead,
      readU32(inventory.add(INVENTORY_CONTAINERS_COUNT)));
  }
  return result;
}

let externalUi = ptr(0);
let externalGroundObjectId = 0;

[
  [0x0cc7c0, 'SetGroundObject', true],
  [0x0cc8a0, 'CloseCurrentContainer', false],
  [0x0cc900, 'OnObjectRangeExit', true],
  [0x0ccbc0, 'RecvNotice_SetGroundObject', true],
  [0x0cc6f0, 'RecvNotice_StopViewingObject', true]
].forEach(function (entry) {
  Interceptor.attach(base.add(entry[0]), {
    onEnter(args) {
      this.uiSelf = this.context.ecx;
      this.argument = entry[2] ? args[0].toUInt32() : 0;
      const event = {
        type: 'external_ui_call',
        name: entry[1],
        self: this.uiSelf.toString(),
        argument: entry[2] ? hex(this.argument) : null,
        containedContainerId: hex(containedContainerId()),
        observedGroundObjectId: hex(externalGroundObjectId)
      };
      send(event);
    },
    onLeave() {
      const event = {
        type: 'external_ui_return',
        name: entry[1],
        self: this.uiSelf.toString(),
        containedContainerId: hex(containedContainerId())
      };
      if (entry[1] === 'SetGroundObject') {
        externalUi = this.uiSelf;
        externalGroundObjectId = this.argument;
        event.groundObjectId = hex(externalGroundObjectId);
        if (!externalUi.isNull() && externalGroundObjectId !== 0) {
          try {
            event.iidOffsets = Memory.scanSync(externalUi, 0x614,
              iidPattern(externalGroundObjectId)).map(function (match) {
                return match.address.sub(externalUi).toInt32();
              });
          } catch (error) {
            event.scanError = String(error);
          }
        }
      } else if (entry[1] === 'CloseCurrentContainer') {
        externalUi = this.uiSelf;
        externalGroundObjectId = 0;
      }
      send(event);
    }
  });
});

// Main-thread pump. The loader substitutes the shared Decal-safe resolver.
// #include _endscene.js

const target = SELECTED_IID.readU32();
let lastContainedId = containedContainerId();
let frameCount = 0;
let useSent = false;
let lastGraphJson = '';

const endScene = resolveEndScene();
Interceptor.attach(endScene, {
  onEnter() {
    ++frameCount;
    if (!useSent && frameCount >= 2) {
      useSent = true;
      try {
        fUseObject(target, 0, 0);
        send({ type: 'use_sent', target: hex(target) });
      } catch (error) {
        send({ type: 'use_failed', target: hex(target), error: String(error) });
      }
    }

    const currentContainedId = containedContainerId();
    if (currentContainedId !== lastContainedId) {
      send({
        type: 'contained_container_changed',
        from: hex(lastContainedId),
        to: hex(currentContainedId)
      });
      lastContainedId = currentContainedId;
    }

    if (frameCount === 1 || frameCount % 15 === 0) {
      const graph = dumpSelectedGraph(target);
      const graphJson = JSON.stringify(graph);
      if (graphJson !== lastGraphJson) {
        send({ type: 'selected_graph', graph: graph });
        lastGraphJson = graphJson;
      }
    }
  }
});

send({
  type: 'ready',
  target: hex(target),
  playerSystem: playerSystem().toString(),
  containedContainerId: hex(lastContainedId),
  endScene: endScene.toString()
});
