const path = require('node:path');
module.exports = (root) => {
  const profile = require('../mobile.cjs')(root);
  const { modules } = profile;
  const src = 'apps/mobile/src/';
  for (const name of [
    'features/threads/ThreadFeed.tsx',
    'features/threads/CollapsibleUserMessageBody.tsx',
    'features/threads/pending-thread-feed.ts',
    'features/threads/thread-feed-scroll-position.ts',
    'features/threads/thread-feed-item-size.ts',
    'features/threads/threadFeedEndFollow.ts',
    'features/threads/userMessageIntentBadge.ts',
    'features/threads/worktree-setup-state.ts',
    'features/terminal/terminalPreferences.ts',
    'lib/layout.ts',
    'lib/appearancePreferences.ts',
    'lib/clipboardWriteObserver.ts',
    'lib/scopedEntities.ts',
    'lib/wideMarkdownBlocks.ts',
  ])
    modules[src + name.replace(/\.tsx?$/, '')] = root + '/' + src + name;
  modules['gt-react-native'] = path.join(__dirname, 'translations.js');
  for (const key of [
    'packages/client-runtime/src/turnFoldReplies.ts',
    'packages/client-runtime/src/state/subagentRuntime.ts',
    'packages/client-runtime/src/userMessage.ts',
  ])
    modules[key] = root + '/' + key;
  modules['@t3tools/client-runtime/work-log/thread-feed'] =
    root + '/packages/client-runtime/src/work-log/threadFeed.ts';
  modules['@t3tools/client-runtime/user-message'] =
    root + '/packages/client-runtime/src/userMessage.ts';
  modules['@t3tools/client-runtime/state/threads'] = path.join(__dirname, 'history.js');
  for (const name of ['threadHistoryMerge', 'threadHistoryAutoLoad'])
    modules[name] = root + '/packages/client-runtime/src/state/' + name + '.ts';
  modules['@t3tools/shared/chatList'] = root + '/packages/shared/src/chatList.ts';
  modules['@t3tools/shared/turnFoldReplies'] = root + '/packages/shared/src/turnFoldReplies.ts';
  modules['react-native-reanimated'] = path.join(__dirname, 'motion.js');
  delete modules[src + 'features/threads/thread-work-log'];
  return { ...profile, fixture: true, adapter: path.join(__dirname, 'host.jsx') };
};
