import { useState } from 'react';
import { CONFIG } from '../Config.jsx';

const INVALID_PLUGIN_CHARS = /[/\\.]/;

export default function EnqueueExtension({
  apiBaseUrl = CONFIG.extensionApiBaseUrl,
  onEnqueued,
  onClose,
}) {
  const [pluginName, setPluginName] = useState('');
  const [pluginUrl, setPluginUrl] = useState('');
  const [renew, setRenew] = useState(false);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState(null);
  const [createdItem, setCreatedItem] = useState(null);

  const validate = () => {
    const trimmedName = pluginName.trim();
    const trimmedUrl = pluginUrl.trim();

    if (!trimmedName) {
      return 'Plugin name is required.';
    }
    if (INVALID_PLUGIN_CHARS.test(trimmedName)) {
      return "Plugin name must be a plain identifier without '/', '\\', or '.'";
    }
    if (!trimmedUrl) {
      return 'Plugin URL is required.';
    }
    return null;
  };

  const handleSubmit = async (e) => {
    e.preventDefault();
    setError(null);
    setCreatedItem(null);

    const validationError = validate();
    if (validationError) {
      setError(validationError);
      return;
    }

    setLoading(true);
    try {
      const response = await fetch(`${apiBaseUrl.replace(/\/$/, '')}${CONFIG.apiRoutes.createExtension}`, {
        method: 'POST',
        headers: CONFIG.jsonHeaders,
        body: JSON.stringify({
          plugin_name: pluginName.trim(),
          plugin_url: pluginUrl.trim(),
          renew,
        }),
      });

      const data = await response.json().catch(() => ({}));

      if (!response.ok) {
        const detail = Array.isArray(data.detail)
          ? data.detail.map((d) => d.msg).join(', ')
          : data.detail || `Request failed (${response.status})`;
        throw new Error(detail);
      }

      setCreatedItem(data);
      setPluginName('');
      setPluginUrl('');
      setRenew(false);

      if (typeof onEnqueued === 'function') {
        onEnqueued(data);
      }
    } catch (err) {
      setError(err.message || 'Failed to enqueue extension.');
    } finally {
      setLoading(false);
    }
  };

  return (
    <div
      style={{
        backgroundColor: '#ffffff',
        color: '#182230',
        border: '1px solid #e8edf3',
        borderRadius: '13px',
        padding: '23px',
        boxShadow: '0 18px 60px #10203935',
        width: 'min(460px, 100%)',
      }}
    >
      <div
        style={{
          display: 'flex',
          alignItems: 'flex-start',
          justifyContent: 'space-between',
          paddingBottom: '16px',
          borderBottom: '1px solid #e8edf3',
          marginBottom: '18px',
        }}
      >
        <div>
          <span
            style={{
              fontSize: '10px',
              fontWeight: 700,
              letterSpacing: '1.35px',
              color: '#91a1b7',
              textTransform: 'uppercase',
            }}
          >
            GLOBAL QUEUE
          </span>
          <h2
            style={{
              font: '700 18px Manrope, sans-serif',
              margin: '5px 0 3px',
              color: '#243247',
              letterSpacing: '-.4px',
            }}
          >
            Enqueue extension
          </h2>
          <p style={{ margin: 0, fontSize: '11px', color: '#8591a2' }}>
            Queue a plugin record for connected nodes to pull.
          </p>
        </div>

        {typeof onClose === 'function' && (
          <button
            type="button"
            onClick={onClose}
            aria-label="Close"
            className="icon-button"
          >
            ×
          </button>
        )}
      </div>

      <form
        onSubmit={handleSubmit}
        style={{ display: 'flex', flexDirection: 'column', gap: '15px' }}
      >
        <div style={{ display: 'flex', flexDirection: 'column', gap: '6px' }}>
          <label
            htmlFor="plugin-name"
            style={{ fontSize: '11px', fontWeight: 600, color: '#38465a' }}
          >
            Plugin name
          </label>
          <input
            id="plugin-name"
            type="text"
            placeholder="e.g. sysinfo_collector"
            value={pluginName}
            onChange={(e) => setPluginName(e.target.value)}
            disabled={loading}
            style={{
              height: '36px',
              backgroundColor: '#ffffff',
              color: '#182230',
              border: '1px solid #dfe5ed',
              borderRadius: '7px',
              padding: '0 11px',
              fontSize: '12px',
            }}
          />
          <span style={{ fontSize: '10px', color: '#8995a5' }}>
            Plain identifier only (no slashes or file extensions).
          </span>
        </div>

        <div style={{ display: 'flex', flexDirection: 'column', gap: '6px' }}>
          <label
            htmlFor="plugin-url"
            style={{ fontSize: '11px', fontWeight: 600, color: '#38465a' }}
          >
            Plugin URL
          </label>
          <input
            id="plugin-url"
            type="url"
            placeholder="https://example.com"
            value={pluginUrl}
            onChange={(e) => setPluginUrl(e.target.value)}
            disabled={loading}
            style={{
              height: '36px',
              backgroundColor: '#ffffff',
              color: '#182230',
              border: '1px solid #dfe5ed',
              borderRadius: '7px',
              padding: '0 11px',
              fontSize: '12px',
              fontFamily: 'ui-monospace, Consolas, monospace',
            }}
          />
        </div>

        <label
          style={{
            display: 'flex',
            alignItems: 'flex-start',
            gap: '10px',
            cursor: 'pointer',
            padding: '11px 12px',
            backgroundColor: '#fbfcfe',
            border: '1px solid #e8edf3',
            borderRadius: '8px',
          }}
        >
          <input
            type="checkbox"
            checked={renew}
            onChange={(e) => setRenew(e.target.checked)}
            disabled={loading}
            style={{ marginTop: '2px', accentColor: '#3977e8' }}
          />
          <div style={{ display: 'flex', flexDirection: 'column', gap: '2px' }}>
            <span style={{ fontSize: '11px', fontWeight: 600, color: '#2c3a4e' }}>
              Renew existing plugin
            </span>
            <span style={{ fontSize: '10px', color: '#8591a2' }}>
              Force nodes to re-download and reload if already installed.
            </span>
          </div>
        </label>

        {error && (
          <div className="error-banner" style={{ marginBottom: 0 }}>
            <span>!</span>
            <div>
              <strong>Could not enqueue extension</strong>
              <small>{error}</small>
            </div>
          </div>
        )}

        {createdItem && (
          <div
            style={{
              display: 'flex',
              alignItems: 'center',
              gap: '9px',
              padding: '10px 12px',
              borderRadius: '8px',
              backgroundColor: '#e9f7f0',
              border: '1px solid #c6ebd9',
              color: '#16825f',
              fontSize: '11px',
              fontWeight: 600,
            }}
          >
            <span>✓</span>
            <span>
              Enqueued {createdItem.plugin_name} (ID #{createdItem.id})
            </span>
          </div>
        )}

        <div
          style={{
            display: 'flex',
            justifyContent: 'flex-end',
            gap: '8px',
            paddingTop: '14px',
            borderTop: '1px solid #e8edf3',
            marginTop: '2px',
          }}
        >
          {typeof onClose === 'function' && (
            <button
              type="button"
              onClick={onClose}
              disabled={loading}
              className="refresh-button"
            >
              Cancel
            </button>
          )}
          <button
            type="submit"
            disabled={loading}
            style={{
              display: 'inline-flex',
              alignItems: 'center',
              gap: '6px',
              backgroundColor: '#3977e8',
              color: '#ffffff',
              border: '1px solid #3977e8',
              borderRadius: '7px',
              padding: '8px 14px',
              fontSize: '11px',
              fontWeight: 600,
              boxShadow: '0 1px 2px #18223012',
              opacity: loading ? 0.65 : 1,
              cursor: loading ? 'wait' : 'pointer',
            }}
          >
            {loading ? 'Enqueueing...' : '+ Enqueue extension'}
          </button>
        </div>
      </form>
    </div>
  );
}
