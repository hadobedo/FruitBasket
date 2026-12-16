import '../../../../sdk/react-native/intl';
import {msg,mFallback} from 'gt-i18n';
import {Text,View} from 'react-native';
export {msg,mFallback as m};
export const useMessages=()=>mFallback, useGT=()=>msg;
export function ProjectFavicon({projectTitle,size}){
  return <View style={{backgroundColor:'#10372f',borderRadius:4,width:size,height:size,justifyContent:'center'}}>
    <Text style={{fontSize:10,color:'#5edbb8',textAlign:'center'}}>{projectTitle.slice(0,2).toUpperCase()}</Text>
  </View>;
}
export function ProviderInstanceIcon({provider}){
  return <Text style={{fontSize:10,color:'#c9a08e'}}>{provider.slice(0,8)}</Text>;
}
export const ProviderIcon=ProviderInstanceIcon;
export {plural,part,select} from 'gt-i18n';
export function T({children}){return children;}
export function providerInstanceNameLabel(instance){return instance.displayName;}
export function ShimmeringWorkContent({label}){return <Text>{label}</Text>;}
export const useVisibleSecondClock=(enabled,select)=>select(Date.now());
