// Hello World's React Native tab (make HYBRID=1): the same counter as the Native tab. app.c keeps the count; this
// page reads it with NativeModules.FruitBasket and changes it by sending "tap" / "reset" (sdk/react-native/embed.h).
import React from 'react';
import {View, Text, Pressable, NativeModules} from 'react-native';

const host = NativeModules.FruitBasket;
// FruitBasket's look (phonekit.look), in 256 x 455 (RN_ASPECT=1, the phone screen's 9:16)
const INK = '#ffffff', GRAY = '#8e8e93', LINK = '#0a84ff', RED = '#ff453a', CELL = '#1c1c1e', HAIR = '#38383a';
const ITEMS = ['native', 'tap', 'reset'];   // what Up / Down step through (the Native tab, then the actions)

function Row({label, value, color = INK, selected, onPress, last}) {
  const body = <>
    <Text style={{color, fontSize: 14}}>{label}</Text>
    {value !== undefined && <Text style={{color: GRAY, fontSize: 14}}>{value}</Text>}
  </>;
  const style = {height: 35, paddingHorizontal: 12, flexDirection: 'row', alignItems: 'center', justifyContent: 'space-between',
    backgroundColor: selected ? HAIR : CELL};
  const line = !last && <View style={{position: 'absolute', left: 12, right: 0, bottom: 0, height: 1, backgroundColor: HAIR}}/>;
  if (!onPress) return <View style={style}>{body}{line}</View>;
  return <Pressable accessibilityState={{selected}} onPress={onPress} style={style}>{body}{line}</Pressable>;
}

function Section({title}) {
  return <Text style={{color: GRAY, fontSize: 10, marginLeft: 12, marginTop: 14, marginBottom: 5}}>{title}</Text>;
}

function Tab({label, current, selected, onPress}) {
  const style = {flex: 1, height: 30, alignItems: 'center', justifyContent: 'center', borderRadius: 6,
    backgroundColor: selected ? HAIR : undefined};
  const body = <>
    <Text style={{color: current ? LINK : GRAY, fontSize: 14}}>{label}</Text>
    {current && <View style={{position: 'absolute', bottom: 0, left: 20, right: 20, height: 2, backgroundColor: LINK}}/>}
  </>;
  if (current) return <View style={style}>{body}</View>;
  return <Pressable accessibilityState={{selected}} onPress={onPress} style={style}>{body}</Pressable>;
}

export default function App() {
  const state = React.useSyncExternalStore(host.subscribe, host.getState) || {taps: 0, goal: 10, uptime: '0:00'};
  const [item, setItem] = React.useState(1);
  React.useEffect(() => {
    // Cross alone runs the selected row (Right only moves: here it does nothing), as on the Native tab
    globalThis.padCross = true;
    globalThis.onButton = key => {
      if (key === 'open') setItem(1);   // back on this tab: Tap me, as on the Native tab
      if (key === 'up') setItem(i => (i + ITEMS.length - 1) % ITEMS.length);
      if (key === 'down') setItem(i => (i + 1) % ITEMS.length);
    };
  }, []);
  const {taps, goal, uptime} = state;
  const shown = Math.min(taps, goal);
  return <View style={{flex: 1, backgroundColor: '#000000'}}>
    <Text style={{color: INK, fontSize: 22, fontWeight: 'bold', textAlign: 'center', marginTop: 20}}>Hello, world!</Text>
    <View style={{flexDirection: 'row', marginHorizontal: 12, marginTop: 10, gap: 4}}>
      <Tab label="Native" selected={ITEMS[item] === 'native'} onPress={() => host.send('native')}/>
      <Tab label="React Native" current/>
    </View>
    <Section title="STATUS"/>
    <View>
      <Row label="Running for" value={uptime}/>
      <Row label="Taps" value={`${taps} of ${goal}`} last/>
    </View>
    <View style={{marginHorizontal: 12, marginTop: 8, height: 6, borderRadius: 3, backgroundColor: '#2c2c2e', overflow: 'hidden'}}>
      <View style={{width: `${shown * 100 / goal}%`, height: 6, backgroundColor: LINK}}/>
    </View>
    <Section title="ACTIONS"/>
    <View>
      <Row label="Tap me" color={LINK} selected={ITEMS[item] === 'tap'} onPress={() => host.send('tap')}/>
      <Row label="Reset" color={RED} selected={ITEMS[item] === 'reset'} onPress={() => host.send('reset')} last/>
    </View>
    <Text style={{color: LINK, fontSize: 14, textAlign: 'center', marginTop: 14, opacity: taps >= goal ? 1 : 0}}>Ten taps - nice!</Text>
    <Text style={{color: GRAY, fontSize: 10, textAlign: 'center', position: 'absolute', left: 0, right: 0, bottom: 12}}>
      Cross to press, L1 / R1 for tabs
    </Text>
  </View>;
}
