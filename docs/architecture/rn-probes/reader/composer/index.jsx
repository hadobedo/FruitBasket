import {View,StyleSheet} from 'react-native';
import {useState} from 'react';
import {ThreadComposer} from 'apps/mobile/src/features/threads/ThreadComposer';
import {dark} from 'mobile-theme.css';
import {Draft,unsupported} from './fixture';

StyleSheet.setTheme({...Object.fromEntries(Object.entries(dark).map(([key,value])=>[key.slice(8),value])), 'foreground/12':'#343434'},{});
const thread={id:'fixture',title:'Composer',projectId:'sandbox',pullRequests:[],
  modelSelection:{instanceId:'codex',model:'gpt-6'}};

export default function App({embedded=false,page,editing=true,draft,onEdit}){
  const [text,setText]=useState('');
  return <View style={{flex:embedded?undefined:1,justifyContent:'flex-end',backgroundColor:dark['--color-screen']}}>
    <Draft.Provider value={{text:draft ?? text,attachments:[],editing}}>
      <ThreadComposer environmentId={page?.environment ?? "local"} environmentLabel={page?.environment ?? "Fixture"} selectedThread={page ?? thread}
        canOperateThread placeholder="Ask anything" connectionState="connected"
        hasCompactableConversation={false} serverConfig={null} queueCount={0}
        activeThreadBusy={false} redirectsApproval={false} canStopThread={false}
        projectCwd={null} followUpBehavior="queue" canSteerActiveTurn={false}
        hidden={false} onChangeDraftMessage={onEdit ?? setText} onPickDraftMedia={unsupported}
        onPickDraftFiles={unsupported} onNativePasteImages={unsupported} onNativePasteText={unsupported}
        onRemoveDraftImage={unsupported} onStopThread={unsupported} onResumeQueue={null}
        onSendMessage={unsupported} onShowUsageLimits={unsupported} canSwitchProvider={false}/>
    </Draft.Provider>
  </View>;
}
