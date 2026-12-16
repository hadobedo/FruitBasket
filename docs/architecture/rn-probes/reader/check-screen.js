var labels=[];
function visit(nodes){
  for(const n of nodes){
    if(n.name==='RCTRawText') labels.push(n.props.text);
    visit(n.children);
  }
}
visit(frame('open'));
if (!labels.join('').trim()) throw Error('No visible text mounted');
print(JSON.stringify(labels).slice(0,1000));
