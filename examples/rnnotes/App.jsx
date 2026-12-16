import React from 'react';
import {Image,View,Text,ScrollView,Pressable,requireNativeComponent} from 'react-native';
import {registerNativeView} from 'expo';
import Markdown from '../../sdk/react-native/markdown';

registerNativeView('NotebookTitle',({title})=>
  <View style={{flexDirection:'row',alignItems:'center',gap:10}}>
    <Image source={require('./mark.png')} style={{width:42,height:42}}/>
    <Text style={{fontSize:22,fontWeight:'bold',color:'#ffffff'}}>{title}</Text>
  </View>);
const Title=requireNativeComponent('NotebookTitle');
const notes=['**Layout**\nUse View to group controls.','**Text**\nWrap strings in `Text` components.',
  '**Scrolling**\nPut long content in a ScrollView.','**Input**\nPress Right to switch lists.',
  '**Build**\nExport a default component from App.jsx.','**Preview**\nRun desktop tests before sending to the phone.'];

export default function App(){
  const [compact,toggle]=React.useState(false);
  return <View style={{flex:1,backgroundColor:'#143754',padding:12,gap:12}}>
    <Title title="Field notes"/>
    <ScrollView style={{flex:1,gap:10}}>
      {notes.map(note=><View key={note} style={{padding:12,backgroundColor:'#215174',borderRadius:12}}>
        <Markdown text={compact?note.split('\n')[0]:note}/>
      </View>)}
    </ScrollView>
    <Pressable accessibilityState={{selected:true}} onPress={()=>toggle(!compact)}
      style={{backgroundColor:'#9ce2cf',padding:10,borderRadius:12}}>
      <Text style={{color:'#112f40',fontSize:14,fontWeight:'bold'}}>{compact?'Right for full notes':'Right for titles only'}</Text>
    </Pressable>
  </View>;
}
