import { useEffect, useRef, useState } from 'react'
import { Link, useSearchParams } from 'react-router-dom'
import {
  CartesianGrid,
  Legend,
  Line,
  LineChart,
  ResponsiveContainer,
  Tooltip,
  XAxis,
  YAxis,
} from 'recharts'
import { runStreamUrl } from '../api'
import type { FabSimEvent } from '../types'

const MAX_POINTS_PER_EQUIPMENT = 400

interface PressurePoint {
  sim_time_s: number
  [equipmentId: string]: number
}

// Reads which run to watch from the URL and hands it to DigitalTwinStream
// as a `key`. Changing the key remounts that component from scratch instead
// of resetting its state inside an effect -- the pattern react.dev itself
// recommends for "resetting all state when a prop changes" -- so the inner
// component's effect only ever needs to do one thing: open a subscription.
export function DigitalTwin() {
  const [params] = useSearchParams()
  const runId = params.get('run')

  if (!runId) {
    return (
      <div className="page">
        <h1>Digital Twin</h1>
        <p>
          No run selected. Start one from <Link to="/">Overview</Link>.
        </p>
      </div>
    )
  }

  return <DigitalTwinStream key={runId} runId={runId} />
}

// Live view of one run's real equipment.telemetry stream, over the real
// WebSocket dashboard/backend/app/main.py tails from the actual NDJSON file
// fabtwin_sim is writing. Every number on this page came from an event the
// backend forwarded -- nothing here is sampled, interpolated or replayed
// from a fixture.
function DigitalTwinStream({ runId }: { runId: string }) {
  const [connectionState, setConnectionState] = useState<
    'connecting' | 'open' | 'done' | 'error'
  >('connecting')
  const [eventCount, setEventCount] = useState(0)
  const [latestByEquipment, setLatestByEquipment] = useState<Record<string, FabSimEvent>>({})
  const [pressureSeries, setPressureSeries] = useState<PressurePoint[]>([])
  const [doneMessage, setDoneMessage] = useState<{ state: string; exit_code: number | null } | null>(
    null,
  )
  const equipmentIdsRef = useRef<Set<string>>(new Set())

  useEffect(() => {
    const ws = new WebSocket(runStreamUrl(runId))
    ws.onopen = () => setConnectionState('open')
    ws.onerror = () => setConnectionState('error')
    ws.onmessage = (ev) => {
      const msg = JSON.parse(ev.data)
      if (msg._fabsim_stream === 'done') {
        setDoneMessage({ state: msg.state, exit_code: msg.exit_code })
        setConnectionState('done')
        return
      }
      const event = msg as FabSimEvent
      setEventCount((n) => n + 1)

      if (event.event_type === 'equipment.telemetry' && event.equipment_id) {
        const equipmentId = event.equipment_id
        equipmentIdsRef.current.add(equipmentId)
        setLatestByEquipment((prev) => ({ ...prev, [equipmentId]: event }))

        const pressure = event.payload.sensors?.chamber_pressure?.value
        if (typeof pressure === 'number') {
          setPressureSeries((prev) => {
            const next = [...prev, { sim_time_s: event.sim_time_s, [equipmentId]: pressure }]
            return next.length > MAX_POINTS_PER_EQUIPMENT * equipmentIdsRef.current.size
              ? next.slice(-MAX_POINTS_PER_EQUIPMENT * equipmentIdsRef.current.size)
              : next
          })
        }
      }
    }
    return () => ws.close()
  }, [runId])

  const equipmentIds = Object.keys(latestByEquipment).sort()
  // Only chambers report chamber_pressure -- a robot or loadlock never adds
  // a key for itself to pressureSeries, so charting equipmentIds verbatim
  // would add dead, data-less legend entries for them.
  const pressureEquipmentIds = Array.from(
    new Set(pressureSeries.flatMap((p) => Object.keys(p).filter((k) => k !== 'sim_time_s'))),
  ).sort()

  return (
    <div className="page">
      <h1>Digital Twin — {runId}</h1>
      <p>
        connection: <strong>{connectionState}</strong>
        {doneMessage && (
          <>
            {' '}
            — run {doneMessage.state} (exit code {doneMessage.exit_code})
          </>
        )}
        {' — '}
        {eventCount} event(s) received
      </p>

      <section className="card">
        <h2>Chamber pressure (live)</h2>
        {pressureSeries.length === 0 ? (
          <p>waiting for telemetry…</p>
        ) : (
          <ResponsiveContainer width="100%" height={340}>
            <LineChart data={pressureSeries} margin={{ bottom: 24 }}>
              <CartesianGrid strokeDasharray="3 3" />
              <XAxis dataKey="sim_time_s" label={{ value: 'sim time (s)', position: 'bottom', offset: 0 }} />
              <YAxis label={{ value: 'Pa', angle: -90, position: 'insideLeft' }} />
              <Tooltip />
              <Legend verticalAlign="top" />
              {pressureEquipmentIds.map((id, i) => (
                <Line
                  key={id}
                  type="monotone"
                  dataKey={id}
                  stroke={['#2563eb', '#dc2626', '#16a34a', '#d97706'][i % 4]}
                  dot={false}
                  isAnimationActive={false}
                  connectNulls
                />
              ))}
            </LineChart>
          </ResponsiveContainer>
        )}
      </section>

      <section className="card">
        <h2>Latest telemetry snapshot</h2>
        {equipmentIds.length === 0 ? (
          <p>no telemetry yet</p>
        ) : (
          <table>
            <thead>
              <tr>
                <th>equipment</th>
                <th>sim time (s)</th>
                <th>sensors</th>
              </tr>
            </thead>
            <tbody>
              {equipmentIds.map((id) => {
                const event = latestByEquipment[id]
                const sensors = event.payload.sensors ?? {}
                return (
                  <tr key={id}>
                    <td>{id}</td>
                    <td>{event.sim_time_s.toFixed(2)}</td>
                    <td>
                      {Object.entries(sensors)
                        .map(([name, s]: [string, any]) => `${name}=${s.value.toFixed(2)}${s.unit}`)
                        .join(', ')}
                    </td>
                  </tr>
                )
              })}
            </tbody>
          </table>
        )}
      </section>
    </div>
  )
}
