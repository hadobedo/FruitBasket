const path = require('node:path');
const {execFileSync} = require('node:child_process');
module.exports = root => {
  const revision = '6805981a7bab4fed548013aa1d05d34622e972d6';
  if (execFileSync('git',['-C',root,'rev-parse','HEAD'],{encoding:'utf8'}).trim() !== revision)
    throw Error('Expected pingdotgg/t3code at '+revision);
  const src = 'apps/mobile/src/';
  const modules = {
    'mobile-theme.css':root+'/apps/mobile/generated-uniwind-themes.css',
    '@t3tools/client-runtime/clock':root+'/packages/client-runtime/src/clock.ts',
    '@t3tools/client-runtime/state/models':root+'/packages/client-runtime/src/state/models.ts',
    '@t3tools/client-runtime/thread-row-layout':root+'/packages/client-runtime/src/threadRowLayout.ts',
    '@t3tools/shared/orchestrationTimingCopy':root+'/packages/shared/src/orchestrationTimingCopy.ts',
    'uniwind':path.resolve(__dirname,'../../../../sdk/react-native/uniwind.jsx'),
    'gt-react-native':path.join(__dirname,'platform.jsx'),
  };
  for (const file of ['features/threads/thread-list-v2-items.tsx','features/threads/thread-context-divider.tsx',
    'features/threads/thread-list-v2-row-appearance.android.ts','features/threads/thread-row-emphasis.ts',
    'features/pull-requests/pullRequestGlyphs.ts','features/pull-requests/pullRequestStatus.ts',
    'components/ui/AppSymbol.android.tsx','components/ui/AppText.tsx','components/EnvironmentMachineSymbol.tsx','lib/cn.ts','lib/typography.ts']) {
    const target = root+'/'+src+file;
    const source = require('node:fs').existsSync(target) ? target : target.replace('thread-list-v2-', 'thread-list-');
    modules[src+file.replace(/(\.android)?\.tsx?$/,'')] = source;
    if(source!==target)modules[src+file.replace('thread-list-v2-','thread-list-').replace(/(\.android)?\.tsx?$/,'')]=source;
  }
  for (const name of ['features/threads/use-visible-second-clock','features/threads/thread-work-log','components/ProjectFavicon','components/ProviderIcon','i18n/messages'])
    modules[src+name] = path.join(__dirname,'platform.jsx');
  return {root,modules,packages:['clsx','tailwind-merge','gt-i18n'],nodePaths:[path.resolve(root,'../../mobile-deps/node_modules')]};
};
