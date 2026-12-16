// Fabric caches these callbacks when it loads. Only pass style, never React children.
var api = modules['react-native/react-private-interface'];
function flatten(style) {
  return Array.isArray(style) ? Object.assign({}, ...style.map(flatten)) : style || {};
}
api.createAttributePayload = props => ({onLayout:props.onLayout,onPress:props.onPress,style: Object.assign({},
  props.className ? utilityStyle(props.className) : {}, flatten(props.style),
  props.numberOfLines ? {numberOfLines:props.numberOfLines} : {})});
api.diffAttributePayloads = (prev, next) =>
  prev.onLayout === next.onLayout && prev.onPress === next.onPress && prev.style === next.style && prev.className === next.className && prev.numberOfLines === next.numberOfLines ? null : api.createAttributePayload(next);
// A mounted autoFocus input requests the system editor on the next frame.
var activeInput=null;
function TextInput({value,defaultValue,autoFocus,placeholder,style,className,onSubmitEditing,onChangeText}){
  const initial=value??defaultValue??'';
  React.useLayoutEffect(()=>{
    if(!autoFocus)return;
    activeInput={initial,submit(text){
      onChangeText?.(text);
      onSubmitEditing?.({nativeEvent:{text}});
    }};
    return ()=>{activeInput=null;};
  },[autoFocus,initial,onChangeText,onSubmitEditing]);
  return React.createElement('RCTText',{className,style},initial||placeholder||'');
}
// Yoga calls these after measuring the complete tree. A handler may change
// state. Let Fabric commit all handlers together before measuring again.
var layouts=new Map(), measured=new Map();
api.createPublicInstance=tag=>({
  tag,
  getBoundingClientRect(){
    const {left=0,top=0,width=0,height=0}=measured.get(tag)||layouts.get(tag)||{};
    return {x:left,y:top,left,top,width,height,right:left+width,bottom:top+height};
  },
  measure(callback){
    const {x=0,y=0,width=0,height=0,left=0,top=0}=measured.get(tag)||layouts.get(tag)||{};
    callback(x,y,width,height,left,top);
  },
});
function layoutEvent(tag,x,y,width,height,left,top,onLayout){
  const layout={x,y,width,height};
  measured.set(tag,{...layout,left,top});
  if(!onLayout)return;
  const old=layouts.get(tag);
  if(!old||old.x!==x||old.y!==y||old.width!==width||old.height!==height)
    onLayout({nativeEvent:{target:tag,layout}});
}
function finishLayout(){
  layouts=measured;
  measured=new Map();
  const before=tree;
  drain();
  if(mountError)throw mountError;
  return before===tree?null:tree;
}
var tree, mountError;
manager.completeRoot = (id, nodes) => { tree = nodes; };
// React Native on a page of a C app (client.c RN_EMBED, embed.h): the app's C side publishes its state as JSON
// (rn_embed_state, read here as the global nativeState before each frame) and gets the strings JS sends
// (rn_embed_message, one per send, after the frame). Standalone apps never set nativeState: getState() stays undefined.
var nativeOutbox = '', hostSnapshot, hostText, hostListeners = new Set();
const FruitBasket = {
  getState: () => hostSnapshot,
  subscribe(fn) { hostListeners.add(fn); return () => hostListeners.delete(fn); },
  send(message) { nativeOutbox += String(message).replace(/[\r\n]/g, ' ') + '\n'; },
};
function readHostState() {
  const text = globalThis.nativeState;
  if (typeof text !== 'string' || text === hostText) return false;
  hostText = text;
  hostSnapshot = JSON.parse(text);
  hostListeners.forEach(fn => fn());
  return true;
}
var Fabric = require('fabric');
const windowSize={width:256,height:globalThis.surfaceHeight||256,scale:1,fontScale:1};
const absoluteFill={position:'absolute',top:0,bottom:0,left:0,right:0};
modules['react-native'] = {
  Keyboard:{dismiss(){activeInput=null;}},
  NativeModules:{FruitBasket},
  processColor:value=>typeof value==='string'&&/^#[0-9a-f]{6}$/i.test(value)
    ? (0xff000000|parseInt(value.slice(1),16)) : value,
  Dimensions:{get:()=>windowSize},useWindowDimensions:()=>windowSize,
  I18nManager:{isRTL:false},
  TextInput, FlatList, Pressable, View: 'RCTView', Text: 'RCTText', ScrollView: 'RCTScrollView',
  Platform: {OS:'fruitbasket',select:options=>options.fruitbasket??options.native??options.default},
  StyleSheet: {absoluteFill,absoluteFillObject:absoluteFill,hairlineWidth:1,compose:(a,b)=>[a,b],create: styles => styles, flatten, resolveClassName:names=>utilityStyle(names||""), setTheme:(colors,classes)=>{
    palette=colors;
    Object.assign(utilities,classes);
  }},
};
var onButton = () => {};
// Set true to get Cross, Square, Triangle, L1/R1 (without RN_PAGING), L2/R2 and L3/R3 as their own keys (keys.h).
var padButtons = false;
// Set true to get Cross alone as 'cross' (keys.h); the other buttons stay away. Right then reaches onButton as
// 'right' (Left / Right can move between tabs) and only Cross runs the selected Pressable. padButtons wins when both
// are set.
var padCross = false;
// Opt-in Circle (a layout with screen(app, circle=True), circle.h): set true while Circle should go back a step in the
// app; onButton then gets 'circle'. False (and in every other app) Circle stays the game's and leaves the app.
var circleBack = false;
// Set true for one render to get the next frame on the next tick instead of after the idle wait (3 s with RN_PAGING):
// a "Loading" frame then the slow read it announces. Clear it once that frame ran, or idle frames never stop.
var frameSoon = false;
function mount(App) {
  readHostState();
  Fabric.render(React.createElement(App), 1, null, true, {onUncaughtError: e => { mountError=e; }});
  drain();
  if(mountError)throw mountError;
}
function frame(key) {
  if(typeof pumpNetwork==="function")pumpNetwork();
  runTimers();
  if (readHostState()) {
    drain();
    if(mountError)throw mountError;
  }
  if (key) {
    // Cross runs the selected Pressable; so does Right, unless padCross alone hands Right to the app.
    const crossOnly = padCross===true && padButtons!==true;
    const action = (key==='cross'||key==='right'&&!crossOnly) && focusedAction(tree);
    if(key==='draft' && activeInput)activeInput.submit(globalThis.inputText);
    else if(action)action({nativeEvent:{}}); else onButton(key);
    drain();
    if(mountError)throw mountError;
  }
  globalThis.nativeKeyboard=activeInput?(activeInput.initial?2:1):0;
  globalThis.nativeInitial=activeInput?.initial;
  return tree;
}
