import { Link } from 'react-router-dom'

// Reached only by navigating to one of the five not-yet-built views'
// paths directly. No button, chart, or control here claims to do
// anything -- this page exists so that URL is honest about the state of
// the project rather than a dead end or a fake UI, per the project's rule
// that an unimplemented control is absent, not decorative.
export function NotBuilt({ name }: { name: string }) {
  return (
    <div className="page">
      <h1>{name}</h1>
      <p>
        Not built yet. See{' '}
        <a href="https://github.com/samfrazerdutton/FabSim-Lab/blob/main/ROADMAP.md">
          ROADMAP.md
        </a>{' '}
        — Phase 7 names eight dashboard views; Overview, Digital Twin and Benchmarks are real and
        wired to live backend data (see the nav above), the other five, including this one, are
        not.
      </p>
      <p>
        <Link to="/">Back to Overview</Link>
      </p>
    </div>
  )
}
