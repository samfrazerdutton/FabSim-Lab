// Thin wrappers over the real REST API -- dashboard/backend/app/main.py.
// No mock data and no fallback canned responses anywhere here: a failed
// request throws, and callers show the real error rather than papering
// over it with a placeholder.

import type { BenchmarkHistory, ConfigSummary, RunStatus } from './types'

async function request<T>(path: string, init?: RequestInit): Promise<T> {
  const response = await fetch(path, init)
  if (!response.ok) {
    const body = await response.text()
    throw new Error(`${init?.method ?? 'GET'} ${path} -> ${response.status}: ${body}`)
  }
  return response.json() as Promise<T>
}

export function getHealth(): Promise<{ status: string; fabtwin_sim_built: boolean }> {
  return request('/api/health')
}

export function listConfigs(): Promise<ConfigSummary[]> {
  return request('/api/configs')
}

export function listRuns(): Promise<RunStatus[]> {
  return request('/api/runs')
}

export function getRun(runId: string): Promise<RunStatus> {
  return request(`/api/runs/${encodeURIComponent(runId)}`)
}

export function startRun(
  config: string,
  overrides: Record<string, string> = {},
): Promise<RunStatus> {
  return request('/api/runs', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ config, overrides }),
  })
}

export function getBenchmarks(): Promise<BenchmarkHistory> {
  return request('/api/benchmarks')
}

export function recordBenchmark(label: string): Promise<BenchmarkHistory> {
  return request('/api/benchmarks/record', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ label }),
  })
}

// WebSocket URL for live-streaming one run's events -- relative so it works
// through Vite's dev proxy (vite.config.ts) without hardcoding a port.
export function runStreamUrl(runId: string): string {
  const scheme = window.location.protocol === 'https:' ? 'wss' : 'ws'
  return `${scheme}://${window.location.host}/api/runs/${encodeURIComponent(runId)}/stream`
}
