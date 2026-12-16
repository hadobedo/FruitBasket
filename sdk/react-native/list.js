// Keep only a window of rows mounted. The controller moves focus through the
// same Pressable callbacks used by the app's touch UI.
function FlatList({data,renderItem,keyExtractor,initialNumToRender=6,initialScrollIndex=0,
                   scrollEnabled=false,ListHeaderComponent,ListFooterComponent,ListEmptyComponent,style,contentContainerStyle,ref}) {
  const [first,setFirst]=React.useState(initialScrollIndex);
  const start=Math.max(0,Math.min(first,data.length-initialNumToRender));
  React.useImperativeHandle(ref,()=>({
    scrollToIndex({index,viewPosition=0}){
      setFirst(index-Math.round(viewPosition*(initialNumToRender-1)));
    },
    scrollToEnd(){setFirst(data.length-initialNumToRender);}
  }),[data.length,initialNumToRender]);
  const items=data.slice(start,start+initialNumToRender).map((item,i)=>{
    const index=start+i;
    const key=keyExtractor?keyExtractor(item,index):item.key??item.id??index;
    return React.createElement(React.Fragment,{key},renderItem({item,index}));
  });
  const render=component=>!component||React.isValidElement(component)?component:React.createElement(component);
  return React.createElement(scrollEnabled?'RCTScrollView':'RCTView',{style:[{overflow:'hidden'},style]},
    React.createElement('RCTView',{style:contentContainerStyle},!start&&render(ListHeaderComponent),items.length?items:render(ListEmptyComponent),
      start+items.length===data.length&&render(ListFooterComponent)));
}
function Pressable({disabled,onPress,accessibilityState,children,style,...props}){
  const selected=!!accessibilityState?.selected;
  const state={pressed:false,focused:selected};
  return React.createElement('RCTView',{...props,
    onPress:selected&&!disabled?onPress:undefined,
    style:typeof style==='function'?style(state):style},
    typeof children==='function'?children(state):children);
}
function focusedAction(nodes){
  for(const node of nodes){
    const handler=node.props?.onPress||focusedAction(node.children);
    if(handler)return handler;
  }
}
