import React from 'react';
import {View, Text, ScrollView} from 'react-native';

export default function Grid() {
  const [light, setLight] = React.useState(false);
  onButton = key => setLight(key === 'right');
  return (
    <View style={{flex: 1, backgroundColor: light ? '#fae8c9' : '#1f1633', padding: 12}}>
      <ScrollView style={{flex: 1, gap: 8}}>
        {Array.from({length: 8}, (_, row) =>
          <View key={row} style={{flexDirection: 'row', justifyContent: 'space-between'}}>
            {[0, 1].map(col =>
              <View key={col} style={{width: '48%', height: 66, justifyContent: 'center',
                                     borderRadius: 12, backgroundColor: col ? '#fac17b' : '#c3b0f9'}}>
                <Text style={{textAlign: 'center', fontSize: 22, fontWeight: 'bold', color: '#291d44'}}>
                  {String(2 * row + col + 1)}
                </Text>
              </View>)}
          </View>)}
      </ScrollView>
      <Text style={{color: light ? '#291d44' : '#fae8c9', marginTop: 8, textAlign: 'center'}}>Two columns</Text>
    </View>
  );
}
