import {View,StyleSheet} from 'react-native';
import {ThreadRowLines,ThreadRowStatus,threadRowStatusLabel} from 'apps/mobile/src/features/threads/thread-list-v2-items';
import * as appearanceApi from 'apps/mobile/src/features/threads/thread-list-v2-row-appearance';
import {resolveSidebarRowLayout,MOBILE_DEFAULT_STORED_LAYOUT,withoutSidebarRowItem} from '@t3tools/client-runtime/thread-row-layout';
import {shouldFadeThreadRow} from 'apps/mobile/src/features/threads/thread-row-emphasis';

import {dark as theme} from 'mobile-theme.css';
const getThreadListV2RowAppearance=appearanceApi.getThreadListV2RowAppearance??appearanceApi.getThreadListRowAppearance;
const THREAD_LIST_V2_ROW_CONTENT_CLASS_NAME=appearanceApi.THREAD_LIST_V2_ROW_CONTENT_CLASS_NAME??appearanceApi.THREAD_LIST_ROW_CONTENT_CLASS_NAME;
const colors=Object.fromEntries(Object.entries(theme).map(([key,value])=>[key.slice(8),value]));
StyleSheet.setTheme({...colors,separator:colors.border},{'font-t3-bold':{fontWeight:'bold'}});
const layout=withoutSidebarRowItem(resolveSidebarRowLayout({},MOBILE_DEFAULT_STORED_LAYOUT),'terminals');
const metrics={projectIconSize:17,machineIconSize:11,titleLineHeight:16,metadataLineHeight:13};
function age(time){
  if(!time)return '';
  const minutes=Math.max(0,Math.floor((Date.now()-Date.parse(time))/60000));
  return minutes<1?'<1m':minutes<60?minutes+'m':minutes<1440?Math.floor(minutes/60)+'h':Math.floor(minutes/1440)+'d';
}
export function ChatRow({thread:t,selected}){
  const appearance=getThreadListV2RowAppearance(theme,false,selected);
  const status=t.pending?'approval':t.status==='running'?'working':t.status;
  const label=threadRowStatusLabel(status,{goalActive:false,unread:false});
  const dim=shouldFadeThreadRow({status,selected});
  const content={metrics,title:t.title,project:t.project,timeLabel:age(t.time),
    environmentLabel:t.environment,environmentMachine:'desktop',
    titleClassName:dim?'text-foreground-muted':'text-foreground',
    agents:t.provider?{instance:{driverKind:t.provider}}:null,
    pr:t.pr?{state:null,label:'#'+t.pr.number,textClassName:'text-foreground-muted'}:null,
    tone:{text:appearance.mutedForegroundClassName,time:appearance.tertiaryForegroundClassName,icon:appearance.mutedIconTintClassName}};
  return <View className={THREAD_LIST_V2_ROW_CONTENT_CLASS_NAME} style={appearance.cardStyle}>
    <ThreadRowLines layout={layout} content={content} status={label?
      <ThreadRowStatus selected={selected} value={{kind:'run',label,timerStartedAt:null}}/>:null}/>
  </View>;
}
