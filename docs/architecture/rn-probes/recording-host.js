var Fabric = require('fabric');
var update;
function Chat() {
  var state = React.useState('First');
  update = state[1];
  return React.createElement('RCTView', null, React.createElement('RCTText', null, state[0]));
}
function checkMessage(index, expected) {
  var root = commits[index];
  if (!root || root.length !== 1 || root[0].name !== 'RCTView') throw Error('Missing view');
  var text = root[0].children[0];
  var raw = text.children[0];
  if (text.name !== 'RCTText' || raw.name !== 'RCTRawText' || raw.props.text !== expected)
    throw Error('Unexpected text in commit ' + index);
}
Fabric.render(React.createElement(Chat), 1, null, true, {
  onUncaughtError: error => { throw error; },
});
drain();
checkMessage(0, 'First');
update('Second');
drain();
checkMessage(1, 'Second');
if (commits[0][0].tag !== commits[1][0].tag) throw Error('View remounted');
Fabric.stopSurface(1);
drain();
if (commits.length !== 3 || commits[2].length) throw Error('Expected empty final commit');
if (typeof print === "function") print('PASS React Fabric JS: mount, state update, unmount');
"PASS";
