import {StyleSheet} from 'react-native';

export function withUniwind(Component){
  return function Styled({className,tintColorClassName,tintColor,style,...props}){
    const tint=StyleSheet.resolveClassName(tintColorClassName).color;
    return <Component {...props} tintColor={tintColor??tint}
      style={className?[StyleSheet.resolveClassName(className),style]:style}/>;
  };
}
export const useResolveClassNames=StyleSheet.resolveClassName;
