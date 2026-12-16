// Match T3 mobile's modelOptions.ts for the current provider instance.
// Only return the fields used by the picker. Never keep the whole config.
export function modelOptions(config, current, projectId) {
  const instanceId = current?.instanceId;
  const provider = config?.providers?.find(p => p.instanceId === instanceId);
  if (!provider?.installed || provider.auth?.status === 'unauthenticated' ||
      provider.availability === 'unavailable') return [];
  const settings = config.settings;
  const override = projectId == null ? undefined :
    settings?.projectSettingsOverrides?.[projectId]?.providerInstances?.[instanceId]?.enabled;
  const allowed = config.managedPolicy?.limits?.providers?.allowedDrivers;
  if (!(override ?? provider.enabled) || (allowed && !allowed.includes(provider.driver))) return [];

  const preferences = settings?.providerModelPreferences?.[instanceId];
  const hidden = new Set(preferences?.hiddenModels || []);
  const order = new Map((preferences?.modelOrder || []).map((slug, i) => [slug, i]));
  return provider.models
    .filter(m => m.isCustom || !hidden.has(m.slug))
    .sort((a, b) => (order.get(a.slug) ?? Infinity) - (order.get(b.slug) ?? Infinity))
    .map(m => ({label:m.name, selection:{instanceId, model:m.slug}}));
}
