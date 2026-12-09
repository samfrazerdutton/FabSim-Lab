import { useEffect, useState } from 'react'
import { useNavigate } from 'react-router-dom'
import { getHealth, listConfigs, listRuns, startRun } from '../api'
import type { ConfigSummary, RunStatus } from '../types'

export function Overview() {
  const navigate = useNavigate()
  const [health, setHealth] = useState<{ status: string; fabtwin_sim_built: boolean } | null>(
    null,
  )
  const [configs, setConfigs] = useState<ConfigSummary[]>([])
  const [runs, setRuns] = useState<RunStatus[]>([])
  const [selectedConfig, setSelectedConfig] = useState('')
  const [starting, setStarting] = useState(false)
  const [error, setError] = useState<string | null>(null)

  async function refresh() {
    const [h, c, r] = await Promise.all([getHealth(), listConfigs(), listRuns()])
    setHealth(h)
    setConfigs(c)
    setRuns(r)
    if (!selectedConfig && c.length > 0) setSelectedConfig(c[0].name)
  }

  useEffect(() => {
    // Fetching real data from a real backend on mount is exactly the case
    // react.dev's own "Synchronizing with Effects" guide shows as a valid
    // use of useEffect without a dedicated data-fetching library; the
    // warning below flags the setState calls inside refresh() as if they
    // ran synchronously in the effect body, but they run after the real
    // network round-trip resolves.
    // oxlint-disable-next-line react/set-state-in-effect
    refresh().catch((e: Error) => setError(e.message))
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [])

  async function handleStart() {
    setError(null)
    setStarting(true)
    try {
      const record = await startRun(selectedConfig)
      navigate(`/digital-twin?run=${encodeURIComponent(record.run_id)}`)
    } catch (e) {
      setError((e as Error).message)
    } finally {
      setStarting(false)
    }
  }

  return (
    <div className="page">
      <h1>Overview</h1>

      <section className="card">
        <h2>Backend</h2>
        {health === null ? (
          <p>loading…</p>
        ) : (
          <p>
            status: <strong>{health.status}</strong> — fabtwin_sim built:{' '}
            <strong>{health.fabtwin_sim_built ? 'yes' : 'no'}</strong>
          </p>
        )}
      </section>

      <section className="card">
        <h2>Start a run</h2>
        {!health?.fabtwin_sim_built ? (
          <p>build/bin/fabtwin_sim is not built. Run scripts/build.sh, then reload this page.</p>
        ) : (
          <>
            <select value={selectedConfig} onChange={(e) => setSelectedConfig(e.target.value)}>
              {configs.map((c) => (
                <option key={c.name} value={c.name}>
                  {c.name} ({c.facility_id}/{c.tool_id}, lot size {c.lot_size})
                </option>
              ))}
            </select>
            <button onClick={handleStart} disabled={starting || !selectedConfig}>
              {starting ? 'starting…' : 'Start run'}
            </button>
          </>
        )}
        {error && <p className="error">{error}</p>}
      </section>

      <section className="card">
        <h2>Runs started this session</h2>
        {runs.length === 0 ? (
          <p>none yet</p>
        ) : (
          <table>
            <thead>
              <tr>
                <th>run</th>
                <th>config</th>
                <th>state</th>
                <th>wafers completed</th>
                <th>throughput (wph)</th>
                <th></th>
              </tr>
            </thead>
            <tbody>
              {runs.map((r) => (
                <tr key={r.run_id}>
                  <td>{r.run_id}</td>
                  <td>{r.config}</td>
                  <td>{r.state}</td>
                  <td>{r.summary?.wafers_completed ?? '—'}</td>
                  <td>{r.summary?.throughput_wafers_per_hour?.toFixed(1) ?? '—'}</td>
                  <td>
                    <a href={`/digital-twin?run=${encodeURIComponent(r.run_id)}`}>view</a>
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
        )}
      </section>
    </div>
  )
}
