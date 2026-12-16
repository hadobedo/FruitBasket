// One local environment for the three routes. Explicitly resolve shared hooks.
export * from '../home/fixture';
export * from '../feed/host';
export * from '../composer/fixture';
export {useContentTopInset,useNativeWorkspaceColumnsSupported,useAndroidFloatingTabs,
  useAdaptiveWorkspaceLayout,useAtomValue,useAtomCommand} from '../home/fixture';
export {useUniwindTheme,useNavigation,useFocusEffect,useDeviceType,useOpenThreadLink,perfProbe,
  FilePreviewModal,VideoPreviewModal,useLinkedEnvironments,useModelMentions,Menu} from '../composer/fixture';
import {useAppearancePreferences as editorAppearance} from '../composer/fixture';
import {useAppearancePreferences as feedAppearance} from '../feed/host';
export function useAppearancePreferences(){return {...feedAppearance(),...editorAppearance()};}
export const useAndroidControlSizing=()=>({scale:1,fabSize:48,menuItemHeight:44,iconSize:17,buttonSize:28,smallIconSize:13});
export const useToolbarLayout=()=>({height:44,paddingTop:0});
export const useWorkspaceConnectionState=()=>({hasConnections:true});
export const useSoftKeyboardShowing=()=>false;
export const useSafeAreaInsets=()=>({left:0,right:0,top:0,bottom:0});
export const USAGE_MERGE_COMPATIBLE_SINCE=4;
export {issueStatus,PullRequestAvatar,PullRequestConflictBadge,PullRequestDiffStats} from './issue-support';
export const sourceControlClients={get:provider=>({changeRequest:{
  singular:provider==='gitlab'?'merge request':'pull request'
}})};
export const pullRequestListRowsAreEqual=Object.is;
export function pullRequestLabelColor(color){
  return /^#?[0-9a-f]{6}$/i.test(color)?'#'+color.slice(-6):null;
}
