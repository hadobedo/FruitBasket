function expectScreen(key,...expected){
  labels=[];
  visit(frame(key));
  for(const label of expected)
    if(!labels.includes(label))throw Error('Missing '+label+' in '+JSON.stringify(labels));
}
expectScreen('open','SDK navigation','Keyboard focus');
expectScreen('right','Did the build pass?','The build passed on the desktop.','Ask anything');
globalThis.inputText='Local draft';
expectScreen('draft','Local draft');
expectScreen('left','SDK navigation','Keyboard focus');
print('Home -> feed with composer -> draft -> home passed');
