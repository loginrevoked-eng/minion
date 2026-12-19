import { useState } from 'react';
import { CONFIG } from '../Config.jsx';
import { formatDate } from '../lib/api.js';
import { EmptyState } from './DeviceComponents.jsx';
import EnqueueExtension from './EnqueueExtension.jsx';

export default function ExtensionsPanel({
  extensions,
  apiBaseUrl = CONFIG.extensionApiBaseUrl,
  onExtensionAdded,
}) {
  const [modalOpen, setModalOpen] = useState(false);

  const handleEnqueued = (createdItem) => {
    setModalOpen(false);
    if (typeof onExtensionAdded === 'function') {
      onExtensionAdded(createdItem);
    }
  };

  return (
    <section className="panel full-panel">
      <div className="panel-heading">
        <div>
          <h2>Extension records</h2>
          <p>Queue and inspect extension records currently held by the server.</p>
        </div>

        <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
          <span
            style={{
              fontSize: '10px',
              fontWeight: 600,
              color: '#7f8b9d',
              backgroundColor: '#f5f7fb',
              border: '1px solid #e8edf3',
              borderRadius: '6px',
              padding: '6px 10px',
            }}
          >
            {extensions.length} queued
          </span>

          <button
            type="button"
            onClick={() => setModalOpen(true)}
            style={{
              display: 'inline-flex',
              alignItems: 'center',
              gap: '5px',
              backgroundColor: '#3977e8',
              color: '#ffffff',
              border: '1px solid #3977e8',
              borderRadius: '7px',
              padding: '7px 12px',
              fontSize: '11px',
              fontWeight: 600,
              boxShadow: '0 1px 2px #18223008',
            }}
          >
            <span>+</span> Add
          </button>
        </div>
      </div>

      <div className="table-wrap">
        <table className="data-table">
          <thead>
            <tr>
              <th>NAME</th>
              <th>URL</th>
              <th>RENEW</th>
              <th>CREATED</th>
            </tr>
          </thead>
          <tbody>
            {extensions.map((item) => (
              <tr key={item.id}>
                <td>
                  <strong style={{ color: '#2c3a4e', fontWeight: 700 }}>
                    {item.plugin_name}
                  </strong>
                </td>
                <td className="mono-cell extension-url">{item.plugin_url}</td>
                <td>
                  <span className={`autorun-pill ${item.renew ? 'ok' : 'muted'}`}>
                    {item.renew ? 'Yes' : 'No'}
                  </span>
                </td>
                <td>{formatDate(item.created_at)}</td>
              </tr>
            ))}
          </tbody>
        </table>
        {extensions.length === 0 && (
          <EmptyState
            title="No extension records"
            detail="The server has no queued extension records."
          />
        )}
      </div>

      {modalOpen && (
        <div
          className="modal-backdrop"
          onClick={(e) => {
            if (e.target === e.currentTarget) setModalOpen(false);
          }}
        >
          <EnqueueExtension
            apiBaseUrl={apiBaseUrl}
            onEnqueued={handleEnqueued}
            onClose={() => setModalOpen(false)}
          />
        </div>
      )}
    </section>
  );
}
