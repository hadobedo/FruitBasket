import '../../../../../sdk/react-native/intl';
import '../rows';
import { HomeScreen } from 'apps/mobile/src/features/home/HomeScreen';
import { useState } from 'react';
import { NativePrimaryColumnContext, scopedKey } from './fixture';

const environmentId = 'desk';
const sampleProjects = [
  {
    environmentId,
    id: 'fb',
    title: 'FruitBasket',
    workspaceRoot: '/projects/FruitBasket',
    archivedAt: null,
    pinnedAt: null,
  },
];
const sampleThreads = ['SDK navigation', 'Keyboard focus', 'Live page scrolling'].map((title, index) => ({
  environmentId,
  id: String(index + 1),
  projectId: 'fb',
  title,
  archivedAt: null,
  group: null,
  latestRun: null,
  runtime: null,
  modelSelection: { instanceId: 'codex', model: 'gpt-6' },
  pendingSubagentRequest: null,
  hasPendingApprovals: index === 1,
  hasPendingUserInput: false,
  pendingGuestMessageCount: 0,
  lineage: { relationshipToParent: null },
  connectionPhase: 'connected',
  createdAt: '2026-12-13T14:00:00Z',
  updatedAt: new Date(Date.now()-9*3600000).toISOString(),
}));
const catalogState = {
  hasConnections: true,
  hasReadyEnvironment: true,
  hasLoadedShellSnapshot: true,
  connectionState: 'connected',
};
const sampleEnvironments = [{ environmentId, label: 'studio-pc', connectionState: 'connected' }];
export default function App({ onSelectThread, threads=sampleThreads, projects=sampleProjects, environments=sampleEnvironments, selectedIndex } = {}) {
  const [selection, setSelection] = useState(new Set());
  const [index, setIndex] = useState(0);
  if (selectedIndex == null) onButton = (key) => {
    if (key === 'up' || key === 'down')
      setIndex((i) => (i + (key === 'up' ? -1 : 1) + threads.length) % threads.length);
  };
  return (
    <NativePrimaryColumnContext.Provider value={{ selectedThreadKey: selectedIndex===-1?null:scopedKey(threads[selectedIndex ?? index]) }}>
      <HomeScreen
        visible
        projects={projects}
        threads={threads}
        pendingTasks={[]}
        environments={environments}
        catalogState={catalogState}
        selection={selection}
        onSelectionChange={setSelection}
        bulkActions={{}}
        selectedEnvironmentId={null}
        selectedProjectKey={null}
        projectGroupingMode="none"
        projectSortOrder="updated_at"
        searchQuery=""
        onSelectThread={
          onSelectThread ??
          ((thread) => {
            globalThis.homeSelectedThread = thread.id;
          })
        }
      />
    </NativePrimaryColumnContext.Provider>
  );
}
