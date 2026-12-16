import '../../../../sdk/react-native/intl';
import {AppTextInput} from 'apps/mobile/src/components/ui/AppText';
import {MenuPopupItems} from 'apps/mobile/src/components/ui/MenuPopup';
import {MenuFocus} from '../../../../sdk/react-native/compose';
import {prepareThumbnails,AttachmentPreview,previewAttachment} from './media';
import {Workspace} from './mobile/tabs';
import {AndroidWorkspaceNavigation} from 'apps/mobile/src/features/layout/workspace/AndroidWorkspaceNavigation.android';
import {initialWorkspaceTabsState,workspaceTabsReducer} from 'apps/mobile/src/features/layout/workspace/workspace-tabs-state';
import {visibleNavigationTabs} from 'apps/mobile/src/features/layout/workspace/navigation-tab-order';
import {usage,listing,loadDetail,older,postComment,changeState,discussion,changes,breakdown,parts,Section,Detail} from './mobile/pages';
import Markdown,{textPages} from '../../../../sdk/react-native/markdown';
import Home from './home/index';
import Feed from './feed/index';
import Composer from './composer/index';

import {forgetSession,restoreSession,saveSession,direct,paired,pair,rpc,draftProviders,launchThread,readDirect,readModels,writeDirect} from './direct';

import React from 'react';
import {SymbolView} from "apps/mobile/src/components/ui/AppSymbol";
import {View, Text, ScrollView} from 'react-native';

const ink='#f5f5f5', gray='#a3a3a3', accent='#82adff', green='#58cf93';
const clean = s => String(s || '').replace(/[\u2018\u2019]/g,"'").replace(/[\u201c\u201d]/g,'"')
  .replace(/[\u2013\u2014]/g,'-').replace(/[^\x20-\x7e\n]/g,' ');
const short = (s,n) => s.length > n ? s.slice(0,n-3)+'...' : s;
const errors = {'428':'Pair on the PC, then press Right.', '401':'Pairing expired.',
  '403':'Read permission denied.', '413':'This page exceeds the memory limit.',
  '404':'Thread unavailable.', offline:'Connection lost.', tls:'HTTPS verification failed.'};

function read(id='',cursor='') {
  if(direct)return readDirect(id,cursor);
  const body=readT3(id,cursor);
  if (!body || body[0]!=='{') throw Error(errors[body] || 'Could not load T3.');
  try {return JSON.parse(body);} catch {throw Error('Invalid response.');}
}
function chats() {
  const data=read();
  if(!Array.isArray(data.projects)||!Array.isArray(data.threads)) throw Error('Unsupported T3 version.');
  const byId=new Map(data.projects.filter(p=>!p.archivedAt&&!p.deletedAt).map(p=>[p.id,{id:p.id,workspaceRoot:p.workspaceRoot||p.id,title:clean(p.title)||'No project'}]));
  const rows=data.threads.filter(t=>!t.archivedAt&&!t.deletedAt).map(t=>({
    modelSelection:{instanceId:t.modelSelection?.instanceId||t.providerInstanceId||t.modelSelection?.provider||'codex',model:t.modelSelection?.model||'default'},
    id:t.id,cwd:t.worktreePath||byId.get(t.projectId)?.workspaceRoot,title:clean(t.title)||'Untitled',project:byId.get(t.projectId),
    model:clean(t.modelSelection?.model),provider:clean(t.modelSelection?.provider||t.providerInstanceId),
    environment:clean(data.environment?.name)||(direct?'192.168.1.111':'T3 Code'),
    pr:t.linkedPullRequest||t.branchPullRequest,pending:!!(t.hasPendingApprovals||t.pendingRuntimeRequest),input:!!t.hasPendingUserInput,
    time:t.updatedAt||t.createdAt||'',status:t.runtime?.status??t.status
  }));
  rows.sort((a,b)=>a.time<b.time?1:a.time>b.time?-1:0);
  return {title:'Chats',home:true,rows,index:0,projects:[...byId.values()],environment:clean(data.environment?.name)||'192.168.1.111'};
}
function conversation(thread,cursor='') {
  const data=read(thread.id,cursor);
  if(!Array.isArray(data.rows)) throw Error('Unknown history format.');
  const rows=[];
  for(const m of data.rows){
    const text=clean(m.text).trim() || (m.attachments?.length?'':'...');
    // Keep long replies intact across multiple native text nodes.
    for(let i=0;i<Math.max(1,text.length);i+=1600)
      rows.push({...m,attachments:i?[]:m.attachments,text:text.slice(i,i+1600),continuation:i>0});
  }
  prepareThumbnails(activity(rows,false).slice(-10));
  return {id:thread.id,cwd:data.worktreePath||thread.cwd,checkpoint:data.checkpoint,projectId:thread.project?.id,modelSelection:data.modelSelection??thread.modelSelection,pullRequests:[],title:thread.title,model:thread.model,project:thread.project,environment:thread.environment,chat:true,rows,skip:0,
    canWrite:data.canWrite===true, approvals:data.approvals||[],cursor:data.cursor,older:!!cursor,status:data.status};
}
const row={flexDirection:'row',alignItems:'center',gap:6};
const caption={fontSize:11,color:gray};
const surface='#1a1b1b', bg='#0a0a0a';
function Dot({color}){
  return <View style={{width:7,height:7,borderRadius:4,backgroundColor:color}}/>;
}
function Chats({page,open,focused}){
  // Keep the selected row mounted even in large workspaces.
  const start=Math.max(0,Math.min(page.index-3,page.rows.length-5));
  const window=page.rows.slice(start,start+5);
  const environmentId=window[0].environment;
  const projects=new Map();
  const threads=window.map(t=>{
    if(t.project)projects.set(t.project.id,{...t.project,environmentId,archivedAt:null,pinnedAt:null});
    const time=t.time;
    return {id:t.id,title:t.title,environmentId,projectId:t.project?.id??null,
      archivedAt:null,group:null,latestRun:null,runtime:t.status?{status:t.status}:null,modelSelection:t.modelSelection,
      pendingSubagentRequest:null,hasPendingApprovals:t.pending,hasPendingUserInput:t.input,
      pendingGuestMessageCount:0,lineage:{relationshipToParent:null},
      connectionPhase:'connected',createdAt:time,updatedAt:time};
  });
  return <Home threads={threads} projects={[...projects.values()]} selectedIndex={focused?page.index-start:-1}
    environments={[{environmentId,label:environmentId,connectionState:'connected'}]}
    onSelectThread={thread=>open(window.find(t=>t.id===thread.id))}/>;
}
const symbols={
  'Search':'magnifyingglass','Working':'clock','Approvals':'checkmark.circle',
  'Pull requests':'arrow.triangle.branch','All chats / refresh':'arrow.clockwise',
  'Projects':'folder','Write a message':'square.and.pencil','Choose model':'cpu',
  'Show tool activity':'chevron.down','Collapse tool activity':'chevron.up',
  'Allow once':'checkmark','Cancel':'xmark','Decline':'xmark.circle','Send':'arrow.up','Edit':'pencil',
};
function Menu({page}){
  const start=Math.max(0,page.index-4);
  return <View style={{gap:3}}>
    {page.rows.slice(start,start+5).map((item,i)=>{
      const selected=start+i===page.index;
      const action={...item,image:page.projects?'folder':page.models?undefined:symbols[item.title],attributes:{destructive:page.confirm&&item.title==='Decline'},
        state:page.checked===start+i?'on':undefined};
      return <MenuFocus.Provider key={item.id} value={selected}>
        <MenuPopupItems menuWidth={238} actions={[action]} onPress={()=>onButton('right')}/>
      </MenuFocus.Provider>;
    })}
    {page.rows.length>5&&<Text style={caption}>{page.index+1} / {page.rows.length}</Text>}
  </View>;
}
function pageIndex(index,count,key){
  return Math.max(0,Math.min(count-1,index+(key==='pageUp'?-6:6)));
}
function activity(rows,expanded){
  const list=[];
  for(const m of rows){
    const prev=list[list.length-1];
    if(!expanded && m.author==='Tool' && prev?.author==='Tool' && !m.continuation){
      list[list.length-1]={...m,count:(prev.count||1)+1,failures:(prev.failures??Number(prev.status==='failed'))+Number(m.status==='failed')};
    }else list.push(m);
  }
  return list;
}
function Chat({page,timeline}) {
  const end=timeline.length-page.skip;
  const start=Math.max(0,end-10);
  const visible=timeline.slice(start,end).map(m=>{
    if(!m.attachments?.length)return m;
    const files=m.attachments.filter(a=>a.type==='file');
    const names=files.map(a=>'[File] '+short(clean(a.name),80));
    return {...m,text:[m.text,...names].filter(Boolean).join('\n').slice(0,3000),
      attachments:m.attachments.filter(a=>a.type==='image')};
  });
  // Use the same four newest attachments as the native thumbnail cache.
  let skip=Math.max(0,visible.reduce((n,m)=>n+(m.attachments?.length||0),0)-4);
  const messages=visible.map((m,i)=>{
    const omitted=Math.min(skip,m.attachments?.length||0);
    skip-=omitted;
    const attachments=(m.attachments||[]).slice(omitted);
    const id=String(start+i);
    const createdAt=m.time||'1970-01-01T00:00:00Z';
    const tool=m.author==='Tool';
    let text=m.count ? m.count+' tool calls'+(m.failures?', '+m.failures+' failed':'')
      : tool ? '**'+(m.status||'Tool')+'** '+m.text : m.text;
    if(omitted)text+=(text?'\n':'')+'['+omitted+' more images]';
    // The transport already folds tool groups. Keep each projected row visible.
    return {type:'message',id,createdAt,message:{id,createdAt,updatedAt:createdAt,attachments,text,
      role:m.author==='You'?'user':'assistant', runId:id,streaming:!!m.streaming}};
  });
  return <Feed embedded messages={messages} page={page}/>;
}
function choices(title,labels,extra={}){
  return {...extra,title,index:0,rows:labels.map((title,i)=>({id:String(i),title,time:''}))};
}
function Review({panel,thread}) {
  if(panel.output||panel.command)return <ScrollView style={{flex:1}}>
    <Text style={caption}>{panel.output?'Right for actions':thread}</Text>
    <Text style={{color:ink,fontSize:13,lineHeight:17}}>{panel.text}</Text>
  </ScrollView>;
  if(panel.comment)return <ScrollView style={{flex:1,gap:8}}>
    <Text style={caption}>{panel.comment.item.scope} {panel.comment.item.displayKey}</Text>
    <Markdown text={panel.text}/>
  </ScrollView>;
  const prompt=panel.approval;
  return <ScrollView style={{flex:1,gap:8}}>
    <Text style={caption}>{thread}</Text>
    <Text style={{color:accent,fontSize:13}}>{prompt?prompt.title:'Message preview'}</Text>
    <Text style={{color:ink,fontSize:14,lineHeight:19}}>{prompt?prompt.detail:panel.text}</Text>
  </ScrollView>;
}
function submit(page,panel,model){
  const requestId=newT3RequestId();
  if(!requestId) throw Error('Could not start request.');
  const action=panel.approval?
    {type:'approval',approvalId:panel.approval.approvalId,decision:panel.index===1?'deny':'allow'}:
    {type:'send',text:panel.text,modelSelection:model||undefined};
  const result=direct?writeDirect(page.id,action,requestId):writeT3(page.id,JSON.stringify({...action,requestId}));
  if(result==='403')throw Error('This connection is read only.');
  if(result==='409')throw Error('Thread changed. Refresh and review again.');
  if(!result||result[0]!=='{'||JSON.parse(result).ok!==true)
    throw Error('No confirmation. Check the thread before retrying.');
}
const groups=['Done','Space','Delete','abcdef','ghijkl','mnopqr','stuvwx','yz','0123456789','Shift','.,?!:;','-_/+@#','()[]{}','<>=*&%','"\'~^|$','\\`'];
function Pad({panel}){
  const keys=panel.keys||groups;
  return <View style={{gap:7}}>
    <Text style={{color:ink,fontSize:14,lineHeight:18,height:40}}>{panel.text.slice(-45)+'_'}</Text>
    <View style={{flexDirection:'row',flexWrap:'wrap',gap:3}}>
      {keys.map((k,i)=><Text key={i} style={{width:75,fontSize:11,lineHeight:19,textAlign:'center',borderRadius:4,
        color:panel.index===i?'#101018':ink,backgroundColor:panel.index===i?accent:surface}}>{panel.upper?k.toUpperCase():k}</Text>)}
    </View>
  </View>;
}
function padKey(panel,key,show){
  const keys=panel.keys||groups;
  if(key==='left'){
    show(panel.keys?{...panel,keys:null,index:panel.group}:panel.parent??null);
    return;
  }
  if(key==='up'||key==='down'){
    show({...panel,index:(panel.index+(key==='down'?1:-1)+keys.length)%keys.length});
    return;
  }
  if(key!=='right')return;
  const k=keys[panel.index];
  if(k==='Done'){
    if(panel.text.trim())show({review:true,title:panel.draft?'New thread':'New message',draft:panel.draft,text:panel.text.trim()});
  }else if(k==='Delete')show({...panel,text:panel.text.slice(0,-1)});
  else if(k==='Shift')show({...panel,upper:!panel.upper});
  else if(panel.keys||k==='Space'){
    const letter=k==='Space'?' ':panel.upper?k.toUpperCase():k;
    show({...panel,keys:null,index:0,text:(panel.text+letter).slice(0,255)});
  }else show({...panel,keys:k.split(''),group:panel.index,index:0});
}
const alphabet=['ABCDEF','GHIJKL','MNOPQR','STUVWX','YZ2345','6789'];
const initialPair={code:'',index:0,group:null};
function PairScreen({state,error,mode}){
  const full=state.code.length===12;
  const options=state.group===null?alphabet:alphabet[state.group].split('');
  return <View style={{flex:1,padding:13,gap:10,backgroundColor:bg}}>
    <Text style={{color:ink,fontSize:17,fontWeight:'bold'}}>{mode==='unlock'?'Unlock saved sign-in':mode==='save'?'Choose a local code':mode==='confirm'?'Repeat local code':'Pair with T3 Code'}</Text>
    {mode&&<Text style={caption}>{mode==='unlock'?'Left on empty to pair again.':'Use 12 random characters. Keep this code private. Left on empty cancels.'}</Text>}
    <Text style={caption}>192.168.1.111:3773   /   Unencrypted LAN</Text>
    <Text style={{fontSize:14,color:ink}}>{'*'.repeat(state.code.length)+'_'.repeat(12-state.code.length)}</Text>
    {full?<Text style={{color:accent,fontSize:14}}>{mode?'Right to continue':'Right to connect'}</Text>:
      <View style={{flexDirection:'row',flexWrap:'wrap',gap:5}}>
        {options.map((s,i)=><Text key={i} style={{textAlign:'center',width:72,lineHeight:25,fontSize:12,borderRadius:6,
          backgroundColor:i===state.index?ink:surface,color:i===state.index?bg:ink}}>{s}</Text>)}
      </View>}
    <Text style={{...caption,color:error?'#ffb383':gray}}>{error||'Up / Down to choose. Right to select. Left to return or erase.'}</Text>
  </View>;
}
export default function App(){
  const [mode,setMode]=React.useState(()=>direct&&globalThis.localSession?.('exists')?'unlock':'');
  const firstCode=React.useRef('');
  function beginSave(){show(null);setEntry(initialPair);setMode('save');}
  function signOut(){
    const removed=forgetSession();
    show(null);setFocus(null);setModel(null);setStack([]);setMode('');setEntry(initialPair);
    dispatch({type:'select',tab:'threads'});
    setError(removed?'':'Could not delete saved sign-in.');
  }
  const [entry,setEntry]=React.useState(initialPair);
  const [stack,setStack]=React.useState([]);
  const [error,setError]=React.useState('');
  const [stale,setStale]=React.useState(false);
  const [expanded,expand]=React.useState(false);
  const [model,setModel]=React.useState(null);
  const [period,setPeriod]=React.useState(7);
  const [autoRefresh,setAutoRefresh]=React.useState(true);
  const [tabs,dispatch]=React.useReducer(workspaceTabsReducer,undefined,initialWorkspaceTabsState);
  const [focus,setFocus]=React.useState(null);
  const [panel,show]=React.useState(null);
  const page=stack[stack.length-1];
  const chat=!!page?.chat;
  const editorPage=panel?.draft??(chat&&model?{...page,modelSelection:model}:page);
  const timeline=React.useMemo(()=>chat?activity(page.rows,expanded):[],[page,expanded]);
  globalThis.readerScroll=chat && !error && !panel;
  globalThis.readerDetail=!!(panel?.review||panel?.detail||panel?.preview);
  globalThis.readerOlder=chat && !!(page.cursor || timeline.length-page.skip>10);
  globalThis.readerLive=autoRefresh && chat && !page.older && !error && !panel;
  function replace(next){setStack([...stack.slice(0,-1),next]);setStale(false);setError('');}
  function open(thread){
    setModel(null);
    try{setStack([page,conversation(thread)]);setError('');setStale(false);}
    catch(e){setError(short(clean(e.message),90));}
  }
  function filter(label,match,action={type:'select',tab:'threads'}){
    const all=page.all||page.rows;
    dispatch(action);
    replace({...page,section:null,all,index:0,title:label,rows:all.filter(match)});
    show(null);
  }
  function startDraft(){
    setFocus(null);
    if(!page.projects.length){setError('Create a project in T3 first.');return;}
    const current=page.rows[page.index]?.project?.id;
    const projects=[...page.projects].sort((a,b)=>Number(b.id===current)-Number(a.id===current));
    show(choices('New thread / Project',projects.map(p=>p.title),{newProjects:projects}));
  }
  // Keep one list per tab. A fresh Chats response or sign-out drops all slots.
  function workspace(){
    const {slots,...current}=page;
    return {...slots,[page.section||'threads']:current};
  }
  function loadSection(tab,value,cursors,options){
    setFocus(null);
    show(null);
    try{
      const next=tab==='usage'?usage(value||period):listing(tab,value,cursors,options);
      dispatch({type:'select',tab});
      replace({home:true,environment:page.environment,projects:page.projects,all:page.all||page.rows,index:0,slots:workspace(),...next});
    }catch(e){setError(short(clean(e.message),90));}
  }
  function openItem(item,refresh=false){
    try{show(loadDetail(page.section,item,refresh));}
    catch(e){setError(short(clean(e.message),90));}
  }
  function selectTab(action){
    setFocus(null);
    if(direct&&action.tab!==(page.section||'threads')&&page.slots?.[action.tab]){
      dispatch(action);
      replace({...page.slots[action.tab],slots:workspace()});
      return;
    }
    if(direct&&action.tab!=='threads')return loadSection(action.tab);
    if(action.tab==='threads')filter('Chats',()=>true);
    else if(action.tab==='pullRequests')filter('Pulls',t=>!!t.pr,action);
  }
  function create(panel){
    const created=launchThread(panel.draft,panel.text,newT3RequestId());
    const all=page.all||page.rows;
    const home={...page,section:null,slots:undefined,all:undefined,index:0,title:'Chats',rows:[created,...all.filter(t=>t.id!==created.id)]};
    dispatch({type:'select',tab:'threads'});
    setModel(null);
    setStack([home]);
    try{setStack([home,conversation(created)]);}
    catch{setError('Thread created. Refresh Chats to open it.');}
  }
  function browse(parent,directoryPath=''){
    if(!globalThis.workspaceAccess||!page.cwd)return;
    const result=rpc('projects.listEntries',{cwd:page.cwd,directoryPath});
    const entries=result.entries.filter(e=>!e.path.startsWith('/')&&!e.path.includes('\\')&&
      e.path.split('/').every(part=>part&&part!=='.'&&part!=='..'));
    const labels=entries.map(e=>clean(e.path.split('/').pop())+(e.kind==='directory'?'/':''));
    const title=directoryPath||'Workspace';
    show(labels.length?choices(title+(result.truncated?' / partial':''),labels,{entries,parent}):
      choices(title,['Empty directory'],{readOnly:true,parent}));
  }
  function previewText(title,info,text,markdown=false){
    const parts=[...textPages(text.replace(/\r\n?/g,'\n').replace(/\t/g,'  ')||'(empty)')];
    show({title,parent:panel,part:0,preview:{info,markdown,parts}});
  }
  function settings(){
    setFocus(null);
    show(choices('Settings',[expanded?'Collapse tool activity':'Expand tool activity','Refresh chats',
      'Live updates / '+(autoRefresh?'On':'Off'),...(direct?['Usage default / '+period+' days','Providers','Connection','Remember sign-in','Sign out']:[])],
      {settings:true}));
  }
  function terminal(parent){
    const session={threadId:page.id,terminalId:'fruitbasket'};
    const result=rpc('terminal.open',{...session,cwd:page.cwd,cols:32,rows:20});
    const text=clean(result.history.replace(/\x1b\[[0-?]*[ -/]*[@-~]/g,'')).trimEnd().slice(-1200);
    const target=result.supportsConditionalWrites&&result.pid?{...session,expectedPid:result.pid}:null;
    show({title:'Terminal',review:true,output:true,target,parent,text:text||result.status});
  }
  function input(value){
    const text=value.trim();
    if(!text){show(panel.parent??null);return;}
    if(/[^\x20-\x7e\n]/.test(text)){
      show(null);setError('Preview supports plain English characters only.');return;
    }
    if(panel.command){
      if(text.includes('\n'))throw Error('Enter a single line.');
      show({review:true,title:'Review command',command:panel.command,text,parent:panel.parent});
    }else if(panel.search&&page.section){
      if(text.length>200||text.includes('\n'))throw Error('Use a single line up to 200 characters.');
      loadSection(page.section,page.state,null,{query:text});
    }else if(panel.search){
      const query=text.toLowerCase();
      filter(text,t=>(t.title+' '+(t.project?.title||'')).toLowerCase().includes(query));
    }else if(panel.comment)show({review:true,comment:panel.comment,parent:panel.parent,title:panel.title,text});
    else show({review:true,title:panel.draft?'New thread':'New message',draft:panel.draft,text});
  }
  onButton=key=>{
    try{
      if(direct&&(!paired()||mode)){
        if(key==='poll'||key==='open')return;
        const {code,group,index}=entry;
        const count=group===null?alphabet.length:alphabet[group].length;
        setError('');
        if(key==='left'&&!code&&group===null&&mode){
          firstCode.current='';setMode('');return;
        }
        if(key==='left')setEntry({...initialPair,code:group===null?code.slice(0,-1):code});
        else if(key==='right'&&code.length===12){
          setEntry(initialPair);
          if(mode==='save'){
            firstCode.current=code;setMode('confirm');return;
          }
          if(mode==='confirm'){
            if(code!==firstCode.current){setError('Codes differ. Try again.');return;}
            saveSession(code);firstCode.current='';setMode('');return;
          }
          if(mode==='unlock')restoreSession(code);
          else {
            pair(code);
            globalThis.localSession?.('forget');
          }
          setMode('');
          setStack([chats()]);
        }else if(code.length<12){
          if(key==='right')setEntry(group===null?{code,group:index,index:0}:{...initialPair,code:code+alphabet[group][index]});
          if(key==='up'||key==='down')setEntry({...entry,index:(index+(key==='up'?-1:1)+count)%count});
        }
        return;
      }
      if(key==='open'){
        setFocus(null);show(null);
        if(chat)replace(conversation(page));
        else if(!page)replace(chats());
        return;
      }
      if(key==='poll'){
        if(globalThis.readerLive)replace(conversation(page));
        return;
      }
      if(focus){
        const lists=visibleNavigationTabs(undefined,direct?[]:['issues','usage']);
        const targets=[...lists,'settings',...(direct?['new']:[])];
        if(key==='pageUp'||key==='pageDown'){
          const current=lists.includes(focus)?focus:(page.section||'threads');
          const next=lists.indexOf(current)+(key==='pageUp'?-1:1);
          selectTab({type:'select',tab:lists[(next+lists.length)%lists.length]});
          return;
        }
        if(key==='left')setFocus(null);
        if(key==='up'||key==='down'){
          const next=targets.indexOf(focus)+(key==='up'?-1:1);
          setFocus(targets[next]??null);
        }
        return;
      }
      if(panel){
        if(panel.pad){padKey(panel,key,next=>next?.review?input(next.text):show(next));return;}
        if(key==='cancel'&&panel.comment){show(panel.parent);return;}
        if(key==='cancel' && panel.text){show({review:true,title:panel.draft?'New thread':'New message',draft:panel.draft,text:panel.text});return;}
        if(key==='left'||key==='cancel'){show(panel.parent??null);return;}
        if(panel.output&&key==='right'){
          show(choices('Terminal',panel.target?['Refresh','Enter command']:['Refresh'],{consoleMenu:true,parent:panel}));return;
        }
        if(panel.consoleMenu&&key==='right'){
          if(!panel.index)terminal(panel.parent.parent);
          else show({editing:true,title:'Command',command:panel.parent.target,parent:panel});
          return;
        }
        if(panel.command&&panel.review&&key==='right'){
          show(choices('Run command?',['Cancel','Run'],{execute:panel.command,text:panel.text,parent:panel.parent}));return;
        }
        if(panel.execute&&key==='right'){
          if(!panel.index){show(panel.parent);return;}
          show(null);
          rpc('terminal.write',{...panel.execute,data:panel.text+'\r'});
          terminal(panel.parent.parent.parent);return;
        }
        if(panel.preview){
          if(key==='right'){
            if(panel.part+1<panel.preview.parts.length)show({...panel,part:panel.part+1});
            else show(panel.parent);
          }
          return;
        }
        if(panel.entries&&key==='right'&&globalThis.workspaceAccess){
          const {path,kind}=panel.entries[panel.index];
          if(kind==='directory')browse(panel,path);
          else {
            const file=rpc('projects.readFile',{cwd:page.cwd,relativePath:path});
            previewText(path.split('/').pop(),file.byteLength+' bytes'+(file.truncated?' / partial':''),file.contents,/\.md(x|own)?$/i.test(path));
          }
          return;
        }
        if(panel.files&&key==='right'){
          const file=panel.files[panel.index];
          show({title:short(clean(file.name)||'Attachment',26),preview:previewAttachment(file),part:0,parent:panel});
          return;
        }
        if(panel.detail){
          if(key==='right'){
            const d=panel.detail;
            const actions=[];
            if(!panel.pull&&d.writable&&d.capabilities.comment&&d.viewerPermissions.comment)
              actions.push(...(d.commentAudiences?['Internal note','Public reply']:['Add comment']));
            if(panel.pull&&!panel.patch){
              if(d.capabilities?.comment&&d.viewerPermissions?.comment)actions.push('Add comment');
              actions.push('Discussion','View diff');
              if(d.headSha&&d.state==='open'){
                for(const verdict of d.viewerPermissions?.verdicts||[])
                  if(d.capabilities?.review?.verdicts?.includes(verdict)){
                    if(verdict==='approve')actions.push('Approve review');
                    if(verdict==='request-changes')actions.push('Request changes');
                  }
              }
            }
            if(panel.cursor)actions.push('More changes');
            if(panel.part+1<parts(d).length)actions.push('Next part');
            if(panel.part)actions.push('Previous part');
            if(d.commentsCursor)actions.push('Older comments');
            if(!panel.pull&&d.writable&&d.viewerPermissions.setState&&d.states?.some(s=>s.name!==d.state.name))actions.push('Change state');
            actions.push('Refresh');
            show(choices(panel.title,actions,{parent:panel,detailActions:true}));
          }
          return;
        }
        if(panel.readOnly&&key==='right'){show(panel.parent);return;}
        if(panel.states&&key==='right'){
          const state=panel.rows[panel.index].title;
          show(choices(panel.parent.title+' / '+state+'?',['Cancel','Change state'],{parent:panel.parent,state,confirm:true}));
          return;
        }
        if(panel.state&&key==='right'){
          if(!panel.index){show(panel.parent);return;}
          try{changeState(panel.parent.detail,panel.state);}
          catch{show(choices('State unconfirmed',['Refresh before retrying'],{readOnly:true,parent:panel.parent}));return;}
          openItem(page.rows[page.index],true);
          return;
        }
        if(panel.detailActions&&key==='right'){
          const prev=panel.parent, action=panel.rows[panel.index].title;
          if(action==='Refresh')openItem(page.rows[page.index],true);
          else if(action==='Discussion')show(discussion(prev));
          else if(action==='View diff'||action==='More changes')show(changes(prev));
          else if(action==='Change state')show(choices('Change state',prev.detail.states.map(s=>s.name).filter(name=>name!==prev.detail.state.name),{states:true,parent:prev}));
          else if(action==='Older comments')show(older(prev));
          else if(action==='Next part'||action==='Previous part')show({...prev,part:prev.part+(action==='Next part'?1:-1)});
          else show({editing:true,title:action,parent:prev,comment:{item:prev.detail,ref:prev.ref,
            verdict:action==='Approve review'?'approve':action==='Request changes'?'request-changes':undefined,
            audience:action==='Internal note'?'internal':action==='Public reply'?'public':undefined}});
          return;
        }
        if(panel.section&&key==='right'){
          const choice=panel.rows[panel.index].title;
          if(panel.section==='usage')loadSection('usage',[7,30,1,90][panel.index]);
          else if(choice==='Next page')loadSection(panel.section,page.state,page.next,page.options);
          else if(choice==='Search')show({editing:true,search:true,title:'Search '+page.title,parent:panel});
          else if(['Authored','Reviewing','Assigned','Mentioned'].includes(choice))loadSection(panel.section,page.state,null,{involvement:choice.toLowerCase()});
          else loadSection(panel.section,choice.toLowerCase());
          return;
        }
        if(panel.editing){
          if(key==='failed')show({...panel,editing:false,pad:true,text:panel.text||'',index:0});
          return;
        }
        if(panel.rows&&!panel.confirm&&(key==='pageUp'||key==='pageDown')){
          show({...panel,index:pageIndex(panel.index,panel.rows.length,key)});
          return;
        }
        if(panel.newProjects&&key==='right'){
          const project=panel.newProjects[panel.index];
          const providers=draftProviders(project.id);
          if(!providers.length)throw Error('No models enabled for this project.');
          const preferred=page.rows.find(t=>t.project?.id===project.id)?.modelSelection.instanceId;
          providers.sort((a,b)=>Number(b.instanceId===preferred)-Number(a.instanceId===preferred));
          const menu=choices('New thread / Provider',providers.map(p=>clean(p.label)),{providers,project,parent:panel});
          menu.rows.forEach((r,i)=>{r.subtitle=providers[i].instanceId+' / '+providers[i].options.length+' models';});
          show(menu);
          return;
        }
        if(panel.providers&&key==='right'){
          const {options}=panel.providers[panel.index];
          show(choices('New thread / Model',options.map(m=>clean(m.label)||m.selection.model),
            {options,project:panel.project,parent:panel}));
          return;
        }
        if(panel.options&&key==='right'){
          const draft={id:'draft',project:panel.project,projectId:panel.project.id,title:'New thread',
            environment:page.environment,modelSelection:panel.options[panel.index].selection,pullRequests:[]};
          show({editing:true,title:'New thread',draft,parent:panel});
          return;
        }
        if(panel.settings&&key==='right'){
          if(panel.index===0){expand(!expanded);show(null);}
          if(panel.index===1){dispatch({type:'select',tab:'threads'});replace(chats());show(null);}
          if(panel.index===2){setAutoRefresh(!autoRefresh);show(null);}
          if(panel.index===3){setPeriod(period===7?30:7);show(null);}
          if(panel.index===4){
            const providers=rpc('server.getConfig',{}).providers;
            const menu=choices('Providers',providers.map(p=>p.displayName||p.instanceId),{parent:panel,readOnly:true});
            menu.rows.forEach((r,i)=>{
              const p=providers[i];
              r.subtitle=!p.enabled?'Disabled':!p.installed?'Not installed':(p.auth?.status||'Unknown')+' / '+p.models.length+' models';
            });
            show(menu.rows.length?menu:choices('Providers',['None configured'],{parent:panel,readOnly:true}));
          }
          if(panel.index===6)beginSave();
          if(panel.index===7)show(choices('Sign out?',['Cancel','Sign out'],{confirm:true,logout:true,parent:panel}));
          if(panel.index===5)show(choices('Connection',[page.environment,'Unencrypted LAN','View environment','Operate tasks','View diagnostics','Change source control'],{parent:panel,readOnly:true}));
          return;
        }
        if(panel.logout&&key==='right'){
          if(panel.index)signOut();else show(panel.parent);
          return;
        }
        if(panel.models&&key==='right'){
          const choice=panel.models[panel.index].selection;
          setModel(choice.model===page.modelSelection.model?null:choice);
          show(null);
          return;
        }
        if(panel.projects&&key==='right'){
          const project=panel.projects[panel.index];
          filter(project.title,t=>(t.project?.id??null)===project.id);
          return;
        }
        if(panel.filters&&key==='right'){
          if(panel.index===0)show({editing:true,search:true,title:'Search chats',parent:panel});
          if(panel.index===1)filter('Working',t=>['queued','starting','running','preparing','waiting'].includes(t.status));
          if(panel.index===2)filter('Approvals',t=>t.pending);
          if(panel.index===3)filter('Pull requests',t=>!!t.pr);
          if(panel.index===4){
            const projects=[...new Map((page.all||page.rows).map(t=>[t.project?.id,t.project||{id:null,title:'No project'}])).values()];
            if(projects.length)show(choices('Projects',projects.map(p=>p.title),{projects,parent:panel}));
          }
          if(panel.index===5){dispatch({type:'select',tab:'threads'});replace(chats());show(null);}
          return;
        }
        if(panel.comment&&panel.review){
          if(key==='right')show(choices('Post '+panel.comment.item.displayKey+'?',
            ['Cancel',panel.comment.verdict?panel.title:panel.comment.audience==='internal'?'Post internal note':panel.comment.audience==='public'?'Post public reply':'Post comment','Edit'],
            {confirm:true,comment:panel.comment,text:panel.text,parent:panel}));
          return;
        }
        if(panel.comment&&panel.confirm&&key==='right'){
          const {item,ref}=panel.comment;
          if(panel.index===0)show(panel.parent.parent);
          else if(panel.index===2)show({...panel.parent,review:false,editing:true});
          else {
            try{postComment(panel.comment,panel.text);}
            catch{show(choices('Post unconfirmed',['Refresh before retrying'],{readOnly:true,parent:panel.parent.parent}));return;}
            try{show({...loadDetail(page.section,ref||item,true),title:'Posted '+item.displayKey});}
            catch{show(choices('Comment posted',['Refresh to see it'],{readOnly:true,parent:null}));}
          }
          return;
        }
        if(panel.review){
          if(key==='right')show(choices(panel.approval?'Permission':panel.draft?'Create and send?':'Send message?',
            panel.approval?['Cancel','Decline','Allow once']:['Cancel',panel.draft?'Create and send':'Send','Edit'],
            {confirm:true,draft:panel.draft,approval:panel.approval,text:panel.text}));
          return;
        }
        if(key==='up'||key==='down'){
          show({...panel,index:(panel.index+(key==='down'?1:-1)+panel.rows.length)%panel.rows.length});
        }else if(key==='right'){
          if(panel.confirm && !panel.approval && panel.index===2){
            show({editing:true,title:'Edit message',draft:panel.draft,text:panel.text});
          }else if(panel.confirm){
            show(null);
            if(panel.index){
              if(panel.draft){create(panel);return;}
              submit(page,panel,model);
              if(!panel.approval)setModel(null);
              try{replace(conversation(page));}catch{setStale(true);}
            }
          }else if(panel.index===panel.tools){
            prepareThumbnails(activity(page.rows,!expanded).slice(-10));
            expand(!expanded);show(null);
          }
          else if(panel.tools!=null&&panel.rows[panel.index].title==='Terminal')terminal(panel);
          else if(panel.tools!=null&&panel.rows[panel.index].title==='Workspace files')browse(panel);
          else if(panel.tools!=null&&panel.rows[panel.index].title==='Thread diff'){
            const result=rpc('orchestration.getFullThreadDiff',{threadId:page.id,toTurnCount:page.checkpoint});
            const patch=[result.diff,...(result.repositories||[]).map(r=>r.name+'\n'+r.diff)].filter(Boolean).join('\n');
            previewText('Thread diff','Through turn '+result.toTurnCount,patch||'No changes');
          }
          else if(panel.attachments&&panel.rows[panel.index].title==='Attachments'){
            const files=panel.attachments;
            show(choices('Attachments',files.map(f=>short(clean(f.name)||'Attachment',60)),{files,parent:panel}));
          }
          else if(panel.tools!=null&&panel.rows[panel.index].title==='Choose model'){
            const models=readModels(page.modelSelection,page.projectId);
            if(!models.length)throw Error('No models available for this provider.');
            const checked=models.findIndex(m=>m.selection.model===editorPage.modelSelection.model);
            show(choices('Choose model',models.map(m=>clean(m.label)||m.selection.model),
              {models,checked,index:Math.max(0,checked)}));
          }
          else if(panel.index===0)show({editing:true,title:'Compose'});
          else {
            const approval=page.approvals[panel.index-1];
            if(!approval.detail||approval.detail.length>4000||approval.title.length>256||
                /[^\x20-\x7e\n]/.test(approval.title+approval.detail))
              throw Error('Review this request on the desktop.');
            show({review:true,approval,title:'Permission'});
          }
        }
        return;
      }
      if(key==='left'){
        if(error && stack.length>1) setError('');
        else if(stack.length>1) {setStack(stack.slice(0,-1));setStale(false);}
        else if(page?.section&&!error)show(choices(page.title,page.section==='usage'?
          ['Last 7 days','Last 30 days','Today','Last 90 days']:['Open','Closed','All',...(page.section==='pullRequests'?['Merged']:[]),...(page.next?['Next page']:[]),'Search','Authored',...(page.section==='pullRequests'?['Reviewing']:['Assigned','Mentioned'])],{section:page.section}));
        else if(page&&!error)show(choices('Chats',['Search','Working','Approvals','Pull requests','Projects','All chats / refresh'],{filters:true}));
        else {setStack([chats()]);setError('');}
        return;
      }
      if(!page || (error && stack.length===1)){setStack([chats()]);setError('');return;}
      if(chat){
        if(key==='up' && timeline.length-page.skip>10){
          const end=timeline.length-page.skip-10;
          prepareThumbnails(timeline.slice(Math.max(0,end-10),end));
          replace({...page,skip:page.skip+10,older:true});
        }
        else if(key==='up' && page.cursor) replace(conversation(page,page.cursor));
        else if(key==='right' && !page.older && !error && !stale){
          const items=page.canWrite?['Write a message',...page.approvals.map((a,i)=>String(i+1)+'. '+clean(a.title))]:[];
          const tools=items.length;
          items.push(expanded?'Collapse tool activity':'Show tool activity');
          if(direct&&page.checkpoint)items.push('Thread diff');
          if(direct&&globalThis.workspaceAccess&&page.cwd&&page.cwd!==page.projectId)items.push('Workspace files');
          const attachments=page.rows.flatMap(m=>m.attachments||[]).reverse();
          if(direct&&globalThis.workspaceAccess&&page.cwd&&page.cwd!==page.projectId)items.push('Terminal');
          if(attachments.length)items.push('Attachments');
          if(direct&&page.canWrite)items.push('Choose model');
          const menu=choices('Thread actions',items,{tools,attachments});
          if(direct&&page.canWrite)menu.rows[items.length-1].subtitle=editorPage.modelSelection.model;
          show(menu);
        }
        else if(key==='right'||key==='latest')replace(conversation(page));
        return;
      }
      if((key==='up'&&page.index===0)||(!page.rows.length&&key==='down')){
        setFocus(direct?'new':'settings');return;
      }
      if(!page.rows.length)return;
      if(key==='right'&&page.section==='usage'){
        const labels=breakdown(page);
        const menu=choices(page.rows[page.index].provider,labels.map(row=>row[0]),{readOnly:true});
        menu.rows.forEach((row,i)=>row.subtitle=labels[i][1]);
        show(menu.rows.length?menu:choices('Usage',['No detail'],{readOnly:true}));
        return;
      }
      if(key==='pageUp'||key==='pageDown'){
        const index=pageIndex(page.index,page.rows.length,key);
        if(index===page.index)setFocus(page.section||'threads');
        else replace({...page,index});
        return;
      }
      if(key==='up'||key==='down'){
        replace({...page,index:(page.index+(key==='down'?1:-1)+page.rows.length)%page.rows.length});
      }
    }catch(e){
      setFocus(null);show(null);
      if(direct&&!paired()){setStack([]);setError(short(clean(e.message),70));}
      else if(chat && key==='poll')setStale(true);
      else setError(short(clean(e.message),90));
    }
  };
  if(direct&&(!paired()||mode))return <PairScreen mode={mode} state={entry} error={error}/>;
  const info=error||(!page?'Right to connect':!chat&&!panel&&!page.section&&!page.rows.length?'No matching chats.':'');
  const pending=page?.canWrite && page.approvals.length;
  const status=stale?'Offline':page?.older?'History':pending?'Review '+pending:!autoRefresh?'Paused':page?.status==='running'?'Working':'Live';
  const actions=chat&&!page.older&&!stale;
  const hint=panel?.preview?'Left: files     Right: next':error?'Right: refresh':actions&&!page.canWrite&&!panel?'Read only      Right: tools':panel?.pad?'Up/Down: move   Right: pick   Left: back':panel?.detail?'Left: back    Right: actions':panel?'Left: cancel     Right: select':chat?
    'Left: back      Right: latest':
    focus?'L1/R1: switch    Right: select':'Up at top: tabs    Left: filters';
  const title=panel?.title||page?.title||'T3 Code';
  return <View style={{flex:1,backgroundColor:bg,paddingHorizontal:(chat&&!panel)||(panel?.editing&&!panel.search)?0:9,paddingVertical:6,gap:6}}>
    <View style={[row,{height:36,gap:6,paddingHorizontal:chat&&!panel?9:0}]}>
      {chat?<SymbolView name="arrow.left" size={17} tintColor={ink}/>:<Text style={{fontSize:16,fontWeight:'bold',color:ink}}>T3 Code</Text>}
      <View style={{flex:1}}>
        <Text style={{fontSize:13,color:chat?ink:gray}} numberOfLines={1}>{title}</Text>
        {chat&&!panel&&<Text style={{fontSize:10,color:gray}} numberOfLines={1}>{(page.project?.title||'No project')+' / '+page.environment}</Text>}
      </View>
      {!panel&&!chat&&<SymbolView name="magnifyingglass" size={16} tintColor={ink}/>}
      {!panel&&!chat&&<SymbolView name="line.3.horizontal.decrease" size={16} tintColor={ink}/>}
      {!panel&&chat&&<Dot color={pending?'#ffd28b':stale||page.older?gray:green}/>}
      <Text style={caption}>{panel?'':chat?status:page?.rows.length?(page.index+1)+'/'+page.rows.length:''}</Text>
    </View>
    <View style={{height:1,backgroundColor:'#202020'}}/>
    <View style={{flex:1}}>
      {info?<Text style={{color:ink,fontSize:15}}>{info}</Text>:panel?.pad?<Pad panel={panel}/>:panel?.editing&&!panel.search&&!panel.comment&&!panel.command?<Composer embedded page={editorPage} editing draft={panel.text||""} onEdit={input}/>:panel?.editing?<AppTextInput autoFocus defaultValue={panel.text} placeholder={panel.command?'Command':panel.search?panel.title:panel.comment?'Write a comment':'Ask anything'} onSubmitEditing={e=>input(e.nativeEvent.text)}/>:
        panel?.preview?<AttachmentPreview panel={panel}/>:panel?.detail?<Detail panel={panel}/>:panel?.review?<Review panel={panel} thread={panel.draft?panel.draft.project.title+' / '+panel.draft.modelSelection.instanceId+' / '+panel.draft.modelSelection.model+'\nProject root / Approval required':page.title.slice(0,256)+(model&&!panel.approval?' / '+model.model:'')}/>:panel?<Menu page={panel}/>:chat?<Chat page={page} timeline={timeline}/>:page.section?<Section page={page} focused={!focus} onSelect={openItem}/>:<Chats page={page} open={open} focused={!focus}/>}
    </View>
    {page?.home&&!panel&&!error&&<Workspace.Provider value={{state:tabs,dispatch:selectTab,focus,create:direct,
      settings}}>
      <AndroidWorkspaceNavigation onNewThread={startDraft} onSelect={()=>setFocus(null)}/>
    </Workspace.Provider>}
    {actions&&model&&!panel&&!error&&<Text style={caption}>Next message / {model.model}</Text>}
    {actions&&page.canWrite&&!panel&&!error?<Composer embedded page={editorPage} editing={false}/>:<Text style={caption}>{hint}</Text>}
  </View>;
}
