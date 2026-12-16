const path = require('node:path');
module.exports = root => {
  const home = require('../home/profile.cjs')(root);
  const feed = require('../feed/profile.cjs')(root);
  const composer = require('../composer/profile.cjs')(root);
  const modules = {...home.modules,...composer.modules,...feed.modules};
  for(const file of ["usageMerge","usageFormat"])
    modules["packages/shared/src/"+file]=root+"/packages/shared/src/"+file+".ts";
  for(const file of ["features/issues/IssueListRow","components/RelativeTime"])
    modules["apps/mobile/src/"+file]=root+"/apps/mobile/src/"+file+".tsx";
  for(const file of ["features/pull-requests/PullRequestListRow.tsx","features/pull-requests/pullRequestStatus.ts",
    "features/pull-requests/pullRequestList.ts","features/pull-requests/pullRequestGlyphs.ts","lib/changeRequestTerm.ts"])
    modules["apps/mobile/src/"+file.replace(/\.tsx?$/,"")]=root+"/apps/mobile/src/"+file;
  const workspace='apps/mobile/src/features/layout/workspace/';
  for(const file of ['AndroidWorkspaceNavigation.android.tsx','navigation-tab-order.ts',
    'workspace-tabs-state.ts','floating-workspace-tabs.ts','android-workspace-navigation-colors.ts'])
    modules[workspace+file.replace(/\.tsx?$/,'')]=root+'/'+workspace+file;
  modules.expo=path.resolve(__dirname,'../../../../../sdk/react-native/native-views.jsx');
  modules[workspace+'WorkspaceTabsContext']=path.join(__dirname,'tabs.jsx');
  modules[workspace+'navigation-tabs']=modules[workspace+'WorkspaceTabsContext'];
  modules[workspace+'AndroidWorkspaceTabsProvider']=modules[workspace+'WorkspaceTabsContext'];
  modules['apps/mobile/src/lib/rootNavigation']=modules[workspace+'WorkspaceTabsContext'];
  modules['apps/mobile/src/lib/mobileTheme']=modules[workspace+'WorkspaceTabsContext'];
  const ui='apps/mobile/src/components/ui/';
  modules[ui+'MenuPopup']=root+'/'+ui+'MenuPopup.android.tsx';
  modules[ui+'AppSymbol.android']=modules[ui+'AppSymbol'];
  const compose=path.resolve(__dirname,'../../../../../sdk/react-native/compose.jsx');
  modules['@expo/ui/jetpack-compose']=compose;
  modules['@expo/ui/jetpack-compose/modifiers']=compose;
  modules['react-native-reanimated'] = path.join(__dirname,'motion.js');
  modules['apps/mobile/src/components/ProviderIcon'] = composer.modules['apps/mobile/src/components/ProviderIcon'];
  delete modules['apps/mobile/src/features/threads/thread-work-log'];
  return {...home,modules,adapter:path.join(__dirname,'services.js')};
};
