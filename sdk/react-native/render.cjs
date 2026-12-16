// Generate a standalone Hermes bundle from the pinned npm packages.
const fs = require('node:fs');
const app=process.argv[2]==='app';
const canvas=app||process.argv[2]==='canvas';
const probes='../../docs/architecture/rn-probes/';
const modules = {
  react: 'react/cjs/react.production.js',
  jsx: 'react/cjs/react-jsx-runtime.production.js',
  scheduler: 'scheduler/cjs/scheduler.production.js',
  fabric: 'react-native/Libraries/Renderer/implementations/ReactFabric-prod.js',
};
for (const [name, version] of Object.entries({
  react: '19.3.0', scheduler: '0.28.0', 'react-native': '0.88.1',
})) {
  const pkg = JSON.parse(fs.readFileSync('node_modules/' + name + '/package.json'));
  if (pkg.version !== version) throw Error('Expected ' + name + '@' + version);
}
// RN_HEIGHT (app.mk's RN_ASPECT=1) must match runtime.cpp's HEIGHT: Dimensions and Yoga see the same page.
const height=+process.env.RN_HEIGHT||(app||process.argv[4]?512:256);
console.log('var factories = {}; globalThis.surfaceHeight = '+height+';');
for (const [name, file] of Object.entries(modules)) {
  console.log('factories.' + name + ' = function(exports, require) {');
  console.log(fs.readFileSync('node_modules/' + file, 'utf8'));
  console.log('};');
}
console.log("factories['react/jsx-runtime'] = factories.jsx;");
const entry = canvas?'mount.js':probes+(process.argv[2]==='phone'?'phone/counter.js':'recording-host.js');
for(const file of ['fabric-host.js',...(canvas?['timers.js','styles.js','list.js']:[]),entry,...(app?['platform.js']:[])])
  console.log(fs.readFileSync(__dirname+'/'+file,'utf8'));
if(canvas){
  const esbuild = require(require.resolve('esbuild', {paths: [process.cwd()]}));
  require('./bundle.cjs')(esbuild, {
    entryPoints: [process.argv[3] || __dirname + '/'+probes+'canvas/demo.jsx'],
    bundle: true, write: false, platform: 'neutral', format: 'cjs',
    ...(app?{alias:{expo:__dirname+'/native-views.jsx'},loader:{'.png':'dataurl','.jpg':'dataurl','.jpeg':'dataurl'},jsx:'automatic',define:{__DEV__:'false'}}:{}),
    external: ['react', 'react-native'], target: 'es2017',
  }, ...process.argv.slice(4)).then(bundle => {
    console.log('var entryModule = {exports:{}}; (function(module, exports, require) {');
    console.log(bundle.outputFiles[0].text);
    console.log('})(entryModule, entryModule.exports, require); mount(entryModule.exports.default);');
  });
}
