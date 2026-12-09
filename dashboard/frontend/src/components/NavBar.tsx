import { NavLink } from 'react-router-dom'

// Eight views are named in ROADMAP.md's Phase 7 scope. Three are real and
// wired to live backend data; the other five are not built yet. Per the
// project's own rule ("an unimplemented control is absent, not
// decorative"), they are simply not links here at all -- not a fake,
// disabled-looking tab. See NotBuilt.tsx for what a reviewer sees if they
// navigate to one directly by path.
const REAL_VIEWS = [
  { path: '/', label: 'Overview' },
  { path: '/digital-twin', label: 'Digital Twin' },
  { path: '/benchmarks', label: 'Benchmarks' },
]

export function NavBar() {
  return (
    <nav className="navbar">
      <span className="navbar-title">FabSim-Lab</span>
      {REAL_VIEWS.map((v) => (
        <NavLink
          key={v.path}
          to={v.path}
          className={({ isActive }) => (isActive ? 'nav-link nav-link-active' : 'nav-link')}
        >
          {v.label}
        </NavLink>
      ))}
    </nav>
  )
}
