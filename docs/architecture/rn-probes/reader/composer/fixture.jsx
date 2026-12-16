// Local plain-text draft with no linked environments or optional peripherals.
import {createContext,useContext,useEffect} from 'react';
import {Text,TextInput} from 'react-native';
import {dark} from 'mobile-theme.css';
export const Draft=createContext(null);
export const useComposerDraft=()=>useContext(Draft);
export const useComposerDraftResetGeneration=()=>()=>0;
export const createComposerDraftContextHistory=()=>({dispose(){},restore:(_,draft)=>draft});
export const composerContextImportsAtom={},composerAttachmentUploadsAtom={},rawAudioChoiceAtom=false;
export const useAtomValue=value=>value;
export const AsyncResult={isSuccess:x=>x?._tag==='Success'};
export const mobilePreferencesAtom={_tag:'Initial'};
export const serverEnvironment={};
export const saveMobilePreferences=undefined;
export const unsupported=()=>{throw Error('Outside plain-text composer fixture');};
export const useAtomCommand=()=>unsupported;
export const composerAttachmentUploadBlockReason=()=>null;
export const composerAttachmentsStillUploading=()=>false;
export const composerStripAttachments=items=>items;
export const useEnvironmentScopeDenied=()=>false;
export const useLinkedEnvironments=()=>[];
export const useProjects=()=>[];
export const useVisibleThreadShells=()=>[];
export const useMentionableEnvironments=()=>[];
export const offersLinkedEnvironments=()=>false;
export const scopeProjectRef=(environmentId,projectId)=>({environmentId,projectId});
export const useProject=()=>null;
export const useModelMentions=()=>[];
export const useOpenThreadLink=()=>unsupported;
export const useComposerCommandMenu=()=>({skills:[],trigger:null,items:[]});
export const useVoiceInputController=()=>({state:{phase:'idle'},isAvailable:false,blocksSubmission:false});
export const hasEnvironmentVoiceCapture=false;
export const useComposerCamera=()=>({camera:null,takePhoto:unsupported});
export const perfProbe=null;
export const useAdaptiveWorkspaceLayout=()=>({layout:{usesSplitView:false}});
export const useDeviceType=()=>'phone';
export const useAndroidFloatingTabs=()=>false;
export const useSidebarWorkspaceTabs=()=>null;
export const InspectorSheetContext=createContext(null);
const navigation={addListener:()=>()=>{},isFocused:()=>true};
export const useNavigation=()=>navigation;
export const useFocusEffect=effect=>useEffect(effect,[effect]);
const themeVariables={...dark,'--color-composer-surface':dark['--color-grouped-card'],'--color-composer-panel':dark['--color-screen']};
export const useAppearancePreferences=()=>({themeAppearance:'dark',themeVariables,appearance:{baseFontSize:16}});
export const useUniwindTheme=()=>themeVariables;
export const themeColorWithAlpha=(color,alpha)=>alpha===1?color:unsupported();
export const useComposerTextRole=()=>({fontSize:13,lineHeight:18});
export const serverConfigForCwd=config=>config;
export const isModelSelectionUnavailable=()=>false;
export const buildModelOptions=(_,selection)=>[{selection,label:selection.model,providerDriver:'codex'}];
export const parseSideChatCommand=text=>text.startsWith('/')?unsupported():null;
export const isClearComposerCommand=unsupported;
export const Menu=({children})=>children;
export const ComposerDictationButton=({isAvailable})=>isAvailable?unsupported():null;
export const VideoPreviewModal=({source})=>source?unsupported():null;
export const FilePreviewModal=VideoPreviewModal;
export function ComposerEditor({value,placeholder,textStyle,onChangeText,readOnly,style}){
  const {editing}=useContext(Draft);
  return <TextInput autoFocus={!readOnly && editing} value={value} placeholder={placeholder} onChangeText={onChangeText} readOnly={readOnly}
    style={[style,textStyle,{paddingVertical:9,color:value?textStyle.color:dark['--color-foreground-muted']}]}/>;
}
// Plain text has no extra context or attachments to restore on edits.
export const getComposerDraftSnapshot=()=>({context:[],attachments:[]});
export const setComposerDraftContext=(_,context)=>{if(context.length) unsupported();};
export const appendComposerDraftAttachments=(_,items)=>{if(items.length) unsupported();};
export {ProviderInstanceIcon,providerInstanceNameLabel} from '../platform';
export function ProviderIcon({provider,size}){
  return <Text style={{fontSize:12,lineHeight:size,color:'#ececec'}}>{provider[0].toUpperCase()}</Text>;
}
