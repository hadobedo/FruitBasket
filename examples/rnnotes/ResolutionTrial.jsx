// Offline resolution trial for RN Notes. Build with ENTRY=ResolutionTrial.jsx (App.jsx stays the default).
// The 256 x 512 layout is split into eight 128 x 128 cells, one per 256 x 256 owned square (rows from the top,
// left first). Each cell starts with a marker naming its frame (A or B) and cell number, so a missing or stale
// square shows up as a blank or wrong-letter cell. Right swaps every cell between frame A and frame B.
// No timers, no state besides the frame letter: nothing repaints while idle.
import React from 'react';
import {View,Text,Pressable} from 'react-native';

const MARK={A:{bg:'#ffd34d',fg:'#1a1300'},B:{bg:'#4dd2ff',fg:'#001722'}};
const CELL=['#0e1620','#1a2532'];
const range=n=>Array.from({length:n},(_,i)=>i);

// Stripes one or two layout units wide (two or four phone-native pixels). Frame B inverts the phase.
function Stripes({unit,vertical,flip}){
  const count=Math.floor((vertical?48:32)/unit);
  return <View style={{flexDirection:vertical?'row':'column',width:vertical?48:112,height:vertical?40:32,
    backgroundColor:flip?'#000000':'#ffffff'}}>
    {range(count).map(i=><View key={i} style={{[vertical?'width':'height']:unit,
      [vertical?'height':'width']:'100%',backgroundColor:i%2?(flip?'#000000':'#ffffff'):(flip?'#ffffff':'#000000')}}/>)}
  </View>;
}

const small={fontSize:10,lineHeight:12,color:'#d8e2ec'};

function cells(f){
  const a=f==='A';
  return [
    <>
      <Text style={{fontSize:14,fontWeight:'bold',color:'#ffffff'}}>Resolution trial</Text>
      <Text style={small}>{a?'Frame A of 2. Press Right for frame B.':'Frame B of 2. Press Right for frame A.'}</Text>
      <Text style={small}>Each cell is one square. Its marker should match this frame.</Text>
    </>,
    <>
      <Text style={small}>Vertical stripes</Text>
      <View style={{flexDirection:'row',gap:8}}>
        <Stripes unit={1} vertical flip={!a}/><Stripes unit={2} vertical flip={!a}/>
      </View>
      <Text style={small}>{a?'left 1, right 2 units':'left 1, right 2 (inverted)'}</Text>
    </>,
    <>
      {[10,12,14,18].map(size=><Text key={size} numberOfLines={1} style={{fontSize:size,lineHeight:size+2,color:'#ffffff'}}>
        {a?`${size} Quick fox`:`${size} Lazy dog`}</Text>)}
      <Text style={small}>{a?'il1| O0 rn m mm':'0O |1li m mm rn'}</Text>
    </>,
    <>
      <Text style={small}>Horizontal stripes</Text>
      <Stripes unit={1} flip={!a}/>
      <Text style={small}>{a?'above 1 unit, below 2':'above 1, below 2 (inv.)'}</Text>
      <Stripes unit={2} flip={!a}/>
    </>,
    <>
      <Text style={small}>Low contrast text</Text>
      {[[0x80,0x88],[0x80,0x90],[0x30,0x38],[0xe0,0xe8]].map(([bg,fg])=>{
        const hex=v=>'#'+v.toString(16).repeat(3);
        return <View key={bg*256+fg} style={{backgroundColor:hex(bg),paddingHorizontal:3}}>
          <Text style={{fontSize:12,lineHeight:16,color:hex(fg)}}>{a?`${fg-bg} steps apart`:`${fg-bg} levels apart`}</Text>
        </View>;
      })}
    </>,
    <>
      {(a?['01 Bread','02 Apples','03 Milk','04 Coffee','05 Rice','06 Lemons','07 Pasta']
         :['08 Butter','09 Pears','10 Tea','11 Beans','12 Onions','13 Honey','14 Salt']).map(row=>
        <Text key={row} style={{fontSize:10,lineHeight:11,color:'#e8eef4'}}>{row}</Text>)}
    </>,
    <>
      <Text style={small}>Letter spacing</Text>
      {(a?['iiiiiiiiiiiiiiii','llllllllllllllll','||||||||||||||||','1l1l1l1l1l1l1l1l']
         :['IIIIIIIIIIIIIIII','jjjjjjjjjjjjjjjj','::::::::::::::::','.,.,.,.,.,.,.,.,']).map(row=>
        <Text key={row} numberOfLines={1} style={{fontSize:12,lineHeight:14,color:'#ffffff'}}>{row}</Text>)}
    </>,
    <>
      <Text style={small}>{a?'Last cell. Every marker on the page should say A.':'Last cell. Every marker on the page should say B.'}</Text>
      <View style={{flexDirection:'row',gap:2}}>
        {range(12).map(i=><View key={i} style={{width:6,height:6,backgroundColor:i%2===(a?0:1)?'#ffffff':'#ff5a5a'}}/>)}
      </View>
    </>,
  ];
}

export default function ResolutionTrial(){
  const [frame,setFrame]=React.useState('A');
  const mark=MARK[frame];
  return <Pressable accessibilityState={{selected:true}} onPress={()=>setFrame(frame==='A'?'B':'A')}
    style={{width:256,height:512,flexDirection:'row',flexWrap:'wrap',backgroundColor:'#000000'}}>
    {cells(frame).map((body,i)=>
      <View key={i} style={{width:128,height:128,overflow:'hidden',padding:4,gap:3,
        backgroundColor:CELL[(i+(i>>1))%2]}}>
        <View style={{flexDirection:'row',alignItems:'center',gap:4}}>
          <View style={{backgroundColor:mark.bg,paddingHorizontal:4}}>
            <Text style={{fontSize:12,lineHeight:14,fontWeight:'bold',color:mark.fg}}>{frame+(i+1)}</Text>
          </View>
        </View>
        {body}
        <View style={{position:'absolute',right:0,bottom:0,width:8,height:8,backgroundColor:mark.bg}}/>
      </View>)}
  </Pressable>;
}
