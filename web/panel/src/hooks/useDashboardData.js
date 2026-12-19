import { useCallback, useEffect, useState } from 'react';
import { CONFIG } from '../Config.jsx';
import { getJson } from '../lib/api.js';

export function useDashboardData() {
  const [summary, setSummary] = useState(null);
  const [nodes, setNodes] = useState([]);
  const [autorun, setAutorun] = useState([]);
  const [extensions, setExtensions] = useState([]);
  const [loading, setLoading] = useState(true);
  const [refreshing, setRefreshing] = useState(false);
  const [error, setError] = useState('');
  const [lastUpdated, setLastUpdated] = useState(null);

  const refresh = useCallback(async ({ quiet = false, signal } = {}) => {
    if (quiet) setRefreshing(true);
    else setLoading(true);
    try {
      const [nextSummary, nextNodes, nextAutorun, nextExtensions] = await Promise.all([
        getJson(CONFIG.apiRoutes.summary, signal),
        getJson(CONFIG.apiRoutes.nodes, signal),
        getJson(CONFIG.apiRoutes.autorunHealth, signal),
        getJson(CONFIG.apiRoutes.extensions, signal),
      ]);
      setSummary(nextSummary);
      setNodes(nextNodes);
      setAutorun(nextAutorun);
      setExtensions(nextExtensions);
      setError('');
      setLastUpdated(new Date());
    } catch (cause) {
      if (cause.name !== 'AbortError') setError(cause.message || 'Could not reach the API');
    } finally {
      setLoading(false);
      setRefreshing(false);
    }
  }, []);

  useEffect(() => {
    const controller = new AbortController();
    refresh({ signal: controller.signal });
    const timer = window.setInterval(() => refresh({ quiet: true }), CONFIG.refreshIntervalMs);
    return () => {
      controller.abort();
      window.clearInterval(timer);
    };
  }, [refresh]);

  const loadNode = useCallback((alias) => getJson(`${CONFIG.apiRoutes.nodes}/${encodeURIComponent(alias)}`), []);

  return { summary, nodes, autorun, extensions, loading, refreshing, error, lastUpdated, refresh, loadNode };
}
