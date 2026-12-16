const path = require('node:path');
module.exports = root => {
  const base = require('../mobile.cjs')(root);
  const {modules} = base;
  const src = 'apps/mobile/src/';
  for(const name of [
    'features/threads/ThreadComposer.tsx', 'features/threads/ComposerAttachmentButton.tsx',
    'features/threads/composerSendPresentation.ts', 'features/threads/compactEditorInsets.ts',
    'features/threads/useSubmitAfterNativeImages.ts', 'features/threads/use-thread-settings-sheet-presentation.ts',
    'features/voice-input/voiceInputPresentation.ts', 'features/terminal/terminalPreferences.ts',
    'components/ComposerSurface.tsx', 'components/ComposerEditor.tsx', 'components/ComposerToolbar.tsx',
    'components/ComposerModelControl.tsx', 'components/ui/useAndroidControlSizing.ts',
    'components/ui/GlassSurface.tsx', 'components/ui/GlassBackdrop.tsx', 'lib/designTokens.ts',
    'lib/appearancePreferences.ts', 'lib/androidControlSizing.ts', 'lib/scopedEntities.ts', 'lib/providerOptions.ts'
  ]) modules[src+name.replace(/\.tsx?$/,'')]=path.join(root,src,name);
  const client=root+'/packages/client-runtime/src/';
  modules['@t3tools/client-runtime/state/composer-dispatch']=client+'state/composerDispatch.ts';
  modules['@t3tools/client-runtime/model-traits']=client+'modelTraits.ts';
  modules['packages/client-runtime/src/state/threadExecution.ts']=client+'state/threadExecution.ts';
  const fixture=path.join(__dirname,'fixture.jsx');
  modules[src+"components/ProviderIcon"]=fixture;
  modules['react-native-reanimated']=path.join(__dirname,'motion.js');
  return {...base,fixture:true,adapter:fixture};
};
