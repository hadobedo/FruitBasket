// Utility styles for RN components using className. Applications supply their
// semantic color tokens separately from the layout scale.
var palette = {};
var utilities = {
  'absolute':{position:'absolute'},'inset-0':{inset:0},'w-full':{width:'100%'},'h-full':{height:'100%'},
  'self-center':{alignSelf:'center'},'items-end':{alignItems:'flex-end'},'rounded-full':{borderRadius:4096},
  'justify-end':{justifyContent:'flex-end'},'grow':{flexGrow:1},'flex-none':{flex:0},

  'flex-row':{flexDirection:'row'},'flex-wrap':{flexWrap:'wrap'},'flex-1':{flex:1},
  'items-start':{alignItems:'flex-start'},'items-center':{alignItems:'center'},
  'justify-center':{justifyContent:'center'},'justify-between':{justifyContent:'space-between'},
  'shrink':{flexShrink:1},'shrink-0':{flexShrink:0},'h-px':{height:1},
  'text-xs':{fontSize:10,lineHeight:13},'text-sm':{fontSize:12,lineHeight:16},
  'text-base':{fontSize:13,lineHeight:18},'text-center':{textAlign:'center'},
  'font-bold':{fontWeight:'bold'},'overflow-hidden':{overflow:'hidden'},
};
function utilityStyle(names) {
  const style={};
  for(const token of names.split(/\s+/)) {
    if(Object.prototype.hasOwnProperty.call(utilities,token)){
      Object.assign(style,utilities[token]);
      continue;
    }
    const color=/^(bg|text|accent)-(.+)$/.exec(token);
    if(color && palette[color[2]]) {
      style[color[1]==='bg'?'backgroundColor':'color']=palette[color[2]];
      continue;
    }
    const dim=/^(size|w|h|rounded)-\[(\d+)px\]$/.exec(token);
    if(dim){
      const n=Number(dim[2]);
      if(dim[1]==='size')style.width=style.height=n;
      else style[{w:'width',h:'height',rounded:'borderRadius'}[dim[1]]]=n;
      continue;
    }
    const space=/^(gap|min-w|-?m[tblrxy]?|p[tblrxy]?)-(?:(\d+(?:\.\d+)?)|\[(\d+)px\])$/.exec(token);
    if(!space)continue;
    // Touch targets use matched padding and negative margin. Round the
    // magnitude first so the two still cancel at fractional spacing.
    const negative=space[1][0]==='-', key=negative?space[1].slice(1):space[1];
    const n=(negative?-1:1)*(space[3]?Number(space[3]):Math.round(Number(space[2])*2.5));
    const edge={t:'Top',b:'Bottom',l:'Left',r:'Right',x:'Horizontal',y:'Vertical'};
    style[key==='gap'?'gap':key==='min-w'?'minWidth':
      (key[0]==='p'?'padding':'margin')+(edge[key[1]]||'')]=n;
  }
  return style;
}
