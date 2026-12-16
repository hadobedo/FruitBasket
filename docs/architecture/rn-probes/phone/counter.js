// One native stack with three text slots. Read only committed Fabric nodes.
var press, tree;
manager.completeRoot = function(root, children) { tree = children; };
var Fabric = require('fabric');
var h = React.createElement;
function Counter() {
  var state = React.useState(0);
  press = function() { state[1](n => n + 1); };
  return h('RCTView', null,
    h('RCTText', null, 'React Native'),
    h('RCTText', null, String(state[0])),
    h('RCTText', null, state[0] === 1 ? 'press' : 'presses'));
}
Fabric.render(h(Counter), 1, null, true, {onUncaughtError: e => { throw e; }});
drain();
function frame(tap) {
  if (tap) { press(); drain(); }
  if (tree.length !== 1 || tree[0].name !== 'RCTView' || tree[0].children.length !== 3)
    throw Error('Expected three labels');
  return tree[0].children.map(node => {
    var raw = node.children[0];
    if (node.name !== 'RCTText' || node.children.length !== 1 || raw.name !== 'RCTRawText')
      throw Error('Expected text');
    return raw.props.text;
  }).join('\n');
}
