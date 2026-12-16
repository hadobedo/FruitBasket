import React from 'react';
import {View,Text,ScrollView} from 'react-native';
import Markdown,{textPages} from '../../../../../sdk/react-native/markdown';
import {PullRequestListRow} from 'apps/mobile/src/features/pull-requests/PullRequestListRow';
import {IssueListRow} from 'apps/mobile/src/features/issues/IssueListRow';
import {mergeUsage} from 'packages/shared/src/usageMerge';
import {formatUsd,formatTokens} from 'packages/shared/src/usageFormat';
import {rpc,pullDiff} from '../direct';

const muted={color:'#aaa',fontSize:12}, body={color:'#eee',fontSize:14,lineHeight:19};

export function usage(days=7){
  const now=Date.now(), day=offset=>new Date(now-offset*86400000).toISOString().slice(0,10);
  const summary=rpc('server.getUsageSummary',{sinceDay:day(days-1),untilDay:day(0),
    timeZone:'UTC',resolution:'day',provisional:true,maxStaleMs:60000});
  const data=mergeUsage([{environmentId:'local',label:'Local',summary}],6);
  if(data.contractMismatches.length)throw Error('Incompatible T3 usage version.');
  const partial=summary.sources.some(s=>['partial','failed'].includes(s.status))||summary.accessRequests?.length;
  return {section:'usage',title:'Usage / '+days+'d',days,data,rows:data.providers,
    notice:partial?'Some sources unavailable':summary.sources.some(s=>s.refreshing)?'Refreshing. Check again shortly.':''};
}

export function listing(section,state='open',cursors,options={}){
  const pulls=section==='pullRequests';
  const result=rpc(section+'.list',{state,involvement:'all',...options,limit:20,...(cursors?{cursors}:{})});
  const label=pulls?'Pulls':'Issues';
  const notice=result.errors[0]?.message||(!result.entries.length?
    !pulls&&!result.trackers.some(t=>t.configured)?'No tracker configured in T3.':
    'No '+(state==='all'?'':state+' ')+label.toLowerCase()+'.':'');
  return {section,title:label+' / '+(options.query||options.involvement||state),state,options,rows:result.entries,notice,
    next:Object.keys(result.nextCursors||{}).length?result.nextCursors:null};
}

function issueRef({projectId,tracker,host,scope,key}){
  return {projectId,tracker,host,scope,key};
}

export function loadDetail(section,item,refresh=false){
  if(section==='pullRequests'){
    const {projectId,host,repository,number}=item;
    const ref={projectId,host,repository,number};
    if(refresh)rpc('pullRequests.invalidate',{reference:ref});
    const pr=rpc('pullRequests.detail',ref);
    return {title:'#'+number,detail:{...pr,displayKey:'#'+number,scope:repository},ref,pull:true,part:0};
  }
  const detail=rpc('issues.detail',{...issueRef(item),refresh});
  return {title:detail.displayKey,detail,part:0};
}

export function older(panel){
  const item=panel.detail;
  const page=rpc('issues.comments',{...issueRef(item),cursor:item.commentsCursor});
  return {...panel,part:0,detail:{...item,comments:page.comments,commentsCursor:page.nextCursor}};
}

export function postComment({item,audience,ref,verdict},body){
  if(verdict)return rpc('pullRequests.submitReview',{...ref,verdict,expectedHeadSha:item.headSha,body,comments:[]});
  if(ref)return rpc('pullRequests.comment',{...ref,body});
  rpc('issues.comment',{...issueRef(item),body,audience});
}

export function changeState(item,state){
  rpc('issues.setState',{...issueRef(item),state});
}

export function discussion(panel){
  const activity=rpc('pullRequests.activity',panel.ref);
  const comments=[...activity.comments];
  for(const thread of [...activity.reviewThreads,...(activity.overviewThreads||[])])
    comments.push(...thread.comments);
  if(activity.commentsTruncated||activity.reviewThreadsTruncated)
    comments.push({body:'T3 returned a partial discussion.'});
  return {...panel,part:comments.length?1:0,detail:{...panel.detail,comments}};
}

export function changes(panel){
  const diff=pullDiff(panel.ref,panel.cursor);
  return {...panel,part:0,patch:true,cursor:diff.nextCursor,
    detail:{...panel.detail,comments:[],body:(diff.truncated?'Partial diff\n':'')+(diff.patch||'No changes')}};
}

export function breakdown(page){
  const provider=page.rows[page.index].provider, data=page.data;
  const labels=[];
  for(const m of data.models.filter(m=>m.provider===provider))
    labels.push([m.model,formatTokens(m.totalTokens)+' tokens / '+formatUsd(m.costUsd)+(m.unpricedRecords?' + unpriced':'')]);
  for(const day of [...data.daily].reverse()){
    const totals=day.byProvider.get(provider);
    if(totals)labels.push([day.day,formatTokens(totals.totalTokens)+' tokens / '+formatUsd(totals.costUsd)]);
  }
  return labels;
}

// Bound each Fabric tree, including long logs and discussions.
export function parts(item){
  const result=[];
  for(const entry of [item,...(item.comments||[])]){
    for(const text of textPages(entry.body||'No description'))
      result.push({author:entry.author?.login||'Unknown',audience:entry.audience,text});
  }
  return result;
}

export function Detail({panel}){
  const {detail:item,pull,part}=panel;
  const pages=parts(item);
  const current=pages[part];
  return <ScrollView style={{flex:1,gap:9}}>
    <Text style={muted}>{pull?item.repository:item.scope} / {pull?item.state:item.state.name}</Text>
    <Text style={[body,{fontWeight:'bold'}]}>{item.title}</Text>
    {pull&&<Text style={muted}>{item.headBranch} -&gt; {item.baseBranch}{'\n'}
      +{item.additions} / -{item.deletions} in {item.changedFiles} files{'\n'}
      {item.reviewDecision||'No review decision'} / {item.mergeability}{'\n'}
      {item.checks.length?item.checks.slice(0,12).map(c=>c.name.slice(0,64)+' / '+c.status).join('\n'):'No checks'}</Text>}
    <Text style={muted}>{current.author} {current.audience||''} / {part+1} of {pages.length}</Text>
    {panel.patch?<Text style={body}>{current.text}</Text>:<Markdown text={current.text} nodeBudget={256}/>}
  </ScrollView>;
}

export function Section({page,focused,onSelect}){
  const Row=page.section==='pullRequests'?PullRequestListRow:IssueListRow;
  const {rows,index,data,notice}=page;
  const start=Math.max(0,Math.min(index-1,rows.length-3));
  return <View style={{gap:8}}>
    {!!notice&&<Text numberOfLines={2} style={muted}>{notice}</Text>}
    {data?<React.Fragment>
      <Text style={muted}>Last {page.days} days / UTC</Text>
      <Text style={{fontSize:23,color:'#fff'}}>{formatTokens(data.totalTokens)} tokens</Text>
      <Text style={body}>{formatUsd(data.costUsd)}{data.costQuality.unpricedShare?' + unpriced usage':''}</Text>
      <Text style={muted}>Input   {formatTokens(data.uncachedInputTokens)}</Text>
      <Text style={muted}>Cached input   {formatTokens(data.cachedInputTokens)}</Text>
      <Text style={muted}>Output   {formatTokens(data.outputTokens)}</Text>
      <Text style={muted}>Reasoning   {formatTokens(data.reasoningTokens)}</Text>
      {rows.slice(start,start+3).map((p,i)=><View key={p.provider} style={{padding:6,backgroundColor:focused&&start+i===index?'#233752':'#191919'}}>
        <Text style={body}>{p.provider}</Text>
        <Text style={muted}>{formatTokens(p.totalTokens)} tokens / {formatUsd(p.costUsd)}</Text>
      </View>)}
    </React.Fragment>:rows.slice(start,start+3).map((item,i)=>
      <Row busy={false} getActions={()=>[]} key={start+i} item={item} sidebar={false} selected={focused&&start+i===index} onSelect={onSelect}/>)}
  </View>;
}
