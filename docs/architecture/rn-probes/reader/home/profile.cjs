const path = require('node:path');

module.exports = (root) => {
  const profile = require('../mobile.cjs')(root);
  const modules = profile.modules;
  modules['@t3tools/shared/path'] = path.join(root, 'packages/shared/src/path.ts');
  modules['gt-react-native'] = path.join(__dirname, 'locale.js');
  modules['@t3tools/shared/pinOrderKey'] = path.join(root, 'packages/shared/src/pinOrderKey.ts');
  profile.packages.push('effect/Schema');
  const mobile = 'apps/mobile/src/';
  const runtime = 'packages/client-runtime/src/';
  for (const file of [
    'features/threads/useThreadListV2.ts',
    'features/threads/threadListV2.ts',
    'features/threads/threadOrder.ts',
    'lib/time.ts',
    'features/home/HomeScreen.tsx',
    'features/home/home-empty-state.ts',
    'features/home/homeThreadList.ts',
    'features/home/swipe-row-activation.ts',
    'features/home/threadArchive.ts',
    'features/threads/thread-title-regeneration-menu.ts',
    'components/ui/ScreenContent.tsx',
    'components/ui/EmptyState.tsx',
    'components/ui/RowPressable.tsx',
    'lib/layout.ts',
    'lib/scopedEntities.ts',
    'state/thread-row-permissions.ts',
  ])
    modules[mobile + file.replace(/\.tsx?$/, '')] = path.join(root, mobile, file);
  for (const [key, file] of Object.entries({
    'thread-list': 'threadList',
    'thread-inbox': 'threadInbox',
    'thread-sort': 'threadSort',
    'thread-order': 'threadOrder',
    'thread-groups': 'threadGroups',
    'project-grouping': 'projectGrouping',
    'home-project-scopes': 'homeProjectScopes',
    'thread-status': 'threadStatus',
    'thread-settled': 'threadSettled',
    workspace: 'workspace',
  }))
    modules['@t3tools/client-runtime/state/' + key] = path.join(
      root,
      runtime,
      'state',
      file + '.ts',
    );
  for (const file of [
    'state/threadList',
    'state/threadListV2',
    'state/threadSort',
    'state/threadOrder',
    'state/threadInbox',
    'state/threadGroups',
    'state/models',
    'state/threadSettled',
    'state/projectGrouping',
    'state/projects',
    'threadRowLayout',
    'environment/scoped',
  ])
    modules[runtime + file + '.ts'] = path.join(root, runtime, file + '.ts');
  return { ...profile, fixture: true, adapter: path.join(__dirname, 'fixture.jsx') };
};
