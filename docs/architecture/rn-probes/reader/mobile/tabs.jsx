import React from 'react';
import {View,Text,Pressable} from 'react-native';
import {registerNativeView} from 'expo';
import {SymbolView} from 'apps/mobile/src/components/ui/AppSymbol';
import {NAVIGATION_TAB_ORDER} from 'apps/mobile/src/features/layout/workspace/navigation-tab-order';
import {dark} from 'mobile-theme.css';

export const Workspace = React.createContext(null);
export const useWorkspaceTabs=()=>React.useContext(Workspace);
export const useNavigationTabOrder=()=>NAVIGATION_TAB_ORDER;
export const useHiddenNavigationTabs=()=>useWorkspaceTabs().create?[]:['issues','usage'];
export const useAndroidWorkspaceRoot=()=>null;
export const rootNavigationRef={getRootState:()=>({routes:[{name:'Home'}]})};
export const flattenThemeColor=(color,base)=>color||base;
export const themeColorWithAlpha=(_,alpha)=>alpha<0.1?dark['--color-grouped-card']:dark['--color-secondary'];
export const themeColorWithContrast=color=>color;
export const isDarkThemeColor=()=>true;
const icons={issues:'git.issue',usage:'chart.bar.xaxis',threads:'bubble.left',pullRequests:'arrow.triangle.branch',settings:'gearshape',new:'square.and.pencil'};
const hex=(value,fallback)=>value?'#'+(value&0xffffff).toString(16).padStart(6,'0'):fallback;

function PhoneNavigation(props){
  const {focus,settings,create}=useWorkspaceTabs();
  const items=create?[...props.tabs,'new']:props.tabs;
  const active=focus??props.selectedTab;
  return <View style={{flexDirection:'row',paddingVertical:4,gap:2}}>
    {items.map(tab=>{
      const selected=tab===active;
      const color=selected?'#ffffff':hex(props.unselectedColor,'#aaaaaa');
      return <Pressable key={tab} accessibilityState={{selected:tab===focus}}
        onPress={()=>tab==='new'?props.onNewThread():tab==='settings'?settings():props.onTabSelected({nativeEvent:{tab}})}
        style={{flex:tab==='settings'?1.35:1,alignItems:'center',borderRadius:12,paddingVertical:6,gap:3,
          backgroundColor:selected&&focus?'#3369ed':selected?'#393939':'#191919'}}>
        <SymbolView name={icons[tab]} size={16} tintColor={color}/>
        <Text numberOfLines={1} style={{color,fontSize:10}}>{tab==='new'?'New':props.tabTitles[tab]}</Text>
      </Pressable>;
    })}
  </View>;
}
registerNativeView('T3WorkspaceNavigation',PhoneNavigation);
export {useWorkspaceTabControls,useWorkspaceTabsSelector} from '../home/fixture';
