// Only the JS renderer runs here. Replace native calls with an in-memory tree.
var tasks = [], microtasks = [], commits = [];
function queueMicrotask(fn) { microtasks.push(fn); }
function setTimeout() { throw Error("Timer requested outside probe scope"); }
function clearTimeout() {}
function setImmediate(fn) { tasks.push(fn); }
function drain() {
  for (var i = 0; microtasks.length || tasks.length; i++) {
    if (i === 100) throw Error('Scheduler did not settle');
    (microtasks.length ? microtasks : tasks).shift()();
  }
}
function clone(node, props, children) {
  return {tag: node.tag, name: node.name, props: Object.assign({}, node.props, props), children: children};
}
function append(node, child) { node.children.push(child); }
var manager = {
  createNode: (tag, name, root, props) => ({tag, name, props, children: []}),
  cloneNodeWithNewChildren: node => clone(node, null, []),
  cloneNodeWithNewProps: (node, props) => clone(node, props, node.children),
  cloneNodeWithNewChildrenAndProps: (node, props) => clone(node, props, []),
  createChildSet: () => [],
  appendChild: append,
  appendChildToSet: (set, child) => set.push(child),
  completeRoot: (root, children) => commits.push(children),
  registerEventHandler: () => {},
};
var modules = {
  'react-native/setup-env': {},
  'react-native/react-private-interface': {
    fabricUIManager: manager,
    ReactFiberErrorDialog: {showErrorDialog: info => { throw info.error; }},
    ReactNativeViewConfigRegistry: {get: name => ({uiViewClassName: name, validAttributes: {}})},
    createAttributePayload: () => null,
    diffAttributePayloads: () => null,
    createPublicRootInstance: () => ({}),
    createPublicInstance: tag => ({tag}),
    createPublicTextInstance: () => ({}),
  },
};
function require(name) {
  if (!modules[name]) factories[name](modules[name] = {}, require);
  return modules[name];
}
var React = require('react');
