import react from '@vitejs/plugin-react'
import { defineConfig } from 'vite'

// https://vite.dev/config/
//
// The dev server proxies /api to the real FastAPI backend (dashboard/backend,
// run separately with `uvicorn app.main:app --port 8000`) so the frontend
// code can call plain relative paths -- no hardcoded port, and the same
// paths work if a production deployment serves both from one origin behind
// a reverse proxy instead.
export default defineConfig({
  plugins: [react()],
  server: {
    proxy: {
      '/api': {
        target: 'http://127.0.0.1:8000',
        ws: true,
      },
    },
    // The reference environment runs this dev server inside WSL2 against a
    // repo on the Windows-mounted drive (/mnt/c/...). inotify, which Vite's
    // default watcher relies on, does not reliably fire for writes made
    // through the Windows filesystem path to a file on that 9p/DrvFs mount
    // -- confirmed directly: an edit saved that way did not trigger a
    // reload until the dev server was restarted. Polling is slower but
    // actually sees the change.
    watch: {
      usePolling: true,
      interval: 300,
    },
  },
})
