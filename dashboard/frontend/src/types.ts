// Mirrors the real JSON shapes dashboard/backend/app/*.py return. Kept in
// sync by hand -- there is no code generation step -- so a field added on
// one side and not the other is a real bug, not a type error the compiler
// can catch; the backend's own tests are what actually prove these shapes.

export interface ConfigSummary {
  name: string
  facility_id: string | null
  tool_id: string | null
  lot_size: number | null
  recipe_id: string | null
}

export interface RunSummaryStats {
  sim_time_s: number
  wafers_started: number
  wafers_completed: number
  wafers_aborted: number
  wafers_within_spec: number
  events_published: number
  robot_moves: number
  robot_utilization: number
  throughput_wafers_per_hour: number
  chamber_utilization: Record<string, number>
  fault_manifest: unknown[]
}

export type RunState = 'running' | 'completed' | 'failed'

export interface RunStatus {
  run_id: string
  config: string
  overrides: Record<string, string>
  started_at: string
  state: RunState
  exit_code: number | null
  summary?: RunSummaryStats
}

// A FabSim-Lab event envelope (shared/schemas/v1/envelope.schema.json). The
// payload shape depends on event_type and is read defensively below --
// this frontend does not re-validate against the JSON Schema itself.
export interface FabSimEvent {
  schema_version: string
  event_type: string
  event_id: string
  timestamp_utc: string
  sim_time_s: number
  facility_id: string
  equipment_id?: string
  sequence: number
  producer: string
  // eslint-disable-next-line @typescript-eslint/no-explicit-any
  payload: Record<string, any>
}

export interface BenchmarkEntry {
  timestamp: string
  label: string
  git_commit: string
  test_suite_wall_s: number
  fabtwin_throughput_wph: number
  fabtwin_peak_rss_kb: number
}

export interface Regression {
  metric: string
  latest: number
  baseline_median: number
  pct_change: number
}

export interface BenchmarkHistory {
  history: BenchmarkEntry[]
  regressions: Regression[]
}
