const apiBaseUrl = (import.meta.env.VITE_API_BASE || '/api').replace(/\/$/, '');
const apiOrigin = (import.meta.env.VITE_API_ORIGIN || 'http://localhost:8080').replace(/\/$/, '');

export const CONFIG = Object.freeze({
  appName: 'CNC',
  dashboardName: 'Device Management',
  apiBaseUrl,
  apiOrigin,
  extensionApiBaseUrl: apiOrigin,
  apiRoutes: Object.freeze({
    summary: '/summary',
    nodes: '/nodes',
    autorunHealth: '/autorun/health',
    extensions: '/extensions',
    createExtension: '/extensions',
  }),
  refreshIntervalMs: 30_000,
  onlineWindowSeconds: 30,
  requestHeaders: Object.freeze({ Accept: 'application/json' }),
  jsonHeaders: Object.freeze({ 'Content-Type': 'application/json' }),
  routes: Object.freeze({ login: '/login' }),
});
