// A platform profile maps source modules to files. Modules outside the profile
// may only occur in dead code. Never ship a missing module to Hermes.
const path = require('node:path');
module.exports = async (esbuild, options, profile, source, atlas) => {
  if (!profile) return esbuild.build(options);
  const {root, modules, nodePaths, packages=[], fixture=false, adapter} = require(profile)(source);
  const icons = atlas ? require(atlas) : [];
  const result = await esbuild.build({...options, nodePaths, metafile:true,
    tsconfigRaw:{}, jsx:'automatic', mainFields:['module','main'],
    plugins:[{name:'fruitbasket', setup(build) {
      build.onLoad({filter:/\.css$/}, ({path:file})=>{
        const css=require('node:fs').readFileSync(file,'utf8');
        const themes={};
        for(const [,name,body] of css.matchAll(/@variant ([\w-]+)\s*\{([^}]+)}/g)){
          themes[name]=Object.fromEntries(Array.from(body.matchAll(/(--color-[\w-]+):\s*(#[\da-f]{6});/gi),
            ([,key,color])=>[key,color]));
        }
        return {contents:JSON.stringify(themes),loader:'json'};
      });
      // React.memo component declarations have no initialization side effects.
      // Mark them pure so unused screens don't pull in their native modules.
      build.onLoad({filter:/\.tsx$/}, ({path:file})=>{
        if (!file.startsWith(root+'/')) return;
        const source = require('node:fs').readFileSync(file,'utf8');
        const {parse} = require(require.resolve('@babel/parser',{paths:[process.cwd()]}));
        const ast = parse(source,{sourceType:'module',plugins:['typescript','jsx']});
        const memo = ast.program.body.find(n=>n.source?.value==='react')?.specifiers
          ?.find(s=>s.imported?.name==='memo')?.local.name;
        if (!memo) return;
        let contents=source;
        for(const n of ast.program.body.reverse()){
          const call=(n.declaration||n).declarations?.[0]?.init;
          if(call?.type==='CallExpression' && call.callee.name===memo)
            contents=contents.slice(0,call.start)+'/* @__PURE__ */'+contents.slice(call.start);
        }
        return {contents,loader:'tsx'};
      });
      build.onResolve({filter:/^@tabler\/icons-react-native\/Icon/}, ({path:name})=>{
        const index=icons.indexOf(name.split('/').pop());
        if(index<0) throw Error('Missing icon: '+name);
        return {path:String(index),namespace:'tabler'};
      });
      build.onLoad({filter:/.*/,namespace:'tabler'}, ({path:id})=>({
        contents:`import {View} from "react-native";
          export default function Icon({size=16,color,style}){
            return <View style={[{width:size,height:size,color,icon:${id}},style]}/>;
          }`,loader:'jsx'
      }));
      build.onResolve({filter:/.*/}, args => {
        const key = args.path.startsWith('.') ? path.relative(root,path.resolve(args.resolveDir,args.path)) : args.path;
        if (Object.hasOwn(modules,key)) return {path:modules[key]};
        if (!args.importer.startsWith(root+'/') || ['react','react-native','react/jsx-runtime',...packages].includes(key)) return;
        if (fixture) return {path:key,namespace:'unavailable',sideEffects:false};
        return {path:key,sideEffects:false,external:true};
      });
      // Test screens can import optional features which never run. Throw on
      // use, including attempts to render an unimplemented child component.
      build.onLoad({filter:/.*/,namespace:'unavailable'}, ({path:name})=>({
        resolveDir:root,
        contents:`const api=${adapter?'require('+JSON.stringify(adapter)+')':'{}'};
          module.exports=Object.assign(Object.create(new Proxy({}, {get(_,key){
          if(Object.prototype.hasOwnProperty.call(api,key))return api[key];
          if(key==='__esModule')return true;
          const missing=()=>{throw Error('Unavailable: '+${JSON.stringify(name)}+'.'+String(key))};
          return new Proxy(missing,{get:missing,construct:missing});
        }})),api);`
      }));
    }}], external:[...options.external,'react/jsx-runtime']});
  const missing = Object.values(result.metafile.outputs).flatMap(o=>o.imports)
    .filter(i=>i.external && !['react','react-native','react/jsx-runtime'].includes(i.path));
  if(missing.length) throw Error('Missing native dependencies: '+missing.map(i=>i.path).join(', '));
  return result;
};
