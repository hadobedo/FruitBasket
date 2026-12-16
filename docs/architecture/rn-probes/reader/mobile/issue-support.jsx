import React from 'react';
import {Text} from 'react-native';

export function issueStatus(state){
  const open=state.category==='open';
  return {label:state.name,icon:open?'git.issue':'checkmark.circle',
    tint:open?'accent-adaptive-emerald-600-400':'accent-icon-muted'};
}
export const PullRequestAvatar=()=>null;
export const PullRequestConflictBadge=()=><Text style={{color:'#ff9988',fontSize:10}}>!</Text>;
export const PullRequestDiffStats=({additions,deletions})=>
  <Text style={{color:'#84dca4',fontSize:10}}>+{additions} / -{deletions}</Text>;
