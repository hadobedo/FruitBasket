// Reduced-motion implementation. Layout changes apply at their target value.
import {useRef} from 'react';
import {View} from 'react-native';
export default {View,createAnimatedComponent:component=>component};
export const ReduceMotion={System:'system'};
const transition=()=>FadeIn;
export const FadeIn={delay:transition,duration:transition,reduceMotion:transition};
export const FadeOut=FadeIn;
export function useSharedValue(initial){
  return useRef({value:initial,set(next){this.value=next;}}).current;
}
export const withTiming=value=>value;
export const useAnimatedStyle=compute=>compute();
export const useDerivedValue=compute=>({value:compute()});
export const useReducedMotion=()=>true;
