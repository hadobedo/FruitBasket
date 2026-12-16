import React from 'react';
import {View, Text, ScrollView, StyleSheet} from 'react-native';

const ink = '#eff4ff', muted = '#a1b2ce', mint = '#65e1bc', blue = '#9bb6ff';
const threads = [
  ['Phone layout', 'Check long messages on the small screen.', true],
  ['Audio output', 'Compare speaker volume.', false],
  ['App updates', 'Keep the selected row after a refresh.', true],
  ['Keyboard', 'Try a second line of text.', false],
  ['Gamepad input', 'Scroll down to the last card and back up.', true],
  ['Release notes', 'Ready for review.', false],
];

const styles = StyleSheet.create({
  page: {flex: 1, padding: 12, backgroundColor: '#10182a', gap: 10},
  header: {flexDirection: 'row', alignItems: 'center', justifyContent: 'space-between'},
  badge: {paddingHorizontal: 8, paddingVertical: 4, borderRadius: 8, backgroundColor: '#27395a'},
  card: {backgroundColor: '#1c2840', borderRadius: 10, padding: 10, gap: 4},
  row: {flexDirection: 'row', gap: 7, alignItems: 'center'},
  title: {color: ink, fontSize: 15, fontWeight: 'bold', flex: 1},
  detail: {fontSize: 13, lineHeight: 17, color: muted},
});

function Card({item, index}) {
  const [title, detail, active] = item;
  return (
    <View style={styles.card}>
      <View style={styles.row}>
        <View style={{width: 7, height: 7, borderRadius: 4, backgroundColor: active ? mint : muted}} />
        <Text style={styles.title}>{title}</Text>
        <Text style={{fontSize: 12, color: muted}}>{'#' + (index + 1)}</Text>
      </View>
      <Text style={styles.detail}>{detail}</Text>
    </View>
  );
}

export default function App() {
  const [active, setActive] = React.useState(false);
  onButton = key => setActive(key === 'right');
  return (
    <View style={styles.page}>
      <View style={styles.header}>
        <Text style={{color: ink, fontSize: 21, fontWeight: 'bold'}}>Threads</Text>
        <View style={[styles.badge, active && {backgroundColor: '#194638'}]}>
          <Text style={{color: active ? mint : blue, fontWeight: 'bold', fontSize: 12}}>
            {active ? 'Active  3' : 'All  6'}
          </Text>
        </View>
      </View>
      <ScrollView style={{flex: 1, gap: 7}}>
        {threads.map((item, index) => active && !item[2] ? null :
          <Card key={item[0]} item={item} index={index} />)}
      </ScrollView>
    </View>
  );
}
