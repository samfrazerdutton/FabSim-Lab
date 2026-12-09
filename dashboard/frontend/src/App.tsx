import { Route, BrowserRouter, Routes } from 'react-router-dom'
import './App.css'
import { NavBar } from './components/NavBar'
import { Benchmarks } from './pages/Benchmarks'
import { DigitalTwin } from './pages/DigitalTwin'
import { NotBuilt } from './pages/NotBuilt'
import { Overview } from './pages/Overview'

function App() {
  return (
    <BrowserRouter>
      <NavBar />
      <Routes>
        <Route path="/" element={<Overview />} />
        <Route path="/digital-twin" element={<DigitalTwin />} />
        <Route path="/benchmarks" element={<Benchmarks />} />
        {/* The five views ROADMAP.md names that are not built yet. Not
            linked from the nav bar (NavBar.tsx) -- only reachable if a
            reviewer types the path directly, which is exactly when they
            should see an honest "not built" page instead of a 404. */}
        <Route path="/wafer-inspection" element={<NotBuilt name="Wafer Inspection" />} />
        <Route path="/predictive-maintenance" element={<NotBuilt name="Predictive Maintenance" />} />
        <Route path="/equipment-control" element={<NotBuilt name="Equipment Control" />} />
        <Route path="/encrypted-analytics" element={<NotBuilt name="Encrypted Analytics" />} />
        <Route path="/system-health" element={<NotBuilt name="System Health" />} />
      </Routes>
    </BrowserRouter>
  )
}

export default App
