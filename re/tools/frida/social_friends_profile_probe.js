'use strict';

const base = Process.getModuleByName('acclient.exe').base;
const getHandlers = new NativeFunction(
  base.add(0x3c930), 'pointer', ['pointer', 'uint'], 'thiscall');
const globalHandler = base.add(0x438374).readPointer();
const friendsVtable = base.add(0x3a5ab0);
const updateFriendsNotice = 0x4dd26f;

function readPString(address) {
  const buffer = address.readPointer();
  if (buffer.isNull()) return '';
  return buffer.add(0x14).readUtf8String() || '';
}

try {
  if (globalHandler.isNull()) throw new Error('global event handler is null');
  const handlers = getHandlers(globalHandler, updateFriendsNotice);
  if (handlers.isNull()) throw new Error('friends notice handler list is null');
  const handlerCount = handlers.add(0x0c).readU32();
  if (handlerCount === 0 || handlerCount > 64) {
    throw new Error('invalid friends handler count ' + handlerCount);
  }

  let owner = ptr(0);
  let node = handlers.add(4).readPointer();
  for (let index = 0; index < handlerCount && !node.isNull(); ++index) {
    const candidateHandler = node.readPointer();
    if (!candidateHandler.isNull()) {
      const candidateOwner = candidateHandler.sub(0x5f8);
      if (candidateOwner.readPointer().equals(friendsVtable)) {
        owner = candidateOwner;
        break;
      }
    }
    node = node.add(4).readPointer();
  }
  if (owner.isNull()) throw new Error('gmFriendsUI listener was not found');

  const list = owner.add(0x610);
  const count = list.add(0x0c).readU32();
  if (count > 100) throw new Error('invalid friends count ' + count);
  const friends = [];
  node = list.add(4).readPointer();
  for (let index = 0; index < count && !node.isNull(); ++index) {
    friends.push({
      id: '0x' + node.add(4).readU32().toString(16).padStart(8, '0'),
      name: readPString(node.add(8)),
      online: node.add(12).readU32() !== 0,
      appearOffline: node.add(16).readU32() !== 0
    });
    node = node.add(60).readPointer();
  }
  if (friends.length !== count || !node.isNull()) {
    throw new Error('friends list traversal did not match count');
  }
  send({owner: owner.toString(), count: count, friends: friends});
} catch (error) {
  send({error: String(error), stack: error.stack || ''});
}
