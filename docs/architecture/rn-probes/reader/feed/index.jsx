import React from 'react';
import { View, StyleSheet } from 'react-native';
import { ThreadFeed } from 'apps/mobile/src/features/threads/ThreadFeed';
import { dark } from 'mobile-theme.css';

const palette = Object.fromEntries(
  Object.entries(dark).map(([key, color]) => [key.slice(8), color]),
);
StyleSheet.setTheme(palette, { 'font-t3-bold': { fontWeight: 'bold' } });
const feed = [
  {
    type: 'message',
    id: 'question',
    createdAt: '2026-12-01T20:12:00Z',
    message: {
      id: 'question',
      role: 'user',
      runId: 'run-1',
      streaming: false,
      text: 'Did the build pass?',
      createdAt: '2026-12-01T20:12:00Z',
      attachments: [],
    },
  },
  {
    type: 'message',
    id: 'reply',
    createdAt: '2026-12-01T20:12:10Z',
    message: {
      id: 'reply',
      role: 'assistant',
      runId: 'run-1',
      streaming: false,
      updatedAt: '2026-12-01T20:12:12Z',
      text: 'The build passed on the desktop.',
      createdAt: '2026-12-01T20:12:10Z',
      attachments: [],
    },
  },
];
export default function FeedFixture({ embedded = false, messages, page }) {
  const [rows, setRows] = React.useState(feed);
  if (!embedded)
    onButton = (key) => {
      if (key === 'down')
        setRows([
          feed[0],
          {
            ...feed[1],
            message: { ...feed[1].message, streaming: true, text: 'The build passed' },
          },
        ]);
      if (key === 'up') setRows(feed);
    };
  const listRef = React.useRef(null);
  return (
    <View style={{ flex: 1, backgroundColor: palette.screen }}>
      <ThreadFeed
        environmentId={page?.environment ?? "studio"}
        threadId={page?.id ?? "build"}
        detailRef={null}
        threadTitle={page?.title ?? "Build results"}
        feed={messages ?? rows}
        latestRun={null}
        activeWorkStartedAt={null}
        contentPresentation={{ kind: 'ready' }}
        queuedMessages={[]}
        dispatchingMessageId={null}
        onEditPendingMessage={null}
        listRef={listRef}
        freeze={{ value: false, get: () => false }}
        anchorMessageId={null}
        contentInsetEndAdjustment={{ value: 0, get: () => 0 }}
        keyboardOffset={0}
      />
    </View>
  );
}
