// Fixture for tests/rn_input_test.py: Down selects the Pressable, Up switches padButtons, Left padCross, and the
// screen shows the last key onButton got and how many times the Pressable ran.
import React from 'react';
import {View, Text, Pressable} from 'react-native';

export default function App() {
  const [last, setLast] = React.useState('none');
  const [presses, setPresses] = React.useState(0);
  const [selected, setSelected] = React.useState(false);
  onButton = key => {
    if (key === 'down') setSelected(!selected);
    if (key === 'up') padButtons = !padButtons;
    if (key === 'left') padCross = !padCross;
    setLast(key);
  };
  return <View style={{flex: 1, backgroundColor: '#000000', padding: 10, gap: 10}}>
    <Text style={{color: '#ffffff', fontSize: 20}}>{'key ' + last}</Text>
    <Pressable accessibilityState={{selected}} onPress={() => setPresses(presses + 1)}>
      <Text style={{color: '#ffffff', fontSize: 20}}>{'presses ' + presses + (selected ? ' selected' : '')}</Text>
    </Pressable>
  </View>;
}
