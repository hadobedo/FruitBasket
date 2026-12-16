import {modelOptions} from './models.js';

// Only loaded as a transport when the renderer is built with DIRECT=1.
export const direct = typeof globalThis.directT3 === 'function';
let token = '';
const scope = 'orchestration:read orchestration:operate diagnostics:read source-control:write'+
  (globalThis.workspaceAccess?' filesystem:read terminal:read terminal:operate':'');
const shell = '/api/orchestration/shell?omitIdleSubagents=1&omitOlderSettled=1';
const tools = {command_execution:'Command',file_change:'Edited file',file_search:'File search',
  web_search:'Web search',dynamic_tool:'Tool',subagent:'Subagent',approval_request:'Approval'};
export function paired(){return !!token;}
function call(path,key=token,body=''){
  const raw=globalThis.directT3(path,key,body);
  if(raw==='401')forgetSession();
  if(!raw||raw[0]!=='{')throw Error(raw==='offline'?'Connection lost.':raw==='413'?'Page too large.':
    raw==='401'?'Pairing expired.':'T3 request failed ('+(/^\d+$/.test(raw)?raw:'invalid response')+').');
  try{return JSON.parse(raw);}catch{throw Error('Invalid response.');}
}
export function pair(code){
  if(!/^[A-Z2-9]{12}$/.test(code))throw Error('Expected 12 characters.');
  const grant=call('/oauth/token','','grant_type=urn:ietf:params:oauth:grant-type:token-exchange'+
    '&subject_token_type=urn:t3:params:oauth:token-type:environment-bootstrap&subject_token='+code+
    '&requested_token_type=urn:ietf:params:oauth:token-type:access_token&client_label=FruitBasket+PS5+LAN&scope='+encodeURIComponent(scope));
  if(grant.token_type!=='Bearer'||typeof grant.access_token!=='string'||!grant.access_token||
     grant.scope?.split(' ').sort().join(' ')!==scope.split(' ').sort().join(' '))
    throw Error(globalThis.workspaceAccess?'Check file and terminal permissions.':'Select View environment, Operate tasks, View diagnostics and Change source control.');
  token=grant.access_token;
}
function approvals(p,visible){
  const prompts=new Map();
  for(const item of [...visible.map(v=>v.item),...(p.turnItems||[])]){
    if(item?.type==='approval_request')prompts.set(item.requestId,item);
  }
  const results=[];
  for(const r of p.runtimeRequests||[]){
    const item=prompts.get(r.id);
    if(!item||r.status!=='pending'||r.responseCapability?.type!=='live'||item.requestKind!==r.kind||
       !['command','file-read','file-change'].includes(r.kind)||!item.prompt?.trim()||item.pushHooks)continue;
    const fields=[item.appName,item.title,item.prompt,item.reason,item.fullAccessOverride];
    if(item.options&&!['accept','decline'].every(d=>item.options.some(o=>o.decision===d)))continue;
    for(const o of item.options||[])if(['accept','decline'].includes(o.decision))fields.push(o.label,o.warning);
    const detail=Array.from(new Set(fields.filter(Boolean))).join('\n');
    if(detail.length>4000||/[^ -~\n]/.test(detail))continue;
    results.push({approvalId:JSON.stringify([r.id,r.createdAt,r.kind,detail]),requestId:r.id,title:'Approve '+r.kind+'?',detail});
  }
  return results;
}
export function snapshot(data){
  const p=data.projection||data, visible=p.visibleTurnItems||p.items;
  if(!Array.isArray(visible))throw Error('Unknown T3 conversation format.');
  const messages=new Map((p.messages||[]).map(m=>[m.id,m]));
  const rows=[];
  for(const {item:m} of visible){
    const time=m.startedAt||m.updatedAt||'';
    if(Object.prototype.hasOwnProperty.call(tools,m.type)){
      let text=tools[m.type];
      if(m.type==='command_execution'&&m.exitCode!=null)text+=' (exit '+m.exitCode+')';
      if(m.type==='file_change'&&m.additions!=null&&m.deletions!=null)text+=' +'+m.additions+' -'+m.deletions;
      if(m.deferredWork)text=m.deferredWork.itemCount+' work items';
      const title=m.toolName||m.fileName||m.title;
      if(title&&title!==text)text+=' - '+title;
      rows.push({author:'Tool',text,time,status:m.status});
    }else if(m.type==='assistant_message'||m.type==='user_message'){
      const original=messages.get(m.messageId);
      if(m.workflowScript||original?.workflowScript)continue;
      const text=m.text||original?.text||'';
      const attachments=(m.attachments??original?.attachments??[])
        .filter(a=>a.id&&(a.type==='image'||a.type==='file'))
        .map(({id,name,mimeType,sizeBytes})=>({type:/^image\//i.test(mimeType)?'image':'file',id,name,mimeType,sizeBytes}));
      if(text||m.streaming||attachments.length)
        rows.push({author:m.type==='user_message'?'You':'Assistant',text,time,streaming:m.streaming,attachments});
    }
  }
  const runs=p.runs||[];
  const checkpoint=(p.checkpoints||[]).reduce((last,c)=>
    c.status==='ready'&&c.appRunOrdinal>last?c.appRunOrdinal:last,0);
  return {rows,checkpoint,worktreePath:p.thread?.worktreePath,modelSelection:p.thread?.modelSelection,approvals:approvals(p,visible),cursor:data.historyCursor||data.nextCursor,status:runs[runs.length-1]?.status};
}
export function readDirect(id,cursor){
  if(!token)throw Error('Pair this phone first.');
  if(!id)return call(shell);
  if(id==='.'||id==='..'||id.length>512||cursor.length>4096)throw Error('Invalid thread.');
  const url='/api/orchestration/threads/'+encodeURIComponent(id)+(cursor?
    '/history?cursor='+encodeURIComponent(cursor)+'&view=conversation':'/bounded?deferWork=1&pruneOffWindowMessages=1');
  return {...snapshot(call(url)),canWrite:!cursor};
}
function request(tag,payload){
  const ticket=call('/api/auth/websocket-ticket/rpc').ticket;
  if(!ticket)throw Error('T3 did not issue a ticket.');
  const reply=call('ws',encodeURIComponent(ticket),JSON.stringify({_tag:'Request',id:'1',tag,headers:[],payload}));
  if(reply._tag!=='Exit'||reply.requestId!=='1')throw Error('Unexpected T3 response.');
  return reply.exit;
}
export function rpc(tag,payload){
  const exit=request(tag,payload);
  if(exit?._tag!=='Success')throw Error('T3 could not complete this request.');
  return exit.value;
}
export function pullDiff(ref,cursor){
  return call('/api/pull-requests/diff',token,JSON.stringify({...ref,cursor}));
}
export function readModels(current,projectId){
  return modelOptions(rpc('server.getConfig',{}),current,projectId);
}
export function writeDirect(threadId,action,requestId){
  const cmd={threadId,commandId:'fruitbasket:'+requestId,createdBy:'user',creationSource:'mobile'};
  if(action.type==='send'){
    if(action.modelSelection)cmd.modelSelection=action.modelSelection;
    Object.assign(cmd,{type:'message.dispatch',messageId:'message:'+requestId,text:action.text,attachments:[],
      deliveryIntent:'auto',dispatchMode:{type:'start_immediately'}});
  }else{
    const pending=readDirect(threadId,'').approvals.find(a=>a.approvalId===action.approvalId);
    if(!pending)return '409';
    Object.assign(cmd,{type:'runtime-request.respond',requestId:pending.requestId,decision:action.decision==='allow'?'accept':'decline'});
  }
  try{
    const exit=request('orchestration.dispatchCommand',cmd);
    if(exit?._tag==='Failure')return '409';
    if(exit?._tag==='Success'&&Number.isInteger(exit.value?.sequence)&&exit.value.sequence>=0)return '{"ok":true}';
  }catch{ /* Never resend an action after a lost acknowledgement. */ }
  return 'offline';
}

// Mobile launches the thread and first turn together. Never retry a launch
// after a lost reply: the server may already be working on the first message.
export function draftProviders(projectId){
  const config=rpc('server.getConfig',{});
  return config.providers.map(({instanceId,displayName})=>({
    instanceId,label:displayName||instanceId,options:modelOptions(config,{instanceId},projectId)
  })).filter(provider=>provider.options.length);
}
export function launchThread(draft,text,id){
  if(!id||!draft.project.id||!text.trim())throw Error('Incomplete new thread.');
  const threadId='thread:'+id;
  const title=text.trim().replace(/\s+/g,' ').slice(0,80);
  const payload={
    commandId:'fruitbasket:'+id,creationSource:'mobile',threadId,projectId:draft.project.id,
    title,generateTitle:true,modelSelection:draft.modelSelection,
    runtimeMode:'approval-required',interactionMode:'default',workspaceStrategy:{type:'root'},
    initialMessage:{messageId:'message:'+id,text,attachments:[]},
  };
  let result;
  try{result=rpc('orchestration.launchThread',payload);}catch{}
  if(result?.threadId!==threadId)throw Error('Launch not confirmed. Refresh Chats before retrying.');
  const thread=result.projection?.thread;
  return {...draft,id:threadId,title:thread?.title||title,time:thread?.updatedAt||new Date().toISOString()};
}

export function forgetSession(){
  token='';
  return !globalThis.localSession||localSession('forget')==='ok';
}
export function saveSession(pass){
  if(!token||globalThis.localSession?.('save',pass,JSON.stringify({scope,token}))!=='ok')
    throw Error('Could not save sign-in.');
}
export function restoreSession(pass){
  const raw=globalThis.localSession?.('load',pass);
  if(!raw)throw Error('Wrong code or unreadable sign-in.');
  const saved=JSON.parse(raw);
  if(saved.scope!==scope||!saved.token)throw Error('Permissions changed. Pair again.');
  token=saved.token;
}
