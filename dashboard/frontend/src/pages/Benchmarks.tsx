import { useEffect, useState } from 'react'
import { getBenchmarks, recordBenchmark } from '../api'
import type { BenchmarkHistory } from '../types'

// Real measured history from benchmarks/history.jsonl, read through
// GET /api/benchmarks, and a button that triggers a real new measurement
// (scripts/record_benchmark.py, ~5-10s: the full C++ test suite plus one
// FabTwin run under /usr/bin/time -v) through POST /api/benchmarks/record.
// Nothing on this page is a fixture.
export function Benchmarks() {
  const [data, setData] = useState<BenchmarkHistory | null>(null)
  const [recording, setRecording] = useState(false)
  const [error, setError] = useState<string | null>(null)

  function refresh() {
    getBenchmarks()
      .then(setData)
      .catch((e: Error) => setError(e.message))
  }

  useEffect(refresh, [])

  async function handleRecord() {
    setError(null)
    setRecording(true)
    try {
      const result = await recordBenchmark('dashboard')
      setData(result)
    } catch (e) {
      setError((e as Error).message)
    } finally {
      setRecording(false)
    }
  }

  return (
    <div className="page">
      <h1>Benchmarks</h1>

      <section className="card">
        <button onClick={handleRecord} disabled={recording}>
          {recording ? 'measuring (real test suite + FabTwin run)…' : 'Record a new measurement'}
        </button>
        {error && <p className="error">{error}</p>}
      </section>

      {data && data.regressions.length > 0 && (
        <section className="card regression-warning">
          <h2>Regressions against the trailing median</h2>
          <ul>
            {data.regressions.map((r) => (
              <li key={r.metric}>
                <strong>{r.metric}</strong>: {r.latest.toFixed(3)} vs baseline{' '}
                {r.baseline_median.toFixed(3)} ({(r.pct_change * 100).toFixed(1)}%)
              </li>
            ))}
          </ul>
        </section>
      )}

      <section className="card">
        <h2>History</h2>
        {!data ? (
          <p>loading…</p>
        ) : data.history.length === 0 ? (
          <p>no measurements yet — click "Record a new measurement" above</p>
        ) : (
          <table>
            <thead>
              <tr>
                <th>timestamp</th>
                <th>label</th>
                <th>commit</th>
                <th>test suite (s)</th>
                <th>throughput (wph)</th>
                <th>peak RSS (kB)</th>
              </tr>
            </thead>
            <tbody>
              {data.history
                .slice()
                .reverse()
                .map((e) => (
                  <tr key={e.timestamp}>
                    <td>{e.timestamp}</td>
                    <td>{e.label}</td>
                    <td>{e.git_commit}</td>
                    <td>{e.test_suite_wall_s.toFixed(2)}</td>
                    <td>{e.fabtwin_throughput_wph.toFixed(2)}</td>
                    <td>{e.fabtwin_peak_rss_kb.toFixed(0)}</td>
                  </tr>
                ))}
            </tbody>
          </table>
        )}
      </section>
    </div>
  )
}
