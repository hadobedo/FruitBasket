import {useState} from 'react';
import {Text,View} from 'react-native';
import Home from '../home/index';
import Feed from '../feed/index';
import Composer from '../composer/index';
import {SymbolView} from 'apps/mobile/src/components/ui/AppSymbol';
import {dark} from 'mobile-theme.css';

export default function App(){
  const [selected,select]=useState(null);
  if(!selected)return <Home onSelectThread={select}/>;
  onButton=key=>{if(key==='left')select(null);};
  return <View style={{flex:1,backgroundColor:dark['--color-screen']}}>
    <View className="flex-row items-center gap-2 px-4 py-3 bg-row-hover">
      <SymbolView name="arrow.left" size={17} tintColor={dark['--color-foreground']}/>
      <Text className="text-foreground" numberOfLines={1}>{selected.title}</Text>
    </View>
    <Feed embedded/>
    <Composer embedded/>
  </View>;
}
