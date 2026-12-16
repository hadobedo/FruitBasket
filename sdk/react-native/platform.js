// The JS renderer and Expo resolve components through the same registry.
const nativeViews=new Map();
function registerNativeView(name,component){nativeViews.set(name,component);}
function requireNativeComponent(name){
  return props=>{
    const View=nativeViews.get(name);
    if(!View)throw Error('Missing native view: '+name);
    return React.createElement(View,props);
  };
}

// Network threads never enter Hermes. Settle promises during the next frame.
const transfers=[];
function pumpNetwork(){
  while(transfers.length){
    const task=transfers[0];
    if(!task.started)task.started=nativeHttp(...task.args);
    const value=task.started&&pollHttp(task.slot);
    if(value===undefined)return;
    transfers.shift();
    if(value)task.resolve(value);
    else task.reject(new TypeError('Network request failed'));
  }
}
function request(args,slot){
  return new Promise((resolve,reject)=>{
    if(transfers.length>=8)throw Error('Network queue full');
    transfers.push({args,slot,resolve,reject});
    if(transfers.length===1)pumpNetwork();
  });
}
const imageSlots=new Map();
function Image({source,style,resizeMode,onLoad,onError}){
  const uri=typeof source==='string'?source:source?.uri;
  const [image,setImage]=React.useState(null);
  React.useEffect(()=>{
    let entry=imageSlots.get(uri);
    if(!entry){
      const slot=Array.from({length:8},(_,i)=>i).find(i=>![...imageSlots.values()].some(v=>v.slot===i));
      if(!uri||slot===undefined){onError?.({nativeEvent:{error:'Image unavailable'}});return;}
      const loading=uri.startsWith('data:')?Promise.resolve(nativeImage(uri,slot)):request([uri,'GET','',''],slot);
      entry={slot,refs:0,loading};
      imageSlots.set(uri,entry);
      const release=()=>{entry.done=true;if(!entry.refs)imageSlots.delete(uri);};
      loading.then(release,release);
    }
    entry.refs++;
    let mounted=true;
    const fail=()=>{if(mounted)onError?.({nativeEvent:{error:'Image unavailable'}});};
    entry.loading.then(ratio=>{
      if(!mounted)return;
      if(!ratio)return fail();
      setImage({uri,slot:entry.slot});
      onLoad?.({nativeEvent:{source:{uri}}});
    },fail);
    return ()=>{mounted=false;if(!--entry.refs&&entry.done)imageSlots.delete(uri);};
  },[uri]);
  const mode=resizeMode||flatten(style).resizeMode||'cover';
  return React.createElement('RCTView',{style:[style,{thumbnail:image&&image.uri===uri?image.slot:-1,resizeMode:mode}]});
}
Object.assign(modules['react-native'],{Image,registerNativeView,requireNativeComponent});
globalThis.fetch=async function fetch(url,options={}){
  const method=(options.method||'GET').toUpperCase();
  const headers=Object.entries(options.headers||{}).map(([key,value])=>{
    if(!/^[a-z0-9_-]+$/i.test(key)||/^(host|content-length|connection|transfer-encoding)$/i.test(key)||/[\r\n\0]/.test(value))
      throw TypeError('Invalid header');
    return key+': '+value+'\r\n';
  }).join('');
  const body=options.body??'';
  if(typeof body!=='string'||(body&&method==='GET'))throw TypeError('Expected a text body');
  const {status,text}=await request([String(url),method,headers,body]);
  return {status,ok:status>=200&&status<300,text:async()=>text,json:async()=>JSON.parse(text)};
};
