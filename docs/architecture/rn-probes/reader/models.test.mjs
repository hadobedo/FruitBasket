// Run with node --test models.test.mjs. No network or console required.
import assert from 'node:assert/strict';
import test from 'node:test';
import {modelOptions} from './models.js';
import {readModels, snapshot, writeDirect} from './direct.js';

const current = {instanceId:'test-instance',model:'default'};
const provider = {
  driver:'codex',instanceId:current.instanceId,installed:true,enabled:true,
  models:['default','hidden','custom','small'].map(slug=>({slug,name:slug.toUpperCase(),isCustom:slug==='custom'}))
};
const config = {
  providers:[{...provider,instanceId:'other'},provider],
  settings:{
    providerModelPreferences:{
      [current.instanceId]:{hiddenModels:['hidden','custom'],modelOrder:['small']}
    },
    projectSettingsOverrides:{blocked:{providerInstances:{[current.instanceId]:{enabled:false}}}}
  }
};

test('picker follows provider, project, policy, visibility and order',()=>{
  const options=modelOptions(config,current);
  assert.deepEqual(options.map(o=>o.label),['SMALL','DEFAULT','CUSTOM']);
  assert.deepEqual(options[0].selection,{instanceId:current.instanceId,model:'small'});
  assert.deepEqual(modelOptions(config,current,'blocked'),[]);
  assert.deepEqual(modelOptions(config,{instanceId:'unknown'}),[]);
  assert.deepEqual(modelOptions({...config,managedPolicy:{limits:{providers:{allowedDrivers:[]}}}},current),[]);
  for(const disabled of [{enabled:false},{installed:false},{auth:{status:'unauthenticated'}},{availability:'unavailable'}])
    assert.deepEqual(modelOptions({providers:[{...provider,...disabled}]},current),[]);
});

test('only the selected dispatch carries the override, and errors never retry',t=>{
  const commands=[];
  t.after(()=>{delete globalThis.directT3;});
  globalThis.directT3=(path,key,body)=>{
    if(path==='/api/auth/websocket-ticket/rpc')return JSON.stringify({ticket:'fixture'});
    assert.equal(path,'ws');
    const {tag,payload}=JSON.parse(body);
    if(tag==='orchestration.dispatchCommand')commands.push(payload);
    else assert.equal(tag,'server.getConfig');
    if(commands.length===3)return 'offline';
    const value=tag==='server.getConfig'?config:{sequence:42};
    return JSON.stringify({_tag:'Exit',requestId:'1',exit:{_tag:'Success',value}});
  };
  const [{selection}]=readModels(current);
  const send={type:'send',text:'sample'};
  assert.equal(writeDirect('thread',{...send,modelSelection:selection},'a'),'{"ok":true}');
  assert.equal(writeDirect('thread',send,'b'),'{"ok":true}');
  assert.equal(writeDirect('thread',send,'c'),'offline');
  assert.equal(commands.length,3);
  assert.deepEqual(commands[0].modelSelection,selection);
  assert.equal('modelSelection' in commands[1],false);
});

test('attachment-only image rows survive projection and message deduplication',()=>{
  const image={id:'sample',name:'a.png',mimeType:'image/png',type:'file',sizeBytes:100};
  const {rows,modelSelection}=snapshot({
    thread:{modelSelection:current},
    messages:[{id:'a',attachments:[image]}],
    visibleTurnItems:[
      {item:{type:'assistant_message',messageId:'a'}},
      {item:{type:'user_message',attachments:[image]}},
    ]
  });
  assert.deepEqual(modelSelection,current);
  assert.equal(rows.length,2);
  for(const row of rows)assert.deepEqual(row.attachments,[{...image,type:'image'}]);
});

test('an ambiguous launch never retries or dispatches a second message',async t=>{
  const {launchThread}=await import('./direct.js');
  t.after(()=>{delete globalThis.directT3;});
  let requests=0;
  globalThis.directT3=(path,key,body)=>{
    if(path==='/api/auth/websocket-ticket/rpc')return JSON.stringify({ticket:'fixture'});
    requests++;
    assert.equal(JSON.parse(body).tag,'orchestration.launchThread');
    return 'offline';
  };
  const draft={project:{id:'p'},modelSelection:current};
  assert.throws(()=>launchThread(draft,'hello','abc'),/not confirmed/);
  assert.equal(requests,1);
  assert.throws(()=>launchThread(draft,'   ','abc'),/Incomplete/);
  assert.equal(requests,1);
});
