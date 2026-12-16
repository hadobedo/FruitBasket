// Small Compose surface for Android popup menus rendered by Fabric.
import React, {createContext, useContext} from 'react';
import {Pressable, Text as NativeText, View} from 'react-native';

export const MenuFocus = createContext(false);
export const width = width => ({width});
export const size = (width,height=width) => ({width,height});
export const defaultMinSize = ({minHeight,minWidth}) => ({minHeight,minWidth});
export const padding = (paddingLeft,paddingTop,paddingRight,paddingBottom) =>
  ({paddingLeft,paddingTop,paddingRight,paddingBottom});
export function RNHostView({children,modifiers,style}) {
  return <View style={[modifiers,style]}>{children}</View>;
}
export const Column = RNHostView;
export function Text({children,style,color,maxLines,modifiers}) {
  return <NativeText numberOfLines={maxLines} style={[modifiers,style,{color}]}>{children}</NativeText>;
}
export function DropdownMenuItem({onClick,enabled=true,modifiers,children}) {
  const selected = useContext(MenuFocus);
  return <Pressable accessibilityState={{selected}} disabled={!enabled} onPress={onClick}
    style={[modifiers,{flexDirection:'row',alignItems:'center',gap:9,paddingHorizontal:10,
      paddingVertical:6,borderRadius:10,backgroundColor:selected?'#333436':'#191a1b'}]}>
    {children}
  </Pressable>;
}
DropdownMenuItem.Text = ({children}) => <View style={{flex:1}}>{children}</View>;
DropdownMenuItem.LeadingIcon = DropdownMenuItem.TrailingIcon = React.Fragment;
export const Box = RNHostView;
export function DropdownMenu({expanded,color,children}) {
  return expanded?<View style={{backgroundColor:color}}>{children}</View>:null;
}
DropdownMenu.Trigger = () => null;
DropdownMenu.Items = React.Fragment;
