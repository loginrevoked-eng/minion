import React from 'react';
import { createRoot } from 'react-dom/client';
import App from './App.jsx';
import Login from './Login.jsx';
import { CONFIG } from './Config.jsx';
import './styles.css';
import './login.css';

const Page = window.location.pathname === CONFIG.routes.login ? Login : App;

createRoot(document.getElementById('root')).render(
  <React.StrictMode>
    <Page />
  </React.StrictMode>,
);
