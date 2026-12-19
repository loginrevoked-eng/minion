import { useState } from 'react';
import { CONFIG } from './Config.jsx';

function BrandMark() {
  return <span className="login-brand-mark" aria-hidden="true"><i /><i /><i /></span>;
}

function LockIcon() {
  return <svg viewBox="0 0 20 20" aria-hidden="true"><rect x="4" y="8" width="12" height="9" rx="2" /><path d="M6.5 8V5.7a3.5 3.5 0 0 1 7 0V8" /><path d="M10 11.5v2" /></svg>;
}

export default function Login() {
  const [showPassword, setShowPassword] = useState(false);
  const [message, setMessage] = useState('');

  function handleSubmit(event) {
    event.preventDefault();
    setMessage('Sign-in is not connected yet. The API does not have an authentication endpoint.');
  }

  return (
    <main className="login-page">
      <section className="login-visual" aria-label={`${CONFIG.appName} Console`}>
        <div className="visual-glow glow-one" />
        <div className="visual-glow glow-two" />
        <div className="visual-grid" />
        <a className="login-brand" href="/" aria-label={`${CONFIG.appName} home`}><BrandMark /><span>{CONFIG.appName}</span></a>

        <div className="visual-content">
          <div className="visual-kicker"><span /> DEVICE OPERATIONS</div>
          <h1>Clarity for<br />every connection.</h1>
          <p>One calm, secure place to understand what’s happening across your devices.</p>
          <div className="visual-art" aria-hidden="true">
            <div className="orbit orbit-outer" /><div className="orbit orbit-inner" />
            <div className="orbit-core"><BrandMark /></div>
            <div className="orbit-node node-a"><span>●</span></div>
            <div className="orbit-node node-b"><span>●</span></div>
            <div className="orbit-node node-c"><span>●</span></div>
            <div className="orbit-line line-a" /><div className="orbit-line line-b" />
          </div>
        </div>
        <div className="visual-footer"><span>CONTROL. CLARITY. {CONFIG.appName.toUpperCase()}.</span><span>© 2026 {CONFIG.appName}</span></div>
      </section>

      <section className="login-form-side">
        <div className="login-form-wrap">
          <div className="mobile-login-brand"><BrandMark /><strong>{CONFIG.appName}</strong></div>
          <div className="login-heading">
            <span className="eyebrow">WELCOME BACK</span>
            <h2>Sign in to {CONFIG.appName}</h2>
            <p>Enter your account details to continue.</p>
          </div>

          <form className="login-form" onSubmit={handleSubmit}>
            <label htmlFor="email">Email address</label>
            <div className="input-wrap">
              <svg viewBox="0 0 20 20" aria-hidden="true"><rect x="2.5" y="4" width="15" height="12" rx="2" /><path d="m3.5 5 6.5 5 6.5-5" /></svg>
              <input id="email" name="email" type="email" autoComplete="username" placeholder="you@company.com" required />
            </div>

            <div className="password-label-row"><label htmlFor="password">Password</label><a href="#recovery" onClick={(event) => { event.preventDefault(); setMessage('Password recovery is not configured yet.'); }}>Forgot password?</a></div>
            <div className="input-wrap">
              <LockIcon />
              <input id="password" name="password" type={showPassword ? 'text' : 'password'} autoComplete="current-password" placeholder="Enter your password" required />
              <button className="show-password" type="button" onClick={() => setShowPassword((value) => !value)} aria-label={showPassword ? 'Hide password' : 'Show password'}>
                {showPassword ? 'Hide' : 'Show'}
              </button>
            </div>

            <label className="remember-option"><input type="checkbox" name="remember" /><span className="custom-check" />Keep me signed in</label>
            <button className="sign-in-button" type="submit">Sign in <span>→</span></button>
            {message && <p className="login-message" role="status">{message}</p>}
          </form>

          <div className="login-help"><span className="help-lock"><LockIcon /></span><span>Your connection is protected with secure transport.</span></div>
          <div className="login-bottom"><span>Need access? Contact your CNC administrator.</span><a href="/">Back to dashboard</a></div>
        </div>
      </section>
    </main>
  );
}
