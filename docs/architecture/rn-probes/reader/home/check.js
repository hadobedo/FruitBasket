for (const title of ['SDK navigation', 'Keyboard focus', 'Approval', 'Live page scrolling']) {
  if (!labels.includes(title)) throw Error('Missing HomeScreen label ' + title);
}
// Append to the desktop test bundle to exercise the actual row's onPress.
function assertOpen(id) {
  globalThis.homeSelectedThread = null;
  frame('right');
  if (globalThis.homeSelectedThread !== id)
    throw Error('Expected to open ' + id + ', got ' + globalThis.homeSelectedThread);
}
assertOpen('1');
frame('down');
assertOpen('2');
frame('up');
assertOpen('1');
print('HomeScreen row selection passed');
