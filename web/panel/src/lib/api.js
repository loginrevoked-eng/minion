import { CONFIG } from '../Config.jsx';

export async function getJson(path, signal) {
  const response = await fetch(`${CONFIG.apiBaseUrl}${path}`, {
    headers: CONFIG.requestHeaders,
    signal,
  });
  if (!response.ok) {
    const detail = await response.text();
    throw new Error(detail || `Request failed (${response.status})`);
  }
  return response.json();
}

export function formatDate(value) {
  if (!value) return 'No check-in';
  const date = new Date(value);
  if (Number.isNaN(date.getTime())) return 'Unknown';
  return new Intl.DateTimeFormat(undefined, { dateStyle: 'medium', timeStyle: 'short' }).format(date);
}

export function timeAgo(value) {
  if (!value) return 'Never seen';
  const seconds = Math.max(0, Math.floor((Date.now() - new Date(value).getTime()) / 1000));
  if (seconds < 60) return `${seconds}s ago`;
  if (seconds < 3600) return `${Math.floor(seconds / 60)}m ago`;
  if (seconds < 86400) return `${Math.floor(seconds / 3600)}h ago`;
  return `${Math.floor(seconds / 86400)}d ago`;
}

export function statusTone(status) {
  if (status === 'active') return 'green';
  if (status === 'registered') return 'blue';
  return 'gray';
}
