// Resolve Expo native views lazily so applications can register their platform
// components after importing a screen, before its first render.
import React from 'react';
const views = new Map();
const platform = require("react-native");
export function registerNativeView(name, component) {
  if(platform.registerNativeView)return platform.registerNativeView(name,component);
  views.set(name, component);
}
export function requireNativeView(name) {
  if(platform.requireNativeComponent)return platform.requireNativeComponent(name);
  return function NativeView(props) {
    const Component = views.get(name);
    if (!Component) throw Error('Missing native view: '+name);
    return <Component {...props}/>;
  };
}
