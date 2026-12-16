import React from 'react';
import {Text, View} from 'react-native';

const ink='#f5f5f5', gray='#b4b5c3', accent='#82adff', green='#75dfaf';
const body={fontSize:14,lineHeight:19,color:ink};
const code={fontSize:13,lineHeight:18,color:green,backgroundColor:'#262626',borderRadius:4};

// Canvas only accepts raw strings in Text. Lay out adjacent runs as siblings.
function inline(line,style,hideDestination,room) {
  const pattern=/`([^`]+)`|!?\[([^\]]+)\]\(([^)]+)\)|(\*\*|__|\*)(\S(?:.*?\S)?)\4/g;
  const runs=[];
  function add(value,extra) {
    if(value) runs.push(<Text key={runs.length} style={{...style,...extra}}>{value}</Text>);
  }
  let at=0, match;
  while((match=pattern.exec(line))){
    add(line.slice(at,match.index));
    const [,literal,label,url,mark,emphasis]=match;
    if(literal) add(literal,code);
    else if(label) {
      add(hideDestination?.(url)?label:label+' ('+url+')',{color:accent});
    }
    else add(emphasis,mark==='*'?{color:accent}:{fontWeight:'bold'});
    at=pattern.lastIndex;
    if(runs.length*2+3>room) break;
  }
  add(line.slice(at));
  return runs;
}

// The native text limit counts UTF-8 bytes. Keep room for labels and formatting.
export function* textPages(text){
  let start=0, bytes=0, line=0;
  for(let i=0;i<text.length;){
    const point=text.codePointAt(i);
    const size=point<128?1:point<2048?2:point<65536?3:4;
    if(bytes+size>3000){
      const end=line>start?line:i;
      yield text.slice(start,end);
      start=i=end;
      bytes=0;
      continue;
    }
    bytes+=size;
    i+=point>65535?2:1;
    if(point===10)line=i;
  }
  if(start<text.length)yield text.slice(start);
}

export default function Markdown({text,hideDestination,nodeBudget=32}) {
  const lines=text.replace(/\r\n?/g,'\n').split('\n'), blocks=[];
  const cells=line=>line.trim().replace(/^\||\|$/g,'').split('|').map(s=>s.trim());
  // Reserve one root and a final Text + RawText for any overflow.
  let room=nodeBudget-1-2;
  for(let i=0;i<lines.length;i++){
    const start=i, line=lines[i];
    if(!line.trim()) continue;
    if(room>0&&/^\s*(?:-{3,}|\*{3,}|_{3,})\s*$/.test(line)){
      blocks.push(<View key={i} style={{height:1,backgroundColor:'#404040'}}/>);
      room--;
      continue;
    }
    if(line.includes('|')&&lines[i+1]?.includes('|')){
      const header=cells(line),divider=cells(lines[i+1]);
      if(header.length>=2&&header.length<=4&&header.length===divider.length&&
         divider.every(cell=>/^:?-{3,}:?$/.test(cell))){
        let end=i+2;
        while(end<lines.length&&lines[end].includes('|')&&cells(lines[end]).length===header.length)end++;
        const cost=(end-i-1)*(1+2*header.length);
        if(cost<=room){
          for(let j=i;j<end;j++){
            if(j===i+1)continue;
            blocks.push(<View key={j} style={{flexDirection:'row',backgroundColor:j===i?'#303038':'#18181c'}}>
              {cells(lines[j]).map((cell,k)=><Text key={k} style={{...body,flex:1,padding:3,fontSize:12,
                fontWeight:j===i?'bold':'normal',textAlign:divider[k].endsWith(':')?
                  (divider[k].startsWith(':')?'center':'right'):'left'}}>{cell}</Text>)}
            </View>);
          }
          room-=cost;
          i=end-1;
          continue;
        }
      }
    }
    const fence=line.match(/^\s*(```|~~~)/);
    let runs;
    if(fence){
      while(i+1<lines.length && !lines[i+1].trim().startsWith(fence[1])) i++;
      const source=lines.slice(start+1,i+1).join('\n');
      i++;
      runs=[<Text key={0} style={{...code,padding:6}}>{source}</Text>];
    }else{
      const heading=line.match(/^ *(#{1,6}) +/);
      const quote=/^ *> ?/.test(line);
      const style=heading?{...body,fontWeight:'bold',fontSize:heading[1].length===1?18:16,lineHeight:22}
        :quote?{...body,color:gray}:body;
      const content=heading?line.slice(heading[0].length):line.replace(/^ *(?:[-*+] +)/,'- ');
      const task=content.match(/^- \[([ xX])\] +/);
      runs=task?inline(content.slice(2),task[1]===' '?style:{...style,color:green},hideDestination,room)
        :inline(content,style,hideDestination,room);
    }
    const cost=runs.length*2+(runs.length>1?1:0);
    if(cost>room){
      blocks.push(<Text key={start} style={body}>{lines.slice(start).join('\n')}</Text>);
      break;
    }
    room-=cost;
    blocks.push(runs.length>1
      ?<View key={start} style={{flexDirection:'row',flexWrap:'wrap'}}>{runs}</View>
      :<React.Fragment key={start}>{runs}</React.Fragment>);
  }
  return <View style={{gap:5}}>{blocks}</View>;
}
