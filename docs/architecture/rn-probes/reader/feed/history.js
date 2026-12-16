export { historyGapSeamsByRow } from 'threadHistoryMerge';
export {
  INITIAL_THREAD_HISTORY_AUTO_LOAD_STATE,
  transitionThreadHistoryAutoLoad,
} from 'threadHistoryAutoLoad';
export function threadHasCaughtUpTo() {
  throw Error('No pending messages in the feed fixture');
}
