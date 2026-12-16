// Plain text platform adapter for the phone and desktop fixtures.
import {SymbolView} from "apps/mobile/src/components/ui/AppSymbol";
import React from 'react';
import { View, FlatList } from 'react-native';
import { dark } from 'mobile-theme.css';
import Markdown from '../../../../../sdk/react-native/markdown';

const none = () => null;
const unsupported = () => {
  throw Error('This fixture mounts read-only plain messages');
};
export const readAloudController = { getSnapshot: () => ({ id: null }) };
export const useFocusEffect = React.useEffect,
  useIsFocused = () => true,
  useNavigation = () => ({ navigate: unsupported });
export const useWorkflowOpening = none,
  useThreadGuestShare = none,
  useDeviceType = () => 'phone';
export const useNativeWorkspaceColumnsSupported = () => false;
export const useOpenPullRequest = () => unsupported,
  useOpenLocalPreview = () => unsupported,
  useOpenThreadLink = () => unsupported;
export const useEnvironmentPreviewTunnelOff = () => true;
export const useAppearancePreferences = () => ({
  themeAppearance: 'dark',
  appearance: { baseFontSize: 14 },
  fontFamilies: { regular: 'sans', bold: 'sans' },
  monoFontFamily: 'mono',
});
export const useWorkspaceSettledContentWidth = none,
  useReduceMotionEnabled = () => true;
export const useDeadlinePassed = (time) => time != null && time < Date.now();
export const useFileChipShare = () => unsupported,
  useBarInset = () => 0,
  useContentTopInset = () => 0;
export const useUniwindTheme = () => dark,
  useAndroidControlSizing = () => ({ buttonSize: 28, smallIconSize: 13 });
export const useMarkdownImageSource = () => unsupported,
  useReviewCommentColors = () => ({});
export const flattenThemeColor = (color) => color,
  themeColorWithContrast = (color) => color;
export const useMessageTimeFormatter = () => (timestamp) => timestamp.startsWith('1970-01-01') ? '' : timestamp.slice(11, 16);
export const useFormattingLocale = () => 'en';
export const perfProbe = null;
export const ThreadMediaRetainContext = React.createContext(null),
  ThreadMediaVisibleContext = React.createContext(false);
export const MarkdownImageAvailableWidthContext = React.createContext(0);
export const useViewabilityAmount = none;
export const PresentationSource = View;
export function KeyboardAwareLegendList({ ref, onReady, dataKey, ...props }) {
  React.useImperativeHandle(
    ref,
    () => ({
      getState: () => ({
        dataKey,
        isAtEnd: true,
        isFollowingEnd: true,
        distanceFromEnd: 0,
        listen: () => none,
      }),
    }),
    [dataKey],
  );
  React.useLayoutEffect(() => {
    onReady();
  }, [dataKey]);
  return <FlatList {...props} scrollEnabled initialNumToRender={Math.max(1,props.data.length)} />;
}
export const FilePreviewModal = ({ source }) => (source ? unsupported() : null),
  VideoPreviewModal = FilePreviewModal;
export const FilePreviewGallery = ({ children }) => children,
  useFilePreviewGallery = () => unsupported;
export * from "../media";
export const composerImageGallery = (items) => (items.length ? unsupported() : []);
export const useLiveThreadLinkLabels = (text) => text,
  useLinkedEnvironments = () => [],
  useModelMentions = () => [],
  useThreadChipIcons = () => new Map();
export const hasThreadLinks = () => false;
export const splitMarkdownDetails = (markdown) => [{ kind: 'markdown', markdown, sourceOffset: 0 }];
export const splitCodexArtifactTemplateMarkdown = splitMarkdownDetails;
export const withReferenceDefinitions = (markdown) => markdown,
  renderCodexInlineDirectivesAsMarkdown = (markdown) => markdown;
export function SelectableMarkdownText({ markdown }) {
  return <Markdown text={markdown} hideDestination={url=>/^t3-context:\/\/v1\/[a-z][a-z0-9-]{0,39}\/[a-z0-9_-]{1,128}$/i.test(url)} />;
}
export const ReadAloudMarkdownText = SelectableMarkdownText;
export const isCompactionCommandMessage = (m) =>
  m.role === 'user' && m.text.trim().toLowerCase() === '/compact' && !m.attachments?.length;
export const idleCompactionOf = (m) =>
  isCompactionCommandMessage(m) ? m.idleCompaction : undefined;
export const isThreadMoveMessage = (m) => (!!m.linkedSender ? unsupported() : false);
export const collectComposerContextReferences = (text) =>
  [];
export const replaceComposerContextReferences = (text) =>
  text;
export const registerReadAloudFeed = () => none;
export const useThreadSelection = () => ({ selectedThread: null });
export const Menu = ({ children }) => children;
export const CopyTextButton = none;
export const parseReviewCommentMessageSegments = (text) =>
  [{ kind: 'text', id: 'plain', text }];
export const isAttachmentOnlyBootstrapPrompt = () => false;
export const sanitizeLinkedPrompt = (text) => ({ text });
export const PROMPT_LINK_MAX_PROMPT_LENGTH = 8000;
export const ReadAloudButton = none;

// Controller disclosure state is static between frames.
export function ThreadDisclosureChevron({expanded,collapsedDirection,size,tintColor}){
  return <SymbolView name={expanded?'chevron.down':'chevron.'+collapsedDirection} size={size} tintColor={tintColor}/>;
}
