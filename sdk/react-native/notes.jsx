import React from 'react';
import {View,Text,ScrollView} from 'react-native';
import Markdown from './markdown';

const notes=[
  ['Layout','Use **View** to group related controls.'],
  ['Text','Wrap strings in `Text` components.'],
  ['Scroll','Put long content inside a ScrollView.'],
  ['Input','Use Left and Right to change the list.'],
  ['Build','Export a default component from your entry file.'],
  ['Preview','Test on desktop before running on the phone.'],
];

export default function Notes(){
  const [compact,setCompact]=React.useState(false);
  onButton=key=>setCompact(key==='right');
  return <View style={{flex:1,padding:10,backgroundColor:'#111827'}}>
    <Text style={{height:34,color:'#9bc4ff',fontSize:14}}>
      {compact?'Left for full notes':'Right for titles only'}
    </Text>
    <ScrollView style={{flex:1,gap:12}}>
      {notes.map(([title,text])=><Markdown key={title} text={'## '+title+(compact?'':'\n'+text)}/>)}
    </ScrollView>
  </View>;
}
