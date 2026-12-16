function hasBackground(nodes,color){
  return nodes.some(n=>n.props.style?.backgroundColor===color||hasBackground(n.children,color));
}
function checkDraft(text){
  globalThis.inputText=text;
  labels=[];
  const tree=frame('draft');
  visit(tree);
  if(!labels.includes(text||'Ask anything'))throw Error('Draft did not update '+JSON.stringify(labels));
  if(!hasBackground(tree,text?'#346bf1':'#343434'))throw Error('Send button did not change state');
}
checkDraft('Desktop test');
checkDraft('');
